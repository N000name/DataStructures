// src/tui.cpp - 基于 ANSI 转义和 termios 的交互式终端界面

#include "railsys.hpp"

#include <cerrno>
#include <climits>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <poll.h>
#include <signal.h>
#include <sys/ioctl.h>
#include <termios.h>
#include <unistd.h>

#define C_RESET "\033[0m"
#define C_TITLE "\033[1;36m"
#define C_ACTIVE "\033[7m"
#define C_ERROR "\033[31m"
#define C_OK "\033[32m"
#define C_USED "\033[32m"
#define C_FREE "\033[90m"
#define C_DIM "\033[2m"

enum {
    KEY_NONE = 0,
    KEY_ESC = 27,
    KEY_UP = 1001,
    KEY_DOWN,
    KEY_LEFT,
    KEY_RIGHT
};

enum {
    TAB_TRAINS = 0,
    TAB_GROUPS,
    TAB_SEATS,
    TAB_COUNT
};

typedef struct {
    SeqList trains;
    int tab;
    int train_selected;
    int train_scroll;
    char filter_from[32];
    char filter_to[32];
    int group_selected;
    int group_scroll;
    int group_coach_selected;
    int group_coach_scroll;
    int seat_selected;
    char message[160];
    int message_is_error;
} TuiState;

static const char *const kTabNames[TAB_COUNT] = {"车次", "编组", "座席"};

static struct termios g_saved_termios;
static int g_termios_saved = 0;
static int g_alt_screen = 0;
static volatile sig_atomic_t g_stop = 0;
static volatile sig_atomic_t g_resize = 0;

// 处理终止类信号和窗口尺寸变化信号。
static void tui_handle_signal(int signo)
{
    if (signo == SIGWINCH) {
        g_resize = 1;
    } else {
        g_stop = 1;
    }
}

// 恢复终端光标、备用屏幕和原始输入模式。
static void tui_terminal_restore(void)
{
    if (g_alt_screen) {
        fputs("\033[0m\033[?25h\033[?1049l", stdout);
        fflush(stdout);
        g_alt_screen = 0;
    }
    if (g_termios_saved) {
        tcsetattr(STDIN_FILENO, TCSANOW, &g_saved_termios);
        g_termios_saved = 0;
    }
}

// 将标准输入设为当前 TUI 使用的原始模式。
static int tui_apply_raw(void)
{
    struct termios raw = g_saved_termios;

    raw.c_lflag &= (tcflag_t)~(ICANON | ECHO | ISIG | IEXTEN);
    raw.c_iflag &= (tcflag_t)~(IXON | ICRNL);
    raw.c_cc[VMIN] = 1;
    raw.c_cc[VTIME] = 0;
    return tcsetattr(STDIN_FILENO, TCSANOW, &raw);
}

// 安装 TUI 需要的信号处理器。
static int tui_install_signals(void)
{
    struct sigaction action;

    memset(&action, 0, sizeof(action));
    action.sa_handler = tui_handle_signal;
    sigemptyset(&action.sa_mask);
    action.sa_flags = 0;

    if (sigaction(SIGINT, &action, nullptr) != 0 ||
        sigaction(SIGTERM, &action, nullptr) != 0 ||
        sigaction(SIGQUIT, &action, nullptr) != 0 ||
        sigaction(SIGWINCH, &action, nullptr) != 0) {
        return -1;
    }
    return 0;
}

// 进入备用屏幕和原始输入模式，失败返回 -1。
static int tui_terminal_enter(void)
{
    if (!isatty(STDIN_FILENO) || !isatty(STDOUT_FILENO)) {
        fprintf(stderr, "error: tui requires an interactive terminal\n");
        return -1;
    }

    setvbuf(stdin, nullptr, _IONBF, 0);
    g_stop = 0;
    g_resize = 0;

    if (tcgetattr(STDIN_FILENO, &g_saved_termios) != 0) {
        fprintf(stderr, "error: cannot read terminal settings\n");
        return -1;
    }
    g_termios_saved = 1;

    if (tui_install_signals() != 0) {
        fprintf(stderr, "error: cannot install signal handlers\n");
        tui_terminal_restore();
        return -1;
    }
    (void)atexit(tui_terminal_restore);

    if (tui_apply_raw() != 0) {
        fprintf(stderr, "error: cannot enter terminal raw mode\n");
        tui_terminal_restore();
        return -1;
    }

    g_alt_screen = 1;
    fputs("\033[?1049h\033[?25l\033[2J\033[H", stdout);
    fflush(stdout);
    return 0;
}

// 读取终端窗口的行数和列数。
static void tui_get_size(int *rows, int *cols)
{
    struct winsize size;

    *rows = 24;
    *cols = 80;
    if (ioctl(STDOUT_FILENO, TIOCGWINSZ, &size) == 0) {
        if (size.ws_row > 0) {
            *rows = size.ws_row;
        }
        if (size.ws_col > 0) {
            *cols = size.ws_col;
        }
    }
}

// 将终端光标移动到指定行列。
static void tui_move(int row, int col)
{
    printf("\033[%d;%dH", row, col);
}

// 在指定毫秒内读取一个终端字节，成功返回 1。
static int tui_read_byte(int timeout_ms, unsigned char *byte)
{
    struct pollfd fd;
    int result;

    fd.fd = STDIN_FILENO;
    fd.events = POLLIN;
    fd.revents = 0;
    result = poll(&fd, 1, timeout_ms);
    if (result == 0) {
        return 0;
    }
    if (result < 0) {
        if (errno != EINTR) {
            g_stop = 1;
        }
        return 0;
    }
    if (read(STDIN_FILENO, byte, 1) != 1) {
        g_stop = 1;
        return 0;
    }
    return 1;
}

// 读取一个逻辑按键，方向键映射为 KEY_* 常量。
static int tui_read_key(void)
{
    unsigned char ch;
    unsigned char code;

    if (g_stop) {
        return KEY_NONE;
    }
    if (!tui_read_byte(-1, &ch)) {
        return KEY_NONE;
    }
    if (ch == 3) {
        return 3;
    }
    if (ch != KEY_ESC) {
        return (int)ch;
    }
    if (!tui_read_byte(30, &code)) {
        return KEY_ESC;
    }
    if (code != '[' && code != 'O') {
        return KEY_ESC;
    }
    if (!tui_read_byte(30, &code)) {
        return KEY_ESC;
    }
    switch (code) {
    case 'A':
        return KEY_UP;
    case 'B':
        return KEY_DOWN;
    case 'C':
        return KEY_RIGHT;
    case 'D':
        return KEY_LEFT;
    default:
        return KEY_NONE;
    }
}

// 在底行提示并读取一行输入，读取成功返回 1。
static int tui_read_line(const char *prompt, char *buffer, int size)
{
    int rows;
    int cols;
    size_t len;
    int has_line;

    if (size <= 0) {
        return 0;
    }
    buffer[0] = '\0';
    tui_get_size(&rows, &cols);

    if (g_termios_saved) {
        tcsetattr(STDIN_FILENO, TCSANOW, &g_saved_termios);
    }
    tcflush(STDIN_FILENO, TCIFLUSH);
    tui_move(rows, 1);
    fputs("\033[2K\033[?25h", stdout);
    fputs(prompt, stdout);
    fflush(stdout);

    has_line = fgets(buffer, size, stdin) != nullptr;

    tcflush(STDIN_FILENO, TCIFLUSH);
    if (g_termios_saved) {
        (void)tui_apply_raw();
    }
    fputs("\033[?25l", stdout);
    fflush(stdout);

    if (!has_line) {
        if (feof(stdin)) {
            g_stop = 1;
        }
        buffer[0] = '\0';
        return 0;
    }

    len = strlen(buffer);
    while (len > 0 &&
           (buffer[len - 1] == '\n' || buffer[len - 1] == '\r')) {
        buffer[len - 1] = '\0';
        --len;
    }
    (void)cols;
    return 1;
}

// 在底行询问一个 y/N 确认问题。
static int tui_confirm(const char *prompt)
{
    char answer[16];

    if (!tui_read_line(prompt, answer, (int)sizeof(answer))) {
        return 0;
    }
    return answer[0] == 'y' || answer[0] == 'Y';
}

// 解码一个 UTF-8 字符，返回消耗的字节数。
static int tui_utf8_decode(const char *text, unsigned int *codepoint)
{
    const unsigned char *s = (const unsigned char *)text;

    if (s[0] < 0x80U) {
        *codepoint = s[0];
        return 1;
    }
    if ((s[0] & 0xE0U) == 0xC0U && s[1] != 0 &&
        (s[1] & 0xC0U) == 0x80U) {
        *codepoint = ((unsigned int)(s[0] & 0x1FU) << 6) |
                     (unsigned int)(s[1] & 0x3FU);
        return 2;
    }
    if ((s[0] & 0xF0U) == 0xE0U && s[1] != 0 && s[2] != 0 &&
        (s[1] & 0xC0U) == 0x80U && (s[2] & 0xC0U) == 0x80U) {
        *codepoint = ((unsigned int)(s[0] & 0x0FU) << 12) |
                     ((unsigned int)(s[1] & 0x3FU) << 6) |
                     (unsigned int)(s[2] & 0x3FU);
        return 3;
    }
    if ((s[0] & 0xF8U) == 0xF0U && s[1] != 0 && s[2] != 0 &&
        s[3] != 0 && (s[1] & 0xC0U) == 0x80U &&
        (s[2] & 0xC0U) == 0x80U && (s[3] & 0xC0U) == 0x80U) {
        *codepoint = ((unsigned int)(s[0] & 0x07U) << 18) |
                     ((unsigned int)(s[1] & 0x3FU) << 12) |
                     ((unsigned int)(s[2] & 0x3FU) << 6) |
                     (unsigned int)(s[3] & 0x3FU);
        return 4;
    }
    *codepoint = s[0];
    return 1;
}

// 返回一个 Unicode 码点在终端中占用的列数。
static int tui_codepoint_width(unsigned int codepoint)
{
    if (codepoint == 0 || codepoint < 32 ||
        (codepoint >= 0x7FU && codepoint < 0xA0U)) {
        return 0;
    }
    if ((codepoint >= 0x1100U && codepoint <= 0x115FU) ||
        (codepoint >= 0x2E80U && codepoint <= 0xA4CFU) ||
        (codepoint >= 0xAC00U && codepoint <= 0xD7A3U) ||
        (codepoint >= 0xF900U && codepoint <= 0xFAFFU) ||
        (codepoint >= 0xFE30U && codepoint <= 0xFE4FU) ||
        (codepoint >= 0xFF00U && codepoint <= 0xFF60U) ||
        (codepoint >= 0xFFE0U && codepoint <= 0xFFE6U) ||
        (codepoint >= 0x1F300U && codepoint <= 0x1FAFFU) ||
        (codepoint >= 0x20000U && codepoint <= 0x3FFFD)) {
        return 2;
    }
    return 1;
}

// 按终端显示宽度打印并补齐一个字段。
static void tui_print_field(const char *text, int width)
{
    const char *cursor = text;
    int used = 0;

    while (*cursor != '\0' && used < width) {
        unsigned int codepoint;
        int length = tui_utf8_decode(cursor, &codepoint);
        int cells = tui_codepoint_width(codepoint);

        if (cells == 0) {
            cursor += length;
            continue;
        }
        if (used + cells > width) {
            break;
        }
        fwrite(cursor, 1, (size_t)length, stdout);
        cursor += length;
        used += cells;
    }
    while (used < width) {
        putchar(' ');
        ++used;
    }
}

// 打印一条指定字符的水平分隔线。
static void tui_hline(int row, int cols, char ch)
{
    int i;
    int width = cols > 1 ? cols - 1 : 1;

    tui_move(row, 1);
    for (i = 0; i < width; ++i) {
        putchar(ch);
    }
}

// 设置底部状态提示，is_error 控制显示颜色。
static void tui_set_message(TuiState *state, int is_error, const char *format, ...)
{
    va_list args;

    va_start(args, format);
    vsnprintf(state->message, sizeof(state->message), format, args);
    va_end(args);
    state->message_is_error = is_error;
}

// 根据当前筛选条件生成可见车次下标列表。
static int tui_visible_trains(const TuiState *state, int *visible)
{
    int i;
    int count = 0;

    for (i = 0; i < state->trains.length; ++i) {
        if (state->filter_from[0] != '\0' &&
            strcmp(state->trains.data[i].from, state->filter_from) != 0) {
            continue;
        }
        if (state->filter_to[0] != '\0' &&
            strcmp(state->trains.data[i].to, state->filter_to) != 0) {
            continue;
        }
        visible[count] = i;
        ++count;
    }
    return count;
}

// 返回当前选中的车次在顺序表中的下标，无结果返回 -1。
static int tui_selected_train_index(const TuiState *state)
{
    int visible[MAX_TRAINS];
    int count = tui_visible_trains(state, visible);
    int selected = state->train_selected;

    if (count == 0) {
        return -1;
    }
    if (selected < 0) {
        selected = 0;
    }
    if (selected >= count) {
        selected = count - 1;
    }
    return visible[selected];
}

// 计算一个编组中的车厢数量。
static int tui_group_coach_count(const Group *group)
{
    const Coach *coach = group->head;
    int count = 0;

    while (coach != nullptr) {
        ++count;
        coach = coach->next;
    }
    return count;
}

// 返回当前选中的编组，没有编组时返回 nullptr。
static Group *tui_selected_group(TuiState *state)
{
    if (g_group_count <= 0) {
        return nullptr;
    }
    if (state->group_selected < 0) {
        state->group_selected = 0;
    }
    if (state->group_selected >= g_group_count) {
        state->group_selected = g_group_count - 1;
    }
    return &g_groups[state->group_selected];
}

// 返回当前选中编组中指定下标的车厢。
static Coach *tui_coach_at(Group *group, int index)
{
    Coach *coach;
    int i = 0;

    if (group == nullptr || index < 0) {
        return nullptr;
    }
    for (coach = group->head; coach != nullptr; coach = coach->next) {
        if (i == index) {
            return coach;
        }
        ++i;
    }
    return nullptr;
}

// 返回当前选中的车厢，没有可用车厢时返回 nullptr。
static Coach *tui_selected_coach(TuiState *state)
{
    Group *group = tui_selected_group(state);
    int count;

    if (group == nullptr) {
        return nullptr;
    }
    count = tui_group_coach_count(group);
    if (count == 0) {
        state->group_coach_selected = 0;
        return nullptr;
    }
    if (state->group_coach_selected < 0) {
        state->group_coach_selected = 0;
    }
    if (state->group_coach_selected >= count) {
        state->group_coach_selected = count - 1;
    }
    return tui_coach_at(group, state->group_coach_selected);
}

// 统计当前已占用的座席数量。
static int tui_used_seat_count(const SeatPool *pool)
{
    int i;
    int count = 0;

    for (i = 0; i < pool->capacity; ++i) {
        if (pool->slots[i].used != 0) {
            ++count;
        }
    }
    return count;
}

// 绘制顶部标题和标签页。
static void tui_draw_header(const TuiState *state, int cols)
{
    int i;

    tui_move(1, 1);
    fputs(C_TITLE "railsys TUI" C_RESET "    ", stdout);
    for (i = 0; i < TAB_COUNT; ++i) {
        if (i == state->tab) {
            fputs(C_ACTIVE, stdout);
        }
        printf("[%s]", kTabNames[i]);
        fputs(C_RESET " ", stdout);
    }
    tui_hline(2, cols, '=');
}

// 绘制底部状态栏和快捷键提示。
static void tui_draw_footer(const TuiState *state, int rows, int cols)
{
    const char *hint;
    int status_row = rows - 2;
    int width = cols > 1 ? cols - 1 : 1;

    if (state->tab == TAB_TRAINS) {
        hint = "↑/↓ 选择  A 新增  E 修改  D 删除  F 起点筛选  "
               "T 终点筛选  C 清除筛选  Tab 切换  Q 退出";
    } else if (state->tab == TAB_GROUPS) {
        hint = "↑↓ 选编组  ←→ 选车厢  A 新建  C 加车厢  D 删车厢  "
               "Tab 切换  Q 退出";
    } else {
        hint = "方向键 选择座席  A 分配1个  M 批量  F 释放  "
               "Tab 切换  Q 退出";
    }

    tui_move(status_row, 1);
    fputs(state->message_is_error ? C_ERROR : C_OK, stdout);
    tui_print_field(state->message[0] != '\0' ? state->message : "就绪",
                    width);
    fputs(C_RESET, stdout);
    tui_hline(rows - 1, cols, '-');
    tui_move(rows, 1);
    fputs(C_DIM, stdout);
    tui_print_field(hint, width);
    fputs(C_RESET, stdout);
}

// 绘制车次列表和当前筛选条件。
static void tui_draw_trains(TuiState *state, int rows, int cols)
{
    int visible[MAX_TRAINS];
    int count = tui_visible_trains(state, visible);
    int capacity = rows - 7;
    int start;
    int row;
    int i;
    char info[160];
    char number[16];

    if (capacity < 1) {
        capacity = 1;
    }
    if (count == 0) {
        state->train_selected = 0;
        state->train_scroll = 0;
    } else {
        if (state->train_selected < 0) {
            state->train_selected = 0;
        }
        if (state->train_selected >= count) {
            state->train_selected = count - 1;
        }
        if (state->train_selected < state->train_scroll) {
            state->train_scroll = state->train_selected;
        }
        if (state->train_selected >= state->train_scroll + capacity) {
            state->train_scroll = state->train_selected - capacity + 1;
        }
        if (state->train_scroll < 0) {
            state->train_scroll = 0;
        }
    }
    start = state->train_scroll;

    snprintf(info, sizeof(info), "筛选  起点: %s  终点: %s  匹配: %d 条",
             state->filter_from[0] != '\0' ? state->filter_from : "(全部)",
             state->filter_to[0] != '\0' ? state->filter_to : "(全部)",
             count);
    tui_move(3, 1);
    tui_print_field(info, cols - 1);

    tui_move(4, 1);
    fputs("  ", stdout);
    tui_print_field("ID", 8);
    tui_print_field("起点", 14);
    tui_print_field("终点", 14);
    tui_print_field("出发", 8);
    tui_print_field("到达", 8);
    tui_print_field("座席", 8);

    if (count == 0) {
        tui_move(5, 1);
        fputs("没有匹配的车次", stdout);
        return;
    }

    row = 5;
    for (i = start; i < count && row <= rows - 3; ++i) {
        const Train *train = &state->trains.data[visible[i]];

        tui_move(row, 1);
        if (i == state->train_selected) {
            fputs(C_ACTIVE, stdout);
        }
        fputs(i == state->train_selected ? "> " : "  ", stdout);
        tui_print_field(train->id, 8);
        tui_print_field(train->from, 14);
        tui_print_field(train->to, 14);
        tui_print_field(train->depart, 8);
        tui_print_field(train->arrive, 8);
        snprintf(number, sizeof(number), "%d", train->seats);
        tui_print_field(number, 8);
        fputs(C_RESET, stdout);
        ++row;
    }
}

// 绘制编组列表、选中编组的车厢和车厢座席容量。
static void tui_draw_groups(TuiState *state, int rows, int cols)
{
    int capacity = rows - 7;
    int right_col = 24;
    int row;
    int i;
    char info[96];
    Group *group = nullptr;
    int coach_count = 0;

    if (capacity < 1) {
        capacity = 1;
    }
    if (g_group_count == 0) {
        state->group_selected = 0;
        state->group_scroll = 0;
        state->group_coach_selected = 0;
        state->group_coach_scroll = 0;
    } else {
        if (state->group_selected < 0) {
            state->group_selected = 0;
        }
        if (state->group_selected >= g_group_count) {
            state->group_selected = g_group_count - 1;
        }
        if (state->group_selected < state->group_scroll) {
            state->group_scroll = state->group_selected;
        }
        if (state->group_selected >= state->group_scroll + capacity) {
            state->group_scroll = state->group_selected - capacity + 1;
        }
        if (state->group_scroll < 0) {
            state->group_scroll = 0;
        }
        group = &g_groups[state->group_selected];
        coach_count = tui_group_coach_count(group);
        if (coach_count == 0) {
            state->group_coach_selected = 0;
            state->group_coach_scroll = 0;
        } else {
            if (state->group_coach_selected < 0) {
                state->group_coach_selected = 0;
            }
            if (state->group_coach_selected >= coach_count) {
                state->group_coach_selected = coach_count - 1;
            }
            if (state->group_coach_selected < state->group_coach_scroll) {
                state->group_coach_scroll = state->group_coach_selected;
            }
            if (state->group_coach_selected >=
                state->group_coach_scroll + capacity) {
                state->group_coach_scroll =
                    state->group_coach_selected - capacity + 1;
            }
            if (state->group_coach_scroll < 0) {
                state->group_coach_scroll = 0;
            }
        }
    }

    snprintf(info, sizeof(info), "编组数量: %d   当前车厢数: %d",
             g_group_count, coach_count);
    tui_move(3, 1);
    tui_print_field(info, cols - 1);

    tui_move(4, 1);
    fputs("  ", stdout);
    tui_print_field("车次", 14);
    tui_print_field("节数", 4);
    tui_move(4, right_col);
    tui_print_field("车厢", 8);
    tui_print_field("座位", 6);
    tui_print_field("已占", 6);

    if (g_group_count == 0) {
        tui_move(5, 1);
        fputs("暂无编组，按 A 新建编组（自动生成 C1）", stdout);
        return;
    }

    row = 5;
    for (i = state->group_scroll;
         i < g_group_count && row <= rows - 3; ++i) {
        char number[16];

        tui_move(row, 1);
        if (i == state->group_selected) {
            fputs(C_ACTIVE, stdout);
        }
        fputs(i == state->group_selected ? "> " : "  ", stdout);
        tui_print_field(g_groups[i].train_id, 14);
        snprintf(number, sizeof(number), "%d",
                 tui_group_coach_count(&g_groups[i]));
        tui_print_field(number, 4);
        fputs(C_RESET, stdout);
        ++row;
    }

    if (group == nullptr || coach_count == 0) {
        return;
    }

    {
        int coach_index = state->group_coach_scroll;
        Coach *coach = tui_coach_at(group, coach_index);

        row = 5;
        while (coach != nullptr && row <= rows - 3) {
            char number[16];
            char used_text[16];

            tui_move(row, right_col);
            if (coach_index == state->group_coach_selected) {
                fputs(C_ACTIVE, stdout);
            }
            fputs(coach_index == state->group_coach_selected ? "> " : "  ",
                  stdout);
            tui_print_field(coach->id, 8);
            snprintf(number, sizeof(number), "%d", coach->seats.capacity);
            tui_print_field(number, 6);
            snprintf(used_text, sizeof(used_text), "%d",
                     tui_used_seat_count(&coach->seats));
            tui_print_field(used_text, 6);
            fputs(C_RESET, stdout);

            coach = coach->next;
            ++coach_index;
            ++row;
        }
    }
}

// 绘制当前选中车厢的座席静态链表视图。
static void tui_draw_seats(TuiState *state, int cols)
{
    Group *group = tui_selected_group(state);
    Coach *coach = tui_selected_coach(state);
    int used;
    int capacity;
    char info[128];
    int i;

    if (group == nullptr || coach == nullptr) {
        tui_move(3, 1);
        fputs("请先在编组页选择一节车厢", stdout);
        return;
    }

    capacity = coach->seats.capacity;
    if (state->seat_selected < 0) {
        state->seat_selected = 0;
    }
    if (state->seat_selected >= capacity) {
        state->seat_selected = capacity - 1;
    }
    used = tui_used_seat_count(&coach->seats);

    snprintf(info, sizeof(info),
             "车次 %s   车厢 %s   已占用: %d   空闲: %d   总计: %d",
             group->train_id, coach->id, used, capacity - used, capacity);
    tui_move(3, 1);
    tui_print_field(info, cols - 1);

    tui_move(4, 1);
    fputs("Sxx* = 已占用    Sxx = 空闲    方向键选择座席", stdout);

    for (i = 0; i < capacity; ++i) {
        int row = 5 + i / 10;
        int col = 1 + (i % 10) * 7;
        char cell[16];

        tui_move(row, col);
        if (i == state->seat_selected) {
            fputs(C_ACTIVE, stdout);
        } else if (coach->seats.slots[i].used != 0) {
            fputs(C_USED, stdout);
        } else {
            fputs(C_FREE, stdout);
        }
        snprintf(cell, sizeof(cell), "%s%c",
                 coach->seats.slots[i].id,
                 coach->seats.slots[i].used != 0 ? '*' : ' ');
        tui_print_field(cell, 7);
        fputs(C_RESET, stdout);
    }
}

// 清屏并绘制当前标签页。
static void tui_draw(TuiState *state)
{
    int rows;
    int cols;

    tui_get_size(&rows, &cols);
    fputs("\033[2J\033[H\033[?25l", stdout);
    if (rows < 16 || cols < 76) {
        int width = cols > 1 ? cols - 1 : 1;

        tui_move(1, 1);
        fputs(C_ERROR, stdout);
        tui_print_field("终端窗口太小，至少需要 16 行 x 76 列。按 Q 退出。",
                        width);
        fputs(C_RESET, stdout);
        fflush(stdout);
        return;
    }

    tui_draw_header(state, cols);
    if (state->tab == TAB_TRAINS) {
        tui_draw_trains(state, rows, cols);
    } else if (state->tab == TAB_GROUPS) {
        tui_draw_groups(state, rows, cols);
    } else {
        tui_draw_seats(state, cols);
    }
    tui_draw_footer(state, rows, cols);
    fflush(stdout);
}

// 复制字符串到定长字段，超长返回 -1。
static int tui_copy_field(char *dest, size_t size, const char *src)
{
    size_t len = strlen(src);

    if (len >= size) {
        return -1;
    }
    memcpy(dest, src, len + 1);
    return 0;
}

// 按表单输入并新增一个车次。
static void tui_add_train(TuiState *state)
{
    char id[64];
    char from[64];
    char to[64];
    char depart[32];
    char arrive[32];
    char seats_text[32];
    char *end = nullptr;
    Train train;
    long seats;

    if (!tui_read_line("车次编号（留空取消）: ", id, (int)sizeof(id)) ||
        id[0] == '\0') {
        tui_set_message(state, 0, "已取消新增车次");
        return;
    }
    if (!tui_read_line("出发站: ", from, (int)sizeof(from)) ||
        from[0] == '\0') {
        tui_set_message(state, 0, "已取消新增车次");
        return;
    }
    if (!tui_read_line("到达站: ", to, (int)sizeof(to)) ||
        to[0] == '\0') {
        tui_set_message(state, 0, "已取消新增车次");
        return;
    }
    if (!tui_read_line("出发时间 (HH:MM): ", depart,
                       (int)sizeof(depart)) ||
        depart[0] == '\0') {
        tui_set_message(state, 0, "已取消新增车次");
        return;
    }
    if (!tui_read_line("到达时间 (HH:MM): ", arrive,
                       (int)sizeof(arrive)) ||
        arrive[0] == '\0') {
        tui_set_message(state, 0, "已取消新增车次");
        return;
    }
    if (!tui_read_line("座席数: ", seats_text,
                       (int)sizeof(seats_text)) ||
        seats_text[0] == '\0') {
        tui_set_message(state, 0, "已取消新增车次");
        return;
    }

    if (tui_copy_field(train.id, sizeof(train.id), id) != 0 ||
        tui_copy_field(train.from, sizeof(train.from), from) != 0 ||
        tui_copy_field(train.to, sizeof(train.to), to) != 0 ||
        tui_copy_field(train.depart, sizeof(train.depart), depart) != 0 ||
        tui_copy_field(train.arrive, sizeof(train.arrive), arrive) != 0) {
        tui_set_message(state, 1, "字段长度超过限制，未新增车次");
        return;
    }

    seats = strtol(seats_text, &end, 10);
    if (end == seats_text || *end != '\0' ||
        seats <= 0 || seats > INT_MAX) {
        tui_set_message(state, 1, "座席数必须是正整数");
        return;
    }
    train.seats = (int)seats;

    if (seqlist_add(&state->trains, &train) != 0) {
        tui_set_message(state, 1, "车次数已达上限，未新增");
        return;
    }
    if (train_state_save(&state->trains) != 0) {
        (void)seqlist_del_by_id(&state->trains, train.id);
        tui_set_message(state, 1, "保存车次状态失败，已撤销新增");
        return;
    }

    state->filter_from[0] = '\0';
    state->filter_to[0] = '\0';
    state->train_selected = state->trains.length - 1;
    state->train_scroll = 0;
    tui_set_message(state, 0, "已新增车次 %s", train.id);
}

// 按表单修改当前选中车次的非编号字段。
static void tui_edit_train(TuiState *state)
{
    int index = tui_selected_train_index(state);
    Train original;
    Train updated;
    Train *target;
    char prompt[192];
    char input[64];
    char *end = nullptr;
    long seats;
    int changed = 0;

    if (index < 0) {
        tui_set_message(state, 1, "没有可修改的车次");
        return;
    }
    target = &state->trains.data[index];
    original = *target;
    updated = original;

    snprintf(prompt, sizeof(prompt), "起点 [%s]（回车保留）: ",
             original.from);
    if (!tui_read_line(prompt, input, (int)sizeof(input))) {
        tui_set_message(state, 0, "已取消修改车次");
        return;
    }
    if (input[0] != '\0') {
        if (tui_copy_field(updated.from, sizeof(updated.from),
                           input) != 0) {
            tui_set_message(state, 1, "起点字段过长，未修改");
            return;
        }
        changed = 1;
    }

    snprintf(prompt, sizeof(prompt), "终点 [%s]（回车保留）: ",
             original.to);
    if (!tui_read_line(prompt, input, (int)sizeof(input))) {
        tui_set_message(state, 0, "已取消修改车次");
        return;
    }
    if (input[0] != '\0') {
        if (tui_copy_field(updated.to, sizeof(updated.to), input) != 0) {
            tui_set_message(state, 1, "终点字段过长，未修改");
            return;
        }
        changed = 1;
    }

    snprintf(prompt, sizeof(prompt), "出发时间 [%s]（回车保留）: ",
             original.depart);
    if (!tui_read_line(prompt, input, (int)sizeof(input))) {
        tui_set_message(state, 0, "已取消修改车次");
        return;
    }
    if (input[0] != '\0') {
        if (tui_copy_field(updated.depart, sizeof(updated.depart),
                           input) != 0) {
            tui_set_message(state, 1, "出发时间字段过长，未修改");
            return;
        }
        changed = 1;
    }

    snprintf(prompt, sizeof(prompt), "到达时间 [%s]（回车保留）: ",
             original.arrive);
    if (!tui_read_line(prompt, input, (int)sizeof(input))) {
        tui_set_message(state, 0, "已取消修改车次");
        return;
    }
    if (input[0] != '\0') {
        if (tui_copy_field(updated.arrive, sizeof(updated.arrive),
                           input) != 0) {
            tui_set_message(state, 1, "到达时间字段过长，未修改");
            return;
        }
        changed = 1;
    }

    snprintf(prompt, sizeof(prompt), "座席数 [%d]（回车保留）: ",
             original.seats);
    if (!tui_read_line(prompt, input, (int)sizeof(input))) {
        tui_set_message(state, 0, "已取消修改车次");
        return;
    }
    if (input[0] != '\0') {
        seats = strtol(input, &end, 10);
        if (end == input || *end != '\0' ||
            seats <= 0 || seats > INT_MAX) {
            tui_set_message(state, 1, "座席数必须是正整数，未修改");
            return;
        }
        updated.seats = (int)seats;
        changed = 1;
    }

    if (!changed) {
        tui_set_message(state, 0, "车次内容未变化");
        return;
    }

    *target = updated;
    if (train_state_save(&state->trains) != 0) {
        *target = original;
        tui_set_message(state, 1, "保存车次状态失败，已撤销修改");
        return;
    }
    tui_set_message(state, 0, "已修改车次 %s", updated.id);
}

// 删除当前选中的车次。
static void tui_delete_train(TuiState *state)
{
    int index = tui_selected_train_index(state);
    char id[16];
    char question[96];

    if (index < 0) {
        tui_set_message(state, 1, "没有可删除的车次");
        return;
    }
    snprintf(id, sizeof(id), "%s", state->trains.data[index].id);
    snprintf(question, sizeof(question), "确认删除车次 %s？[y/N]: ", id);
    if (!tui_confirm(question)) {
        tui_set_message(state, 0, "已取消删除");
        return;
    }
    if (seqlist_del_by_id(&state->trains, id) != 0) {
        tui_set_message(state, 1, "车次不存在");
        return;
    }
    if (train_state_save(&state->trains) != 0) {
        tui_set_message(state, 1, "车次已删除，但保存状态失败");
        return;
    }
    tui_set_message(state, 0, "已删除车次 %s", id);
}

// 按起点或终点设置车次筛选条件。
static void tui_filter_train(TuiState *state, int by_from)
{
    char buffer[64];
    const char *prompt;
    char *target;
    size_t target_size;

    if (by_from) {
        prompt = "按起点筛选（留空清除）: ";
        target = state->filter_from;
        target_size = sizeof(state->filter_from);
    } else {
        prompt = "按终点筛选（留空清除）: ";
        target = state->filter_to;
        target_size = sizeof(state->filter_to);
    }

    if (!tui_read_line(prompt, buffer, (int)sizeof(buffer))) {
        return;
    }
    if (strlen(buffer) >= target_size) {
        tui_set_message(state, 1, "筛选条件过长");
        return;
    }
    (void)tui_copy_field(target, target_size, buffer);
    state->train_selected = 0;
    state->train_scroll = 0;
    tui_set_message(state, 0, by_from ? "已更新起点筛选" : "已更新终点筛选");
}

// 清除车次筛选条件。
static void tui_clear_filters(TuiState *state)
{
    state->filter_from[0] = '\0';
    state->filter_to[0] = '\0';
    state->train_selected = 0;
    state->train_scroll = 0;
    tui_set_message(state, 0, "已清除筛选条件");
}

// 同时保存编组定义和座席占用状态，成功返回 0。
static int tui_save_group_all(void)
{
    if (group_save_state(g_groups, g_group_count) != 0) {
        return -1;
    }
    return seat_state_save(g_groups, g_group_count);
}

// 读取 1..SEAT_TOTAL 的座位数；成功返回 1，取消返回 0，失败返回 -1。
static int tui_read_seat_count(TuiState *state, const char *prompt,
                               int *seat_count)
{
    char text[32];
    char *end = nullptr;
    long value;

    if (!tui_read_line(prompt, text, (int)sizeof(text)) ||
        text[0] == '\0') {
        tui_set_message(state, 0, "已取消");
        return 0;
    }
    value = strtol(text, &end, 10);
    if (end == text || *end != '\0' ||
        value < 1 || value > SEAT_TOTAL) {
        tui_set_message(state, 1, "座位数必须在 1-%d 之间", SEAT_TOTAL);
        return -1;
    }
    *seat_count = (int)value;
    return 1;
}

// 新建车次编组，自动生成默认车厢 C1。
static void tui_add_group(TuiState *state)
{
    char train_id[64];
    int seat_count;

    if (!tui_read_line("车次编号（留空取消）: ", train_id,
                       (int)sizeof(train_id)) ||
        train_id[0] == '\0') {
        tui_set_message(state, 0, "已取消新建编组");
        return;
    }
    if (strlen(train_id) >= sizeof(g_groups[0].train_id)) {
        tui_set_message(state, 1, "车次编号过长");
        return;
    }
    if (group_find(g_groups, g_group_count, train_id) != nullptr) {
        tui_set_message(state, 1, "该车次已有编组");
        return;
    }
    if (tui_read_seat_count(state, "C1 座位数（1-60，留空取消）: ",
                            &seat_count) != 1) {
        return;
    }
    if (group_create_train(g_groups, &g_group_count, train_id,
                           seat_count) != 0) {
        tui_set_message(state, 1, "无法新建编组");
        return;
    }
    if (tui_save_group_all() != 0) {
        tui_set_message(state, 1, "编组已创建，但保存状态失败");
        return;
    }

    state->group_selected = g_group_count - 1;
    state->group_coach_selected = 0;
    state->seat_selected = 0;
    tui_set_message(state, 0, "已为 %s 新建编组 C1（%d 座）",
                    train_id, seat_count);
}

// 向当前选中编组追加一节车厢。
static void tui_add_coach(TuiState *state)
{
    Group *group = tui_selected_group(state);
    char coach_id[64];
    int seat_count;

    if (group == nullptr) {
        tui_set_message(state, 1, "请先新建或选择编组");
        return;
    }
    if (!tui_read_line("车厢编号（留空取消）: ", coach_id,
                       (int)sizeof(coach_id)) ||
        coach_id[0] == '\0') {
        tui_set_message(state, 0, "已取消添加车厢");
        return;
    }
    if (strlen(coach_id) >= sizeof(((Coach *)0)->id)) {
        tui_set_message(state, 1, "车厢编号过长");
        return;
    }
    if (group_find_coach(group, coach_id) != nullptr) {
        tui_set_message(state, 1, "该车厢已存在");
        return;
    }
    if (tui_read_seat_count(state, "座位数（1-60，留空取消）: ",
                            &seat_count) != 1) {
        return;
    }
    if (group_add_coach(g_groups, &g_group_count, group->train_id,
                        coach_id, seat_count) != 0) {
        tui_set_message(state, 1, "无法添加车厢");
        return;
    }
    if (tui_save_group_all() != 0) {
        tui_set_message(state, 1, "车厢已添加，但保存状态失败");
        return;
    }

    state->group_coach_selected = tui_group_coach_count(group) - 1;
    state->seat_selected = 0;
    tui_set_message(state, 0, "已为 %s 添加车厢 %s（%d 座）",
                    group->train_id, coach_id, seat_count);
}

// 删除当前选中的车厢；删掉最后一节时同时删除编组。
static void tui_delete_coach(TuiState *state)
{
    Group *group = tui_selected_group(state);
    Coach *coach = tui_selected_coach(state);
    char train_id[16];
    char coach_id[16];
    char question[128];

    if (group == nullptr || coach == nullptr) {
        tui_set_message(state, 1, "没有选中的车厢");
        return;
    }
    snprintf(train_id, sizeof(train_id), "%s", group->train_id);
    snprintf(coach_id, sizeof(coach_id), "%s", coach->id);
    snprintf(question, sizeof(question),
             "确认删除 %s / %s 车厢？[y/N]: ", train_id, coach_id);
    if (!tui_confirm(question)) {
        tui_set_message(state, 0, "已取消删除车厢");
        return;
    }

    if (group_del_coach(g_groups, &g_group_count, train_id,
                        coach_id) != 0) {
        tui_set_message(state, 1, "删除车厢失败");
        return;
    }
    if (tui_save_group_all() != 0) {
        tui_set_message(state, 1, "车厢已删除，但保存状态失败");
        return;
    }

    state->group_coach_selected = 0;
    state->group_coach_scroll = 0;
    state->seat_selected = 0;
    if (g_group_count == 0) {
        state->group_selected = 0;
        state->group_scroll = 0;
        tui_set_message(state, 0, "已删除 %s 的最后一节车厢，编组已移除",
                        train_id);
    } else {
        if (state->group_selected >= g_group_count) {
            state->group_selected = g_group_count - 1;
        }
        tui_set_message(state, 0, "已删除 %s 的车厢 %s",
                        train_id, coach_id);
    }
}

// 为当前选中的车厢分配一个座席并保存状态。
static void tui_allocate_one(TuiState *state)
{
    Group *group = tui_selected_group(state);
    Coach *coach = tui_selected_coach(state);
    char id[8];
    int i;

    if (group == nullptr || coach == nullptr) {
        tui_set_message(state, 1, "请先在编组页选择车厢");
        return;
    }
    if (seat_alloc(&coach->seats, id) != 0) {
        tui_set_message(state, 1, "该车厢座席已满，无法继续分配");
        return;
    }
    if (seat_state_save(g_groups, g_group_count) != 0) {
        tui_set_message(state, 1, "已分配座席，但保存状态失败");
        return;
    }
    for (i = 0; i < coach->seats.capacity; ++i) {
        if (strcmp(coach->seats.slots[i].id, id) == 0) {
            state->seat_selected = i;
            break;
        }
    }
    tui_set_message(state, 0, "已为 %s / %s 分配座席 %s",
                    group->train_id, coach->id, id);
}

// 为当前选中车厢按指定数量连续分配座席并保存状态。
static void tui_allocate_many(TuiState *state)
{
    Group *group = tui_selected_group(state);
    Coach *coach = tui_selected_coach(state);
    char text[32];
    char *end = nullptr;
    long value;
    int requested;
    int allocated = 0;
    int i;
    char last_id[8];
    char id[8];

    if (group == nullptr || coach == nullptr) {
        tui_set_message(state, 1, "请先在编组页选择车厢");
        return;
    }
    if (!tui_read_line("要分配的座席数量（留空取消）: ", text,
                       (int)sizeof(text)) ||
        text[0] == '\0') {
        tui_set_message(state, 0, "已取消批量分配");
        return;
    }
    value = strtol(text, &end, 10);
    if (end == text || *end != '\0' || value <= 0 || value > INT_MAX) {
        tui_set_message(state, 1, "座席数量必须是正整数");
        return;
    }
    requested = (int)value;
    last_id[0] = '\0';

    for (i = 0; i < requested; ++i) {
        if (seat_alloc(&coach->seats, id) != 0) {
            break;
        }
        snprintf(last_id, sizeof(last_id), "%s", id);
        ++allocated;
    }
    if (allocated == 0) {
        tui_set_message(state, 1, "该车厢座席已满，没有分配任何座席");
        return;
    }
    if (seat_state_save(g_groups, g_group_count) != 0) {
        tui_set_message(state, 1, "座席已分配，但保存状态失败");
        return;
    }

    for (i = 0; i < coach->seats.capacity; ++i) {
        if (strcmp(coach->seats.slots[i].id, last_id) == 0) {
            state->seat_selected = i;
            break;
        }
    }
    if (allocated < requested) {
        tui_set_message(state, 1, "已为 %s / %s 分配 %d 个，座席已满",
                        group->train_id, coach->id, allocated);
    } else {
        tui_set_message(state, 0,
                        "已为 %s / %s 分配 %d 个座席，最后一个为 %s",
                        group->train_id, coach->id, allocated, last_id);
    }
}

// 释放当前选中的座席并保存状态。
static void tui_release_seat(TuiState *state)
{
    Group *group = tui_selected_group(state);
    Coach *coach = tui_selected_coach(state);
    int index = state->seat_selected;
    char seat_id[8];
    char question[128];

    if (group == nullptr || coach == nullptr) {
        tui_set_message(state, 1, "请先在编组页选择车厢");
        return;
    }
    if (index < 0 || index >= coach->seats.capacity) {
        tui_set_message(state, 1, "没有选中的座席");
        return;
    }
    if (coach->seats.slots[index].used == 0) {
        tui_set_message(state, 1, "座席 %s 当前空闲",
                        coach->seats.slots[index].id);
        return;
    }
    snprintf(seat_id, sizeof(seat_id), "%s",
             coach->seats.slots[index].id);
    snprintf(question, sizeof(question),
             "确认释放 %s / %s / %s？[y/N]: ",
             group->train_id, coach->id, seat_id);
    if (!tui_confirm(question)) {
        tui_set_message(state, 0, "已取消释放座席");
        return;
    }
    if (seat_free(&coach->seats, seat_id) != 0) {
        tui_set_message(state, 1, "座席释放失败");
        return;
    }
    if (seat_state_save(g_groups, g_group_count) != 0) {
        tui_set_message(state, 1, "座席已释放，但保存状态失败");
        return;
    }
    tui_set_message(state, 0, "已释放 %s / %s 的座席 %s",
                    group->train_id, coach->id, seat_id);
}

// 处理车次页面的键盘操作。
static void tui_handle_train_key(TuiState *state, int key)
{
    int visible[MAX_TRAINS];
    int count = tui_visible_trains(state, visible);

    switch (key) {
    case KEY_UP:
        if (state->train_selected > 0) {
            --state->train_selected;
        }
        break;
    case KEY_DOWN:
        if (state->train_selected + 1 < count) {
            ++state->train_selected;
        }
        break;
    case 'a':
    case 'A':
        tui_add_train(state);
        break;
    case 'd':
    case 'D':
        tui_delete_train(state);
        break;
    case 'e':
    case 'E':
        tui_edit_train(state);
        break;
    case 'f':
    case 'F':
        tui_filter_train(state, 1);
        break;
    case 't':
    case 'T':
        tui_filter_train(state, 0);
        break;
    case 'c':
    case 'C':
        tui_clear_filters(state);
        break;
    default:
        break;
    }
}

// 处理编组页面的键盘操作。
static void tui_handle_group_key(TuiState *state, int key)
{
    Group *group = tui_selected_group(state);
    int count = (group != nullptr) ? tui_group_coach_count(group) : 0;

    switch (key) {
    case KEY_UP:
        if (state->group_selected > 0) {
            --state->group_selected;
        }
        state->group_coach_selected = 0;
        state->group_coach_scroll = 0;
        state->seat_selected = 0;
        break;
    case KEY_DOWN:
        if (state->group_selected + 1 < g_group_count) {
            ++state->group_selected;
        }
        state->group_coach_selected = 0;
        state->group_coach_scroll = 0;
        state->seat_selected = 0;
        break;
    case KEY_LEFT:
        if (state->group_coach_selected > 0) {
            --state->group_coach_selected;
        }
        state->seat_selected = 0;
        break;
    case KEY_RIGHT:
        if (state->group_coach_selected + 1 < count) {
            ++state->group_coach_selected;
        }
        state->seat_selected = 0;
        break;
    case 'a':
    case 'A':
        tui_add_group(state);
        break;
    case 'c':
    case 'C':
        tui_add_coach(state);
        break;
    case 'd':
    case 'D':
        tui_delete_coach(state);
        break;
    default:
        break;
    }
}

// 处理座席页面的键盘操作。
static void tui_handle_seat_key(TuiState *state, int key)
{
    Coach *coach = tui_selected_coach(state);
    int capacity = (coach != nullptr) ? coach->seats.capacity : 0;

    switch (key) {
    case KEY_UP:
        if (state->seat_selected >= 10) {
            state->seat_selected -= 10;
        }
        break;
    case KEY_DOWN:
        if (state->seat_selected + 10 < capacity) {
            state->seat_selected += 10;
        }
        break;
    case KEY_LEFT:
        if (state->seat_selected % 10 != 0) {
            --state->seat_selected;
        }
        break;
    case KEY_RIGHT:
        if (state->seat_selected % 10 != 9 &&
            state->seat_selected + 1 < capacity) {
            ++state->seat_selected;
        }
        break;
    case 'a':
    case 'A':
        tui_allocate_one(state);
        break;
    case 'm':
    case 'M':
        tui_allocate_many(state);
        break;
    case 'f':
    case 'F':
        tui_release_seat(state);
        break;
    default:
        break;
    }
}

// 运行交互式终端界面，正常退出返回 0。
int run_tui(void)
{
    TuiState state;
    int key;

    memset(&state, 0, sizeof(state));
    state.tab = TAB_TRAINS;

    if (train_state_load(&state.trains) != 0) {
        return 1;
    }
    tui_set_message(&state, 0, "就绪：Tab 切换页面，Q 退出");

    if (tui_terminal_enter() != 0) {
        return 1;
    }

    tui_draw(&state);
    while (!g_stop) {
        key = tui_read_key();
        if (g_stop) {
            break;
        }
        if (key == KEY_NONE) {
            if (g_resize) {
                g_resize = 0;
                tui_draw(&state);
            }
            continue;
        }
        if (key == 3 || key == 'q' || key == 'Q') {
            break;
        }
        if (key == '\t') {
            state.tab = (state.tab + 1) % TAB_COUNT;
        } else if (state.tab == TAB_TRAINS) {
            tui_handle_train_key(&state, key);
        } else if (state.tab == TAB_GROUPS) {
            tui_handle_group_key(&state, key);
        } else {
            tui_handle_seat_key(&state, key);
        }
        tui_draw(&state);
    }

    tui_terminal_restore();
    return 0;
}