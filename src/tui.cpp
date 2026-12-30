// src/tui.cpp - 基于 ANSI 转义和 termios 的交互式终端界面

#include "railsys.hpp"

#include <cctype>
#include <cerrno>
#include <climits>
#include <cstdarg>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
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
#define C_WARN "\033[1;33m"
#define C_ARRIVED "\033[1;35m"
#define C_RUNNING "\033[1;32m"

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
    TAB_CREATE,
    TAB_GROUPS,
    TAB_COUNT,
    TAB_STATIONS = TAB_COUNT,
    TAB_SEATS = TAB_COUNT + 1,
    TAB_PASSENGERS = TAB_COUNT + 2,
    TAB_ROUTE = TAB_COUNT + 3
};

typedef struct {
    RailsysState *core;
    int tab;
    int train_selected;
    int train_scroll;
    char filter_from[32];
    char filter_to[32];
    char filter_id[16];
    char create_filter_from[32];
    char create_filter_to[32];
    char create_filter_id[16];
    int create_selected;
    int create_scroll;
    int station_selected;
    int station_scroll;
    char station_filter_city[32];
    char station_filter_station[32];
    char group_filter_id[16];
    char dest_filter_city[32];
    char dest_filter_station[32];
    int station_return_tab;
    int group_selected;
    int group_scroll;
    int group_coach_selected;
    int group_coach_scroll;
    int seat_selected;
    int seat_row_scroll;
    int passenger_selected;
    int passenger_scroll;
    int seat_return_tab;
    int passenger_return_tab;
    char message[160];
    int message_is_error;
    time_t clock_now;
    time_t clock_last_real;
} TuiState;

static const char *const kTabNames[TAB_COUNT] = {"车次", "列车", "编组"};

static int tui_require_edit(TuiState *state);
static int tui_copy_field(char *dest, size_t size, const char *src);
static int tui_visible_stations(const TuiState *state, int *visible,
                                const char *city, const char *name);
static int tui_text_width(const char *text);
static int tui_note_lines(const TuiState *state, const char *lines[8]);
static int tui_hint_lines(const TuiState *state, const char *lines[16]);
static int tui_train_state(const TuiState *state, const Train *train);
static int tui_content_width(int cols);
static void tui_clear_region(int top, int left, int height, int width);
static void tui_popup_frame(int top, int left, int height, int width,
                            const char *title);

// 将 TUI 内部时钟格式化为 HH:MM:SS。
static void tui_clock_text(const TuiState *state, char *out, size_t size)
{
    struct tm tm_value;

    if (localtime_r(&state->clock_now, &tm_value) == nullptr) {
        snprintf(out, size, "--:--:--");
        return;
    }
    snprintf(out, size, "%02d:%02d:%02d",
             tm_value.tm_hour, tm_value.tm_min, tm_value.tm_sec);
}

// 让内部时钟随真实时间前进。
static void tui_clock_tick(TuiState *state)
{
    time_t real_now = time(nullptr);

    if (real_now > state->clock_last_real) {
        state->clock_now += real_now - state->clock_last_real;
        state->clock_last_real = real_now;
    }
}

// 将内部时钟调整至本机现实时间。
static void tui_clock_reset(TuiState *state)
{
    state->clock_now = time(nullptr);
    state->clock_last_real = state->clock_now;
}

// 解析 +1h、-30m、+10s 等时间增量，成功返回 1，失败返回 -1。
static int tui_parse_time_delta(const char *text, long *delta)
{
    const char *p = text;
    long total = 0;
    int any = 0;

    while (*p != '\0') {
        int sign = 1;
        long value = 0;
        char unit;

        while (*p == ' ' || *p == '\t') {
            ++p;
        }
        if (*p == '\0') {
            break;
        }
        if (*p == '+' || *p == '-') {
            sign = (*p == '-') ? -1 : 1;
            ++p;
        }
        if (!isdigit((unsigned char)*p)) {
            return -1;
        }
        while (isdigit((unsigned char)*p)) {
            value = value * 10 + (*p - '0');
            if (value > 1000000L) {
                return -1;
            }
            ++p;
        }
        unit = (char)tolower((unsigned char)*p);
        if (unit == 'h') {
            value *= 3600L;
        } else if (unit == 'm') {
            value *= 60L;
        } else if (unit != 's') {
            return -1;
        }
        ++p;
        total += sign * value;
        any = 1;
    }
    if (!any) {
        return -1;
    }
    *delta = total;
    return 1;
}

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
static int tui_read_key(int timeout_ms)
{
    unsigned char ch;
    unsigned char code;

    if (g_stop) {
        return KEY_NONE;
    }
    if (!tui_read_byte(timeout_ms, &ch)) {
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

// 页面内容左边界；左侧提示栏启用时右移。
static int g_page_left = 1;

// 打印一条指定字符的水平分隔线。
static void tui_hline(int row, int cols, char ch)
{
    int i;
    int width = tui_content_width(cols);

    tui_move(row, g_page_left);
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

// 将服务层错误显示到底部状态栏。
static void tui_report_error(TuiState *state, const RailsysError *error)
{
    if (error->message[0] != '\0') {
        tui_set_message(state, 1, "%s", error->message);
    } else {
        tui_set_message(state, 1, "操作失败");
    }
}

// 判断文本是否包含筛选关键字。
static int tui_text_contains(const char *text, const char *query)
{
    return query[0] == '\0' || strstr(text, query) != nullptr;
}

// 根据单一筛选条件生成可见车次下标列表。
static int tui_visible_trains(const TuiState *state, int *visible)
{
    int i;
    int count = 0;

    for (i = 0; i < state->core->trains.length; ++i) {
        const Train *train = &state->core->trains.data[i];

        if (state->filter_from[0] != '\0' &&
            !tui_text_contains(train->from, state->filter_from)) {
            continue;
        }
        if (state->filter_to[0] != '\0' &&
            !tui_text_contains(train->to, state->filter_to)) {
            continue;
        }
        if (state->filter_id[0] != '\0' &&
            !tui_text_contains(train->id, state->filter_id)) {
            continue;
        }
        visible[count] = i;
        ++count;
    }
    for (i = 1; i < count; ++i) {
        int index = visible[i];
        const char *depart = state->core->trains.data[index].depart;
        int j = i - 1;

        while (j >= 0 &&
               strcmp(state->core->trains.data[visible[j]].depart,
                      depart) > 0) {
            visible[j + 1] = visible[j];
            --j;
        }
        visible[j + 1] = index;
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
// 编组页可见编组：按车次编号筛选。
static int tui_visible_groups(const TuiState *state, int *visible)
{
    int count = 0;
    int i;

    for (i = 0; i < state->core->group_count; ++i) {
        const char *id = state->core->groups[i].train_id;

        if (state->group_filter_id[0] != '\0' &&
            strstr(id, state->group_filter_id) == nullptr) {
            continue;
        }
        visible[count++] = i;
    }
    return count;
}

static Group *tui_selected_group(TuiState *state)
{
    int visible[MAX_GROUPS];
    int count = tui_visible_groups(state, visible);

    if (count <= 0) {
        return nullptr;
    }
    if (state->group_selected < 0) {
        state->group_selected = 0;
    }
    if (state->group_selected >= count) {
        state->group_selected = count - 1;
    }
    return &state->core->groups[visible[state->group_selected]];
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
    char date_info[64];
    char time_text[16];
    int i;

    tui_move(1, g_page_left);
    fputs(C_TITLE "railsys" C_RESET "    ", stdout);
    for (i = 0; i < TAB_COUNT; ++i) {
        if (i == state->tab ||
            ((state->tab == TAB_SEATS ||
              state->tab == TAB_PASSENGERS) && i == TAB_GROUPS)) {
            fputs(C_ACTIVE, stdout);
        }
        printf("[%s]", kTabNames[i]);
        fputs(C_RESET " ", stdout);
    }
    tui_clock_text(state, time_text, sizeof(time_text));
    snprintf(date_info, sizeof(date_info), "%s",
             state->core->current_date);
    tui_move(1, g_page_left + 47);
    fputs(C_WARN, stdout);
    fputs(date_info, stdout);
    fputs(" ", stdout);
    fputs(time_text, stdout);
    fputs(C_RESET, stdout);
    if (!date_can_edit(state->core->current_date,
                       state->core->today)) {
        fputs(C_DIM " [只读]" C_RESET, stdout);
    }
    fputs(C_RESET, stdout);
    tui_hline(2, cols, '=');
}

// 左侧提示栏宽度（含分隔线）。
static int g_left_bar_width = 24;

static int tui_left_bar_width(void)
{
    return g_left_bar_width;
}

// 是否启用左侧提示栏。
static int tui_left_bar_on(int cols)
{
    (void)cols;
    return 1;
}

// 内容区可用宽度：扣除左侧栏。
static int tui_content_width(int cols)
{
    int width = cols - g_page_left;

    return width > 0 ? width : 1;
}

// 当前页面的快捷键提示，每项一行。
static int tui_hint_lines(const TuiState *state,
                          const char *lines[16])
{
    int count = 0;

    if (state->tab == TAB_TRAINS) {
        lines[count++] = "↑/↓ 选择";
        lines[count++] = "Enter 路线";
        lines[count++] = "E 修改";
        lines[count++] = "D 删除";
        lines[count++] = "F 筛选";
        lines[count++] = "C 清除筛选";
        lines[count++] = "Tab 下一页";
        lines[count++] = "q 上一页";
        lines[count++] = "p 站点页";
        lines[count++] = "Esc 退出";
        lines[count++] = "R 重启";
    } else if (state->tab == TAB_CREATE) {
        lines[count++] = "↑/↓ 选模板";
        lines[count++] = "Enter 创建";
        lines[count++] = "A 全部开行";
        lines[count++] = "F 筛选";
        lines[count++] = "C 清除筛选";
        lines[count++] = "Tab 下一页";
        lines[count++] = "q 上一页";
        lines[count++] = "p 站点页";
        lines[count++] = "Esc 退出";
        lines[count++] = "R 重启";
    } else if (state->tab == TAB_STATIONS) {
        lines[count++] = "↑/↓ 选择";
        lines[count++] = "F 筛选";
        lines[count++] = "C 清除筛选";
        lines[count++] = "p 返回";
        lines[count++] = "q 返回";
        lines[count++] = "Esc 退出";
        lines[count++] = "R 重启";
    } else if (state->tab == TAB_PASSENGERS) {
        lines[count++] = "↑/↓ 切换乘客";
        lines[count++] = "A 添加空记录";
        lines[count++] = "q 返回座席";
        lines[count++] = "Esc 退出";
        lines[count++] = "R 重启";
    } else if (state->tab == TAB_GROUPS) {
        lines[count++] = "↑/↓ 选编组";
        lines[count++] = "←/→ 选车厢";
        lines[count++] = "Enter 座席";
        lines[count++] = "A 新建编组";
        lines[count++] = "C 入栈";
        lines[count++] = "E 改车型";
        lines[count++] = "D 出栈";
        lines[count++] = "F 筛选车次";
        lines[count++] = "X 清空座席";
        lines[count++] = "p 站点页";
        lines[count++] = "Esc 退出";
        lines[count++] = "R 重启";
    } else {
        lines[count++] = "方向键 选座";
        lines[count++] = "Enter 乘客";
        lines[count++] = "A 分配";
        lines[count++] = "M 批量分配";
        lines[count++] = "F 释放";
        lines[count++] = "q 返回";
        lines[count++] = "Esc 退出";
        lines[count++] = "R 重启";
    }
    return count;
}

// 左侧提示栏：快捷键在上，空一行后显示注释。
static void tui_draw_left_bar(int rows, int cols, const TuiState *state)
{
    const char *hints[16];
    const char *notes[8];
    int hint_count = tui_hint_lines(state, hints);
    int note_count = tui_note_lines(state, notes);
    int i;
    int base;

    for (i = 0; i < rows - 2; ++i) {
        tui_move(i + 1, tui_left_bar_width());
        fputs(C_DIM, stdout);
        fputc('|', stdout);
        fputs(C_RESET, stdout);
    }
    for (i = 0; i < hint_count && 3 + i <= rows - 4; ++i) {
        tui_move(3 + i, 1);
        fputs(C_TITLE, stdout);
        tui_print_field(hints[i], tui_left_bar_width() - 1);
        fputs(C_RESET, stdout);
    }
    base = 3 + hint_count + 1;
    for (i = 0; i < note_count && base + i <= rows - 4; ++i) {
        tui_move(base + i, 1);
        fputs(C_TITLE, stdout);
        tui_print_field(notes[i], tui_left_bar_width() - 1);
        fputs(C_RESET, stdout);
    }
    (void)cols;
}

// 当前页面的注释，每项一行。
static int tui_note_lines(const TuiState *state, const char *lines[8])
{
    int count = 0;

    if (state->tab == TAB_TRAINS) {
        lines[count++] = "绿色: 运行中";
        lines[count++] = "紫色: 已到达";
        lines[count++] = "黄色: 跨日";
    } else if (state->tab == TAB_CREATE) {
        lines[count++] = "起点=当前站";
        lines[count++] = "终点: 方向键选择";
        lines[count++] = "出发时间: 方向键选择";
        lines[count++] = "终点自动轮换";
    } else if (state->tab == TAB_STATIONS) {
        lines[count++] = "F 筛选站点/城市";
        lines[count++] = "C 清除筛选";
        lines[count++] = "本页只读";
    } else if (state->tab == TAB_PASSENGERS) {
        lines[count++] = "来源: 当前编组";
        lines[count++] = "新增记录为空";
    } else if (state->tab == TAB_GROUPS) {
        lines[count++] = "栈式编组";
        lines[count++] = "车厢自动编号 N号车";
        lines[count++] = "运行中不可改编组";
    } else {
        lines[count++] = "字母每排独立";
        lines[count++] = "卧铺右侧过道";
    }
    return count;
}

// 绘制状态栏和底部注释（窄屏时）。
static void tui_draw_footer(const TuiState *state, int rows, int cols)
{
    const char *notes[8];
    int note_count = tui_note_lines(state, notes);
    int status_row = rows - 2;
    int width = cols > 1 ? cols - 1 : 1;
    int i;
    int row = rows - 4;

    (void)notes;
    (void)note_count;
    (void)row;
    (void)i;
    tui_move(status_row, 1);
    fputs(state->message_is_error ? C_ERROR : C_OK, stdout);
    tui_print_field(state->message[0] != '\0' ? state->message : "就绪",
                    width);
    fputs(C_RESET, stdout);
    tui_hline(rows - 1, cols, '-');
}

// 当前 TUI 时钟的分钟数。
static int tui_clock_minutes(const TuiState *state)
{
    struct tm tm_value;

    if (localtime_r(&state->clock_now, &tm_value) == nullptr) {
        return 0;
    }
    return tm_value.tm_hour * 60 + tm_value.tm_min;
}

// 将 HH:MM 解析为分钟，失败返回 -1。
static int tui_parse_hhmm(const char *text)
{
    int hour;
    int minute;

    if (strlen(text) < 5 || text[2] != ':') {
        return -1;
    }
    hour = (text[0] - '0') * 10 + (text[1] - '0');
    minute = (text[3] - '0') * 10 + (text[4] - '0');
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59) {
        return -1;
    }
    return hour * 60 + minute;
}

// 车次状态：0 未出发，1 运行中，2 已到达。
static int tui_train_state(const TuiState *state, const Train *train)
{
    int depart = tui_parse_hhmm(train->depart);
    int arrive = tui_parse_hhmm(train->arrive);
    int now = tui_clock_minutes(state);

    if (depart < 0 || arrive < 0) {
        return 0;
    }
    if (strcmp(train->depart, train->arrive) > 0) {
        arrive += 24 * 60;
    }
    if (now >= arrive) {
        return 2;
    }
    if (now >= depart) {
        return 1;
    }
    return 0;
}

// 判断车次是否跨日：到达时间早于出发时间。
static int tui_is_cross_day(const Train *train)
{
    return strcmp(train->depart, train->arrive) > 0;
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

    snprintf(info, sizeof(info), "匹配: %d 条", count);
    if (state->filter_from[0] != '\0') {
        snprintf(info + strlen(info), sizeof(info) - strlen(info),
                 "  起点: %s", state->filter_from);
    }
    if (state->filter_to[0] != '\0') {
        snprintf(info + strlen(info), sizeof(info) - strlen(info),
                 "  终点: %s", state->filter_to);
    }
    if (state->filter_id[0] != '\0') {
        snprintf(info + strlen(info), sizeof(info) - strlen(info),
                 "  ID: %s", state->filter_id);
    }
    tui_move(3, g_page_left);
    tui_print_field(info, tui_content_width(cols));

    tui_move(4, g_page_left);
    fputs("  ", stdout);
    tui_print_field("ID", 8);
    tui_print_field("起点", 10);
    tui_print_field("终点", 10);
    tui_print_field("出发", 6);
    tui_print_field("到达", 6);
    tui_print_field("当前站", 10);
    tui_print_field("总座", 6);
    tui_print_field("已占", 6);
    tui_print_field("空余", 6);

    if (count == 0) {
        tui_move(5, g_page_left);
        fputs("没有匹配的车次", stdout);
        return;
    }

    row = 5;
    for (i = start; i < count && row <= rows - 4; ++i) {
        const Train *train = &state->core->trains.data[visible[i]];
        TrainSeatStats stats;

        int train_state = tui_train_state(state, train);
        int arrived = (train_state == 2);
        const char *row_color = (train_state == 2)
                                    ? C_ARRIVED
                                    : (train_state == 1
                                           ? C_RUNNING
                                           : (i == state->train_selected
                                                  ? C_ACTIVE : ""));

        service_train_seat_stats(state->core, train->id, &stats);
        tui_move(row, g_page_left);
        fputs(row_color, stdout);
        fputs(i == state->train_selected ? "> " : "  ", stdout);
        tui_print_field(train->id, 8);
        tui_print_field(train->from, 10);
        tui_print_field(train->to, 10);
        tui_print_field(train->depart, 6);
        if (tui_is_cross_day(train) && !arrived) {
            fputs(C_WARN, stdout);
        }
        tui_print_field(train->arrive, 6);
        if (tui_is_cross_day(train) && !arrived) {
            fputs(C_RESET, stdout);
            fputs(row_color, stdout);
        }
        tui_print_field(arrived ? train->to
                                : train->current_station, 10);
        snprintf(number, sizeof(number), "%d", stats.total);
        tui_print_field(number, 6);
        snprintf(number, sizeof(number), "%d", stats.occupied);
        tui_print_field(number, 6);
        snprintf(number, sizeof(number), "%d", stats.free);
        tui_print_field(number, 6);
        fputs(C_RESET, stdout);
        ++row;
    }
}

// 判断模板是否已在当前日期创建。
static int tui_template_created(const TuiState *state, const char *id)
{
    return seqlist_find_by_id(&state->core->trains, id) != nullptr;
}

// 判断模板是否匹配列车页的分项筛选条件。
static int tui_template_matches(const TuiState *state, const Train *tmpl)
{
    const Train *created = seqlist_find_by_id(&state->core->trains,
                                              tmpl->id);

    if (state->create_filter_from[0] != '\0' &&
        !tui_text_contains(tmpl->current_station,
                           state->create_filter_from)) {
        return 0;
    }
    if (state->create_filter_to[0] != '\0') {
        if (created == nullptr ||
            !tui_text_contains(created->to,
                               state->create_filter_to)) {
            return 0;
        }
    }
    if (state->create_filter_id[0] != '\0' &&
        !tui_text_contains(tmpl->id, state->create_filter_id)) {
        return 0;
    }
    return 1;
}

// 生成列车页可见模板下标：已创建优先，再按模板顺序。
static int tui_visible_templates(const TuiState *state, int *visible)
{
    int pass;
    int i;
    int count = 0;

    for (pass = 0; pass < 2; ++pass) {
        for (i = 0; i < state->core->templates.length; ++i) {
            const Train *tmpl = &state->core->templates.data[i];
            int created = tui_template_created(state, tmpl->id);

            if ((pass == 0) != (created != 0)) {
                continue;
            }
            if (!tui_template_matches(state, tmpl)) {
                continue;
            }
            visible[count] = i;
            ++count;
        }
    }
    return count;
}

// 返回当前选中的车次模板，没有模板时返回 nullptr。
static Train *tui_selected_template(TuiState *state)
{
    int visible[MAX_TRAINS];
    int count = tui_visible_templates(state, visible);

    if (count <= 0) {
        state->create_selected = 0;
        return nullptr;
    }
    if (state->create_selected < 0) {
        state->create_selected = 0;
    }
    if (state->create_selected >= count) {
        state->create_selected = count - 1;
    }
    return &state->core->templates.data[visible[state->create_selected]];
}

// 绘制模板库：已创建模板置顶并高亮，支持单一筛选。
static void tui_draw_create(TuiState *state, int rows, int cols)
{
    int visible[MAX_TRAINS];
    int count = tui_visible_templates(state, visible);
    int total = state->core->templates.length;
    int capacity = rows - 7;
    int row;
    int i;
    char info[192];

    if (capacity < 1) {
        capacity = 1;
    }
    if (count == 0) {
        state->create_selected = 0;
        state->create_scroll = 0;
    } else {
        if (state->create_selected < 0) {
            state->create_selected = 0;
        }
        if (state->create_selected >= count) {
            state->create_selected = count - 1;
        }
        if (state->create_selected < state->create_scroll) {
            state->create_scroll = state->create_selected;
        }
        if (state->create_selected >= state->create_scroll + capacity) {
            state->create_scroll = state->create_selected - capacity + 1;
        }
        if (state->create_scroll < 0) {
            state->create_scroll = 0;
        }
    }

    snprintf(info, sizeof(info), "模板: %d  匹配: %d %s", total, count,
             date_can_edit(state->core->current_date,
                           state->core->today) ? "" : "[只读]");
    if (state->create_filter_from[0] != '\0') {
        snprintf(info + strlen(info), sizeof(info) - strlen(info),
                 "  起点: %s", state->create_filter_from);
    }
    if (state->create_filter_to[0] != '\0') {
        snprintf(info + strlen(info), sizeof(info) - strlen(info),
                 "  终点: %s", state->create_filter_to);
    }
    if (state->create_filter_id[0] != '\0') {
        snprintf(info + strlen(info), sizeof(info) - strlen(info),
                 "  ID: %s", state->create_filter_id);
    }
    tui_move(3, g_page_left);
    tui_print_field(info, tui_content_width(cols));

    tui_move(4, g_page_left);
    fputs("  ", stdout);
    tui_print_field("ID", 8);
    tui_print_field("当前站", 14);
    tui_print_field("状态", 8);

    if (count == 0) {
        tui_move(5, g_page_left);
        fputs("没有匹配的模板", stdout);
        return;
    }

    row = 5;
    for (i = state->create_scroll;
         i < count && row <= rows - 4; ++i) {
        const Train *train = &state->core->templates.data[visible[i]];
        const Train *created_train =
            seqlist_find_by_id(&state->core->trains, train->id);
        int created = (created_train != nullptr);
        const char *station = train->current_station;

        if (created &&
            tui_train_state(state, created_train) == 2) {
            station = created_train->to;
        }

        tui_move(row, g_page_left);
        if (i == state->create_selected) {
            fputs(C_ACTIVE, stdout);
        } else if (created) {
            fputs(C_OK, stdout);
        }
        fputs(i == state->create_selected ? "> " : "  ", stdout);
        tui_print_field(train->id, 8);
        tui_print_field(station, 14);
        tui_print_field(created ? "已创建" : "未创建", 8);
        fputs(C_RESET, stdout);
        ++row;
    }
}

// 计算 UTF-8 文本的终端显示宽度。
static int tui_text_width(const char *text)
{
    const char *cursor = text;
    int used = 0;

    while (*cursor != '\0') {
        unsigned int codepoint;
        int length = tui_utf8_decode(cursor, &codepoint);

        if (length <= 0) {
            break;
        }
        used += tui_codepoint_width(codepoint);
        cursor += length;
    }
    return used;
}

// 用空格清除一块矩形区域。
static void tui_clear_region(int top, int left, int height, int width)
{
    int row;
    int column;
    char blank[256];

    if (width >= (int)sizeof(blank)) {
        width = (int)sizeof(blank) - 1;
    }
    if (width < 1) {
        return;
    }
    memset(blank, ' ', (size_t)width);
    blank[width] = '\0';
    for (row = 0; row < height; ++row) {
        tui_move(top + row, left);
        fputs(blank, stdout);
    }
    (void)column;
}

// 绘制弹窗边框和标题。
static void tui_popup_frame(int top, int left, int height, int width,
                            const char *title)
{
    int row;
    int i;
    int title_width = tui_text_width(title);

    tui_move(top, left);
    fputc('+', stdout);
    for (i = 0; i < width - 2; ++i) {
        fputc('-', stdout);
    }
    fputc('+', stdout);
    if (title_width > 0 && title_width <= width - 6) {
        tui_move(top, left + 2);
        fputs(" ", stdout);
        fputs(C_TITLE, stdout);
        fputs(title, stdout);
        fputs(C_RESET, stdout);
        fputs(" ", stdout);
    }
    for (row = 1; row < height - 1; ++row) {
        tui_move(top + row, left);
        fputc('|', stdout);
        tui_move(top + row, left + width - 1);
        fputc('|', stdout);
    }
    tui_move(top + height - 1, left);
    fputc('+', stdout);
    for (i = 0; i < width - 2; ++i) {
        fputc('-', stdout);
    }
    fputc('+', stdout);
}

// 弹窗列表选择，可指定初始下标：返回选中下标，取消返回 -1。
static int tui_pick_index_from(const char *title,
                               const char *const *items,
                               int count, int start)
{
    int selected = start;
    int scroll = start > 0 ? start : 0;
    int rows;
    int cols;
    int last_top = 0;
    int last_left = 0;
    int last_height = 0;
    int last_width = 0;

    if (count <= 0) {
        return -1;
    }
    if (selected < 0) {
        selected = 0;
    }
    if (selected >= count) {
        selected = count - 1;
    }
    while (!g_stop) {
        int visible;
        int height;
        int width = 34;
        int top;
        int left;
        int line;
        int i;

        tui_get_size(&rows, &cols);
        visible = count < 12 ? count : 12;
        if (visible > rows - 4) {
            visible = rows - 4;
        }
        if (visible < 1) {
            visible = 1;
        }
        for (i = 0; i < count; ++i) {
            int item_width = tui_text_width(items[i]) + 8;

            if (item_width > width) {
                width = item_width;
            }
        }
        if (width > cols - 4) {
            width = cols - 4;
        }
        if (width < 20) {
            width = 20;
        }
        height = visible + 2;
        top = (rows - height) / 2;
        left = (cols - width) / 2;
        if (top < 1) {
            top = 1;
        }
        if (left < 1) {
            left = 1;
        }

        if (selected < scroll) {
            scroll = selected;
        }
        if (selected >= scroll + visible) {
            scroll = selected - visible + 1;
        }

        if (last_height > 0) {
            tui_clear_region(last_top, last_left, last_height,
                             last_width);
        }
        last_top = top;
        last_left = left;
        last_height = height;
        last_width = width;

        tui_popup_frame(top, left, height, width, title);
        for (line = 0; line < visible && scroll + line < count;
             ++line) {
            int index = scroll + line;

            tui_move(top + 1 + line, left + 2);
            if (index == selected) {
                fputs(C_ACTIVE, stdout);
            }
            printf("%s%s", index == selected ? "> " : "  ",
                   items[index]);
            fputs(C_RESET, stdout);
        }
        tui_move(top + height - 1, left + 2);
        fputs("↑↓选择 Enter确认 q取消", stdout);
        fflush(stdout);
        {
            int key = tui_read_key(1000);

            if (key == KEY_ESC || key == 3) {
                tui_clear_region(top, left, height, width);
                g_stop = 1;
                return -1;
            }
            if (key == 'q' || key == 'Q') {
                tui_clear_region(top, left, height, width);
                return -1;
            }
            if (key == KEY_UP && selected > 0) {
                --selected;
            } else if (key == KEY_DOWN && selected + 1 < count) {
                ++selected;
            } else if (key == '\r' || key == '\n') {
                tui_clear_region(top, left, height, width);
                return selected;
            }
        }
    }
    return -1;
}

// 通用列表选择：返回选中下标，取消返回 -1。
static int tui_pick_index(const char *title, const char *const *items,
                          int count)
{
    return tui_pick_index_from(title, items, count, 0);
}

// 选择终点站，支持城市/站点筛选；取消返回 -1。
static int tui_pick_destination(TuiState *state, const char *origin)
{
    int visible[MAX_STATIONS];
    int selected = 0;
    int scroll = 0;
    int rows;
    int cols;
    int last_top = 0;
    int last_left = 0;
    int last_height = 0;
    int last_width = 0;

    (void)origin;
    if (state->core->stations.length <= 0) {
        tui_set_message(state, 1, "站点数据为空");
        return -1;
    }
    while (!g_stop) {
        int count = tui_visible_stations(state, visible,
                                         state->dest_filter_city,
                                         state->dest_filter_station);
        int kept = 0;
        int scan;

        for (scan = 0; scan < count; ++scan) {
            const Station *candidate =
                &state->core->stations.data[visible[scan]];

            if (origin != nullptr &&
                strcmp(candidate->station, origin) == 0) {
                continue;
            }
            if (state->core->rail_lines.length > 0 &&
                !rail_station_allowed_terminal(state->core,
                                               candidate->station)) {
                continue;
            }
            visible[kept++] = visible[scan];
        }
        count = kept;
        int visible_rows;
        int height;
        int width = 30;
        int top;
        int left;
        int line;
        int i;
        char header[128];

        tui_get_size(&rows, &cols);
        visible_rows = count < 12 ? count : 12;
        if (visible_rows < 1) {
            visible_rows = 1;
        }
        if (visible_rows > rows - 6) {
            visible_rows = rows - 6;
        }
        for (i = 0; i < count; ++i) {
            const Station *station =
                &state->core->stations.data[visible[i]];
            int item_width = tui_text_width(station->city) +
                             tui_text_width(station->station) + 10;

            if (item_width > width) {
                width = item_width;
            }
        }
        if (width > cols - 4) {
            width = cols - 4;
        }
        if (width < 24) {
            width = 24;
        }
        height = visible_rows + 3;
        top = (rows - height) / 2;
        left = (cols - width) / 2;
        if (top < 1) {
            top = 1;
        }
        if (left < 1) {
            left = 1;
        }
        if (count == 0) {
            selected = 0;
            scroll = 0;
        } else {
            if (selected < 0) {
                selected = 0;
            }
            if (selected >= count) {
                selected = count - 1;
            }
            if (selected < scroll) {
                scroll = selected;
            }
            if (selected >= scroll + visible_rows) {
                scroll = selected - visible_rows + 1;
            }
        }

        if (last_height > 0) {
            tui_clear_region(last_top, last_left, last_height,
                             last_width);
        }
        last_top = top;
        last_left = left;
        last_height = height;
        last_width = width;

        snprintf(header, sizeof(header), "选择车站  站点:%s 城市:%s",
                 state->dest_filter_city[0] != '\0'
                     ? state->dest_filter_city : "(全部)",
                 state->dest_filter_station[0] != '\0'
                     ? state->dest_filter_station : "(全部)");
        tui_popup_frame(top, left, height, width, header);
        for (line = 0; line < visible_rows && scroll + line < count;
             ++line) {
            int index = scroll + line;
            const Station *station =
                &state->core->stations.data[visible[index]];

            tui_move(top + 1 + line, left + 2);
            if (index == selected) {
                fputs(C_ACTIVE, stdout);
            }
            printf("%s%-12s %s", index == selected ? "> " : "  ",
                   station->station, station->city);
            fputs(C_RESET, stdout);
        }
        if (count == 0) {
            tui_move(top + 1, left + 2);
            fputs("没有匹配站点", stdout);
        }
        tui_move(top + height - 1, left + 2);
        fputs("↑↓选择 Enter确认 F筛选 C清除 q取消", stdout);
        fflush(stdout);
        {
            int key = tui_read_key(1000);

            if (key == KEY_ESC || key == 3) {
                tui_clear_region(top, left, height, width);
                g_stop = 1;
                return -1;
            }
            if (key == 'q' || key == 'Q') {
                tui_clear_region(top, left, height, width);
                return -1;
            }
            if (key == 'f' || key == 'F') {
                char city[32];
                char station[32];

                if (tui_read_line("站点筛选（留空跳过）: ", station,
                                  (int)sizeof(station)) &&
                    tui_read_line("城市筛选（留空跳过）: ", city,
                                  (int)sizeof(city))) {
                    (void)tui_copy_field(state->dest_filter_city,
                                         sizeof(state->dest_filter_city),
                                         city);
                    (void)tui_copy_field(
                        state->dest_filter_station,
                        sizeof(state->dest_filter_station), station);
                    selected = 0;
                    scroll = 0;
                }
            } else if (key == 'c' || key == 'C') {
                state->dest_filter_city[0] = '\0';
                state->dest_filter_station[0] = '\0';
                selected = 0;
                scroll = 0;
            } else if (key == KEY_UP && selected > 0) {
                --selected;
            } else if (key == KEY_DOWN && selected + 1 < count) {
                ++selected;
            } else if ((key == '\r' || key == '\n') && count > 0) {
                int picked = visible[selected];

                tui_clear_region(top, left, height, width);
                return picked;
            }
        }
    }
    return -1;
}

// 选择小时，取消返回 -1。
static int tui_pick_hour(const char *title, int default_hour)
{
    const char *items[24];
    char text[24][8];
    int i;
    int start = 0;

    for (i = 0; i < 24; ++i) {
        snprintf(text[i], sizeof(text[i]), "%02d", i);
        items[i] = text[i];
    }
    if (default_hour >= 0 && default_hour < 24) {
        start = default_hour;
    }
    if (start > 0) {
        int picked = tui_pick_index_from(title, items, 24, start);

        return picked;
    }
    return tui_pick_index(title, items, 24);
}

// 选择分钟（5 分钟步长），取消返回 -1。
static int tui_pick_minute(const char *title)
{
    const char *items[60];
    char text[60][8];
    int i;

    for (i = 0; i < 60; ++i) {
        snprintf(text[i], sizeof(text[i]), "%02d", i);
        items[i] = text[i];
    }
    return tui_pick_index(title, items, 60);
}

// 通过方向键选择时间，写入 HH:MM；取消返回 -1。
static int tui_pick_time(const char *title, int default_hour,
                         char *out, size_t size)
{
    int hour = tui_pick_hour(title, default_hour);
    int minute;

    if (hour < 0) {
        return -1;
    }
    minute = tui_pick_minute(title);
    if (minute < 0) {
        return -1;
    }
    snprintf(out, size, "%02d:%02d", hour, minute);
    return 0;
}

// 将当前选中的车次模板创建到当前日期。
static void tui_create_from_template(TuiState *state)
{
    Train *template_train = tui_selected_template(state);
    Train train;
    RailsysError error;
    char to[64];
    char depart[32];
    char arrive[32];
    char effective_station[32];

    if (template_train == nullptr) {
        tui_set_message(state, 1, "模板库为空");
        return;
    }
    if (!tui_require_edit(state)) {
        return;
    }
    if (daily_template_station(state->core, template_train->id,
                               state->core->current_date,
                               effective_station) != 0) {
        snprintf(effective_station, sizeof(effective_station), "%s",
                 template_train->current_station);
    }
    {
        Group *g = group_find(state->core->groups,
                              state->core->group_count,
                              template_train->id);

        if (g == nullptr || g->head == nullptr) {
            tui_set_message(state, 1,
                            "列车 %s 尚未编组，请先完成编组后再发车",
                            template_train->id);
            return;
        }
    }
    if (state->core->rail_lines.length > 0) {
        to[0] = '\0';
    } else {
        int index = tui_pick_destination(state, effective_station);

        if (index < 0) {
            tui_set_message(state, 0, "已取消创建车次");
            return;
        }
        snprintf(to, sizeof(to), "%s",
                 state->core->stations.data[index].station);
    }
    if (tui_pick_time("选择出发时间", 8, depart,
                      sizeof(depart)) != 0) {
        tui_set_message(state, 0, "已取消创建车次");
        return;
    }
    if (state->core->rail_lines.length == 0) {
        if (tui_pick_time("选择到达时间", 10, arrive,
                          sizeof(arrive)) != 0) {
            tui_set_message(state, 0, "已取消创建车次");
            return;
        }
    } else {
        arrive[0] = '\0';
    }

    memset(&train, 0, sizeof(train));
    if (tui_copy_field(train.id, sizeof(train.id),
                       template_train->id) != 0 ||
        tui_copy_field(train.current_station,
                       sizeof(train.current_station),
                       effective_station) != 0 ||
        tui_copy_field(train.from, sizeof(train.from),
                       effective_station) != 0 ||
        tui_copy_field(train.to, sizeof(train.to), to) != 0 ||
        tui_copy_field(train.depart, sizeof(train.depart),
                       depart) != 0 ||
        tui_copy_field(train.arrive, sizeof(train.arrive),
                       arrive) != 0) {
        tui_set_message(state, 1, "字段长度超过限制，未创建车次");
        return;
    }
    if (service_train_add(state->core, &train, &error) != 0) {
        tui_report_error(state, &error);
        return;
    }
    state->filter_from[0] = '\0';
    state->filter_to[0] = '\0';
    state->filter_id[0] = '\0';
    state->create_filter_from[0] = '\0';
    state->create_filter_to[0] = '\0';
    state->create_filter_id[0] = '\0';
    state->tab = TAB_TRAINS;
    state->train_selected = state->core->trains.length - 1;
    state->train_scroll = 0;
    {
        Train *created = seqlist_find_by_id(&state->core->trains,
                                            train.id);

        tui_set_message(state, 0, "已在 %s 创建车次 %s → %s",
                        state->core->current_date, train.id,
                        created != nullptr ? created->to : train.to);
    }
}

// 判断站点是否匹配城市/站点子串筛选。
static int tui_station_matches(const Station *station, const char *city,
                               const char *name)
{
    if (city[0] != '\0' && strstr(station->city, city) == nullptr) {
        return 0;
    }
    if (name[0] != '\0' && strstr(station->station, name) == nullptr) {
        return 0;
    }
    return 1;
}

// 生成符合筛选条件的站点下标。
// 站点等级排序权重：特等 0，一等 1，二等 2，三等 3。
static int tui_station_rank(const Station *station)
{
    if (strstr(station->grade, "特等") != nullptr) {
        return 0;
    }
    if (strstr(station->grade, "一等") != nullptr) {
        return 1;
    }
    if (strstr(station->grade, "二等") != nullptr) {
        return 2;
    }
    if (strstr(station->grade, "三等") != nullptr) {
        return 3;
    }
    if (strstr(station->grade, "四等") != nullptr) {
        return 4;
    }
    if (strstr(station->grade, "五等") != nullptr) {
        return 5;
    }
    return 6;
}

static int tui_visible_stations(const TuiState *state, int *visible,
                                const char *city, const char *name)
{
    int count = 0;
    int i;

    for (i = 0; i < state->core->stations.length; ++i) {
        if (tui_station_matches(&state->core->stations.data[i],
                                city, name)) {
            visible[count] = i;
            ++count;
        }
    }
    for (i = 1; i < count; ++i) {
        int index = visible[i];
        int rank = tui_station_rank(&state->core->stations.data[index]);
        int j = i - 1;

        while (j >= 0 &&
               tui_station_rank(&state->core->stations.data[visible[j]])
                   > rank) {
            visible[j + 1] = visible[j];
            --j;
        }
        visible[j + 1] = index;
    }
    return count;
}

// 绘制真实站点列表，支持城市/站点筛选。
static void tui_draw_stations(TuiState *state, int rows, int cols)
{
    int visible[MAX_STATIONS];
    int capacity = rows - 7;
    int total = state->core->stations.length;
    int count = tui_visible_stations(state, visible,
                                     state->station_filter_city,
                                     state->station_filter_station);
    int cities = 0;
    int row;
    int i;
    char info[192];

    if (capacity < 1) {
        capacity = 1;
    }
    for (i = 0; i < total; ++i) {
        if (i == 0 ||
            strcmp(state->core->stations.data[i].city,
                   state->core->stations.data[i - 1].city) != 0) {
            ++cities;
        }
    }
    if (count == 0) {
        state->station_selected = 0;
        state->station_scroll = 0;
    } else {
        if (state->station_selected < 0) {
            state->station_selected = 0;
        }
        if (state->station_selected >= count) {
            state->station_selected = count - 1;
        }
        if (state->station_selected < state->station_scroll) {
            state->station_scroll = state->station_selected;
        }
        if (state->station_selected >= state->station_scroll + capacity) {
            state->station_scroll = state->station_selected - capacity + 1;
        }
        if (state->station_scroll < 0) {
            state->station_scroll = 0;
        }
    }

    snprintf(info, sizeof(info), "站点: %d  城市: %d  匹配: %d",
             total, cities, count);
    if (state->station_filter_city[0] != '\0') {
        snprintf(info + strlen(info), sizeof(info) - strlen(info),
                 "  城市: %s", state->station_filter_city);
    }
    if (state->station_filter_station[0] != '\0') {
        snprintf(info + strlen(info), sizeof(info) - strlen(info),
                 "  站点: %s", state->station_filter_station);
    }
    tui_move(3, g_page_left);
    tui_print_field(info, tui_content_width(cols));
    tui_move(4, g_page_left);
    fputs("  ", stdout);
    tui_print_field("站点", 18);
    tui_print_field("城市", 10);
    tui_print_field("等级", 8);

    if (total == 0) {
        tui_move(5, g_page_left);
        fputs("站点数据为空，请检查 data/stations.csv", stdout);
        return;
    }
    if (count == 0) {
        tui_move(5, g_page_left);
        fputs("没有匹配的站点", stdout);
        return;
    }

    row = 5;
    for (i = state->station_scroll;
         i < count && row <= rows - 4; ++i) {
        const Station *station =
            &state->core->stations.data[visible[i]];

        tui_move(row, g_page_left);
        if (i == state->station_selected) {
            fputs(C_ACTIVE, stdout);
        }
        fputs(i == state->station_selected ? "> " : "  ", stdout);
        tui_print_field(station->station, 18);
        tui_print_field(station->city, 10);
        tui_print_field(station->grade, 8);
        fputs(C_RESET, stdout);
        ++row;
    }
}

// 打印“标签: 值”；放不下时值换到下一行，返回占用行数。
static int tui_print_wrapped(int row, int col, const char *label,
                             const char *value, int width)
{
    int label_width = tui_text_width(label);
    int value_width = tui_text_width(value);
    int used;

    if (label_width + value_width <= width) {
        tui_move(row, col);
        fputs(label, stdout);
        fputs(value, stdout);
        used = label_width + value_width;
        while (used < width) {
            fputc(' ', stdout);
            ++used;
        }
        return 1;
    }
    tui_move(row, col);
    fputs(label, stdout);
    used = label_width;
    while (used < width) {
        fputc(' ', stdout);
        ++used;
    }
    tui_move(row + 1, col);
    fputs(value, stdout);
    used = value_width;
    while (used < width) {
        fputc(' ', stdout);
        ++used;
    }
    return 2;
}

// 绘制当前选中车次的经停路线。
static void tui_draw_route(TuiState *state, int rows, int cols)
{
    int index = tui_selected_train_index(state);
    const Train *train = nullptr;
    int width = tui_content_width(cols);
    int row;
    int i;
    char info[192];

    if (index >= 0) {
        train = &state->core->trains.data[index];
    }
    if (train == nullptr) {
        tui_move(3, g_page_left);
        fputs("没有可查看的车次", stdout);
        return;
    }
    snprintf(info, sizeof(info), "车次 %s  %s → %s  %s → %s  经停 %d 站",
             train->id, train->from, train->to, train->depart,
             train->arrive, train->stop_count);
    tui_move(3, g_page_left);
    tui_print_field(info, width);
    tui_move(4, g_page_left);
    fputs("  ", stdout);
    tui_print_field("序号", 6);
    tui_print_field("车站", 16);
    tui_print_field("到达", 8);
    tui_print_field("发车", 8);

    if (train->stop_count == 0) {
        tui_move(5, g_page_left);
        fputs("该车次暂无经停路线", stdout);
        return;
    }
    row = 5;
    for (i = 0; i < train->stop_count && row <= rows - 4; ++i) {
        char seq_text[16];

        tui_move(row, g_page_left);
        if (i == 0 || i == train->stop_count - 1) {
            fputs(C_TITLE, stdout);
        }
        snprintf(seq_text, sizeof(seq_text), "%d", i + 1);
        fputs("  ", stdout);
        tui_print_field(seq_text, 6);
        tui_print_field(train->stop_station[i], 16);
        tui_print_field(train->stop_arrive[i], 8);
        tui_print_field(train->stop_depart[i], 8);
        fputs(C_RESET, stdout);
        ++row;
    }
}

// 绘制当前编组对应车次的乘客名单（纵向排列）。
static void tui_draw_passengers(TuiState *state, int rows, int cols)
{
    Group *group = tui_selected_group(state);
    int visible[MAX_PASSENGERS];
    int capacity;
    int count = 0;
    int row;
    int i;
    char info[192];
    char text[128];
    int width = tui_content_width(cols);
    int block = 10;

    if (group != nullptr) {
        for (i = 0; i < state->core->passengers.length; ++i) {
            if (strcmp(state->core->passengers.data[i].train_id,
                       group->train_id) == 0) {
                visible[count] = i;
                ++count;
            }
        }
    }
    capacity = (rows - 6) / block;
    if (capacity < 1) {
        capacity = 1;
    }
    if (count == 0) {
        state->passenger_selected = 0;
        state->passenger_scroll = 0;
    } else {
        if (state->passenger_selected < 0) {
            state->passenger_selected = 0;
        }
        if (state->passenger_selected >= count) {
            state->passenger_selected = count - 1;
        }
        if (state->passenger_selected < state->passenger_scroll) {
            state->passenger_scroll = state->passenger_selected;
        }
        if (state->passenger_selected >=
            state->passenger_scroll + capacity) {
            state->passenger_scroll =
                state->passenger_selected - capacity + 1;
        }
        if (state->passenger_scroll < 0) {
            state->passenger_scroll = 0;
        }
    }

    snprintf(info, sizeof(info), "乘客名单: %s  共 %d 人  %s",
             group != nullptr ? group->train_id : "(未选择编组)",
             count, state->core->current_date);
    tui_move(3, g_page_left);
    tui_print_field(info, width);

    row = 5;
    if (count == 0) {
        tui_move(row, g_page_left);
        fputs("乘客序号: 0 / 0", stdout);
        row += 1;
        row += tui_print_wrapped(row, g_page_left, "姓名: ", "(空)", width);
        row += tui_print_wrapped(row, g_page_left, "身份证号码: ", "(空)",
                                 width);
        row += tui_print_wrapped(row, g_page_left, "手机号码: ", "(空)",
                                 width);
        row += tui_print_wrapped(row, g_page_left, "电子邮箱: ", "(空)",
                                 width);
        (void)tui_print_wrapped(row, g_page_left, "车厢号: ", "-", width);
        return;
    }

    for (i = state->passenger_scroll;
         i < count && i < state->passenger_scroll + capacity; ++i) {
        const Passenger *passenger =
            &state->core->passengers.data[visible[i]];

        tui_move(row, g_page_left);
        if (i == state->passenger_selected) {
            fputs(C_ACTIVE, stdout);
        }
        snprintf(text, sizeof(text), "乘客序号: %d / %d",
                 i + 1, count);
        tui_print_field(text, width);
        fputs(C_RESET, stdout);
        row += 1;

        row += tui_print_wrapped(row, g_page_left, "姓名: ",
                                 passenger->name[0] != '\0'
                                     ? passenger->name : "(空)", width);
        row += tui_print_wrapped(row, g_page_left, "身份证号码: ",
                                 passenger->id_number[0] != '\0'
                                     ? passenger->id_number : "(空)",
                                 width);
        row += tui_print_wrapped(row, g_page_left, "手机号码: ",
                                 passenger->phone[0] != '\0'
                                     ? passenger->phone : "(空)",
                                 width);
        row += tui_print_wrapped(row, g_page_left, "电子邮箱: ",
                                 passenger->email[0] != '\0'
                                     ? passenger->email : "(空)",
                                 width);
        snprintf(text, sizeof(text), "%s   座位号: %s",
                 passenger->coach_id, passenger->seat_id);
        row += tui_print_wrapped(row, g_page_left, "车厢号: ", text,
                                 width);
        if (passenger->board[0] != '\0' && passenger->alight[0] != '\0') {
            snprintf(text, sizeof(text), "%s → %s",
                     passenger->board, passenger->alight);
            row += tui_print_wrapped(row, g_page_left, "乘车区间: ",
                                     text, width);
        }
        row += 1;
    }
}

// 绘制编组列表、选中编组的车厢和车厢座席容量。
static void tui_draw_groups(TuiState *state, int rows, int cols)
{
    int visible[MAX_GROUPS];
    int count = tui_visible_groups(state, visible);
    int capacity = rows - 7;
    int right_col = g_page_left + 23;
    int row;
    int i;
    char info[160];
    Group *group = nullptr;
    int coach_count = 0;

    if (capacity < 1) {
        capacity = 1;
    }
    if (count == 0) {
        state->group_selected = 0;
        state->group_scroll = 0;
        state->group_coach_selected = 0;
        state->group_coach_scroll = 0;
    } else {
        if (state->group_selected < 0) {
            state->group_selected = 0;
        }
        if (state->group_selected >= count) {
            state->group_selected = count - 1;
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
        group = &state->core->groups[visible[state->group_selected]];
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

    snprintf(info, sizeof(info),
             "编组数量: %d   匹配: %d   当前车厢数: %d", 
             state->core->group_count, count, coach_count);
    if (state->group_filter_id[0] != '\0') {
        snprintf(info + strlen(info), sizeof(info) - strlen(info),
                 "   车次筛选: %s", state->group_filter_id);
    }
    tui_move(3, g_page_left);
    tui_print_field(info, tui_content_width(cols));

    tui_move(4, g_page_left);
    fputs("  ", stdout);
    tui_print_field("车次", 14);
    tui_print_field("节数", 4);
    tui_move(4, right_col);
    tui_print_field("车厢", 8);
    tui_print_field("类型", 10);
    tui_print_field("座位", 6);
    tui_print_field("已占", 6);

    if (count == 0) {
        tui_move(5, g_page_left);
        fputs("没有匹配的编组", stdout);
        return;
    }

    row = 5;
    for (i = state->group_scroll;
         i < count && row <= rows - 4; ++i) {
        char number[16];

        tui_move(row, g_page_left);
        if (i == state->group_selected) {
            fputs(C_ACTIVE, stdout);
        }
        fputs(i == state->group_selected ? "> " : "  ", stdout);
        tui_print_field(state->core->groups[visible[i]].train_id, 14);
        snprintf(number, sizeof(number), "%d",
                 tui_group_coach_count(&state->core->groups[visible[i]]));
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
        while (coach != nullptr && row <= rows - 4) {
            char number[16];
            char used_text[16];
            const CoachType *type =
                coach_type_find(&state->core->coach_types, coach->type_id);

            tui_move(row, right_col);
            if (coach_index == state->group_coach_selected) {
                fputs(C_ACTIVE, stdout);
            }
            fputs(coach_index == state->group_coach_selected ? "> " : "  ",
                  stdout);
            tui_print_field(coach->id, 8);
            tui_print_field(type != nullptr ? type->name : coach->type_id,
                            10);
            snprintf(number, sizeof(number), "%d", coach->seats.capacity);
            tui_print_field(number, 6);
            {
                int used = 0;
                int slot;

                for (slot = 0; slot < coach->seats.capacity; ++slot) {
                    if (coach->seats.slots[slot].used != 0) {
                        ++used;
                    }
                }
                snprintf(used_text, sizeof(used_text), "%d", used);
            }
            tui_print_field(used_text, 6);
            fputs(C_RESET, stdout);
            coach = coach->next;
            ++coach_index;
            ++row;
        }
    }
}

// 绘制当前编组对应车次的乘客名单（纵向排列）。
static void tui_draw_seats(TuiState *state, int cols)
{
    Group *group = tui_selected_group(state);
    Coach *coach = tui_selected_coach(state);
    const CoachType *type = nullptr;
    int used;
    int capacity;
    int columns;
    int visible_rows;
    char info[128];

    if (group == nullptr || coach == nullptr) {
        tui_move(3, g_page_left);
        fputs("请先在编组页选择一节车厢", stdout);
        return;
    }
    type = coach_type_find(&state->core->coach_types, coach->type_id);
    capacity = coach->seats.capacity;
    columns = coach->columns > 0 ? coach->columns : 1;
    if (capacity == 0) {
        state->seat_selected = 0;
        state->seat_row_scroll = 0;
        snprintf(info, sizeof(info),
                 "车次 %s   车厢 %s   %s不载客，座位数 0",
                 group->train_id, coach->id,
                 type != nullptr ? type->name : "该车厢");
        tui_move(3, g_page_left);
        tui_print_field(info, tui_content_width(cols));
        return;
    }
    if (state->seat_selected < 0) {
        state->seat_selected = 0;
    }
    if (state->seat_selected >= capacity) {
        state->seat_selected = capacity - 1;
    }
    visible_rows = 13;
    {
        int sep = (type != nullptr) ? type->row_separator : 0;
        int total_rows = coach->rows;
        int total_lines = total_rows;
        int selected_row = state->seat_selected / columns;
        int selected_line;

        if (sep > 0 && total_rows > 1) {
            total_lines += (total_rows - 1) / sep;
        }
        selected_line = selected_row;
        if (sep > 0) {
            selected_line += selected_row / sep;
        }
        if (selected_line < state->seat_row_scroll) {
            state->seat_row_scroll = selected_line;
        }
        if (selected_line >= state->seat_row_scroll + visible_rows) {
            state->seat_row_scroll = selected_line - visible_rows + 1;
        }
        if (state->seat_row_scroll < 0) {
            state->seat_row_scroll = 0;
        }
        if (state->seat_row_scroll > total_lines - 1) {
            state->seat_row_scroll = total_lines > 0 ? total_lines - 1 : 0;
        }
    }
    used = tui_used_seat_count(&coach->seats);

    snprintf(info, sizeof(info),
             "车次 %s  车厢 %s  %s  已占: %d 空闲: %d 总: %d",
             group->train_id, coach->id,
             type != nullptr ? type->name : "车厢",
             used, capacity - used, capacity);
    tui_move(3, g_page_left);
    tui_print_field(info, tui_content_width(cols));

    {
        int sep = (type != nullptr) ? type->row_separator : 0;
        int row;
        int total_rows = coach->rows;

        for (row = 0; row < total_rows; ++row) {
            int display_line = row + (sep > 0 ? row / sep : 0);
            int visible_row = display_line - state->seat_row_scroll;
            int column;

            for (column = 0; column < columns; ++column) {
                int index = row * columns + column;
                int col = g_page_left + 8 + column * 4;
                char cell[16];

                if (index >= capacity) {
                    break;
                }
                if (visible_row < 0 || visible_row >= visible_rows) {
                    continue;
                }
                if (type != nullptr && type->aisle_after > 0 &&
                    column >= type->aisle_after) {
                    col += 4;
                }
                tui_move(5 + visible_row, col);
                if (index == state->seat_selected) {
                    fputs(C_ACTIVE, stdout);
                } else if (coach->seats.slots[index].used != 0) {
                    fputs(C_USED, stdout);
                } else {
                    fputs(C_FREE, stdout);
                }
                snprintf(cell, sizeof(cell), "%s%c",
                         coach->seats.slots[index].id,
                         coach->seats.slots[index].used != 0 ? '*' : ' ');
                tui_print_field(cell, 4);
                fputs(C_RESET, stdout);
            }
            if (sep > 0 && (row + 1) % sep == 0 && row + 1 < total_rows) {
                int sep_line = display_line + 1;
                int sep_visible = sep_line - state->seat_row_scroll;

                if (sep_visible >= 0 && sep_visible < visible_rows) {
                    tui_move(5 + sep_visible, g_page_left);
                    fputs(C_DIM
                          "----------------------------------------"
                          C_RESET, stdout);
                }
            }
        }
    }
}

// 清屏并绘制当前标签页。
static void tui_draw(TuiState *state)
{
    int rows;
    int cols;

    tui_get_size(&rows, &cols);
    fputs("\033[2J\033[H\033[?25l", stdout);
    if (rows < 24 || cols < 76) {
        int width = cols > 1 ? cols - 1 : 1;

        tui_move(1, 1);
        fputs(C_ERROR, stdout);
        tui_print_field("终端窗口太小，至少需要 24 行 x 76 列。按 Q 退出。",
                        width);
        fputs(C_RESET, stdout);
        fflush(stdout);
        return;
    }

    if (cols >= 110) {
        g_left_bar_width = 22;
    } else if (cols >= 90) {
        g_left_bar_width = 16;
    } else {
        g_left_bar_width = 12;
    }
    g_page_left = tui_left_bar_width() + 2;
    tui_draw_header(state, cols);
    if (state->tab == TAB_TRAINS) {
        tui_draw_trains(state, rows, cols);
    } else if (state->tab == TAB_CREATE) {
        tui_draw_create(state, rows, cols);
    } else if (state->tab == TAB_STATIONS) {
        tui_draw_stations(state, rows, cols);
    } else if (state->tab == TAB_GROUPS) {
        tui_draw_groups(state, rows, cols);
    } else if (state->tab == TAB_PASSENGERS) {
        tui_draw_passengers(state, rows, cols);
    } else if (state->tab == TAB_ROUTE) {
        tui_draw_route(state, rows, cols);
    } else {
        tui_draw_seats(state, cols);
    }
    tui_draw_footer(state, rows, cols);
    if (tui_left_bar_on(cols)) {
        tui_draw_left_bar(rows, cols, state);
    }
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

// 按表单修改当前选中车次的非编号字段。
static void tui_edit_train(TuiState *state)
{
    int index = tui_selected_train_index(state);
    Train original;
    Train updated;
    Train *target;
    RailsysError error;
    char prompt[192];
    char input[64];
    int changed = 0;

    if (index < 0) {
        tui_set_message(state, 1, "没有可修改的车次");
        return;
    }
    target = &state->core->trains.data[index];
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
                           input) != 0 ||
            tui_copy_field(updated.current_station,
                           sizeof(updated.current_station), input) != 0) {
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

    if (!changed) {
        tui_set_message(state, 0, "车次内容未变化");
        return;
    }

    if (service_train_update(state->core, updated.id, &updated,
                             &error) != 0) {
        *target = original;
        tui_report_error(state, &error);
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
    RailsysError error;

    if (index < 0) {
        tui_set_message(state, 1, "没有可删除的车次");
        return;
    }
    snprintf(id, sizeof(id), "%s", state->core->trains.data[index].id);
    snprintf(question, sizeof(question), "确认删除车次 %s？[y/N]: ", id);
    if (!tui_confirm(question)) {
        tui_set_message(state, 0, "已取消删除");
        return;
    }
    if (service_train_del(state->core, id, &error) != 0) {
        tui_report_error(state, &error);
        return;
    }
    tui_set_message(state, 0, "已删除车次 %s", id);
}

// 分项设置车次筛选；直接回车留空表示该项不筛选。
static void tui_filter_train(TuiState *state)
{
    char from[32];
    char to[32];
    char id[16];

    if (!tui_read_line("起点筛选（留空跳过）: ",
                       from, (int)sizeof(from)) ||
        !tui_read_line("终点筛选（留空跳过）: ",
                       to, (int)sizeof(to)) ||
        !tui_read_line("ID 筛选（留空跳过）: ",
                       id, (int)sizeof(id))) {
        return;
    }
    (void)tui_copy_field(state->filter_from,
                         sizeof(state->filter_from), from);
    (void)tui_copy_field(state->filter_to,
                         sizeof(state->filter_to), to);
    (void)tui_copy_field(state->filter_id,
                         sizeof(state->filter_id), id);
    state->train_selected = 0;
    state->train_scroll = 0;
    tui_set_message(state, 0, "筛选已更新");
}

// 清除车次筛选条件。
static void tui_clear_filters(TuiState *state)
{
    state->filter_from[0] = '\0';
    state->filter_to[0] = '\0';
    state->filter_id[0] = '\0';
    state->train_selected = 0;
    state->train_scroll = 0;
    tui_set_message(state, 0, "已清除筛选条件");
}

// 分项设置列车页筛选；直接回车留空表示该项不筛选。
static void tui_filter_create(TuiState *state)
{
    char from[32];
    char to[32];
    char id[16];

    if (!tui_read_line("起点筛选（留空跳过）: ",
                       from, (int)sizeof(from)) ||
        !tui_read_line("终点筛选（留空跳过）: ",
                       to, (int)sizeof(to)) ||
        !tui_read_line("ID 筛选（留空跳过）: ",
                       id, (int)sizeof(id))) {
        return;
    }
    (void)tui_copy_field(state->create_filter_from,
                         sizeof(state->create_filter_from), from);
    (void)tui_copy_field(state->create_filter_to,
                         sizeof(state->create_filter_to), to);
    (void)tui_copy_field(state->create_filter_id,
                         sizeof(state->create_filter_id), id);
    state->create_selected = 0;
    state->create_scroll = 0;
    tui_set_message(state, 0, "列车页筛选已更新");
}

// 清除列车页筛选。
static void tui_clear_create_filter(TuiState *state)
{
    state->create_filter_from[0] = '\0';
    state->create_filter_to[0] = '\0';
    state->create_filter_id[0] = '\0';
    state->create_selected = 0;
    state->create_scroll = 0;
    tui_set_message(state, 0, "已清除列车页筛选");
}

// 弹出车厢类型列表，使用上下键选择，成功返回类型指针。
static const CoachType *tui_pick_coach_type(TuiState *state)
{
    const char *items[MAX_COACH_TYPES];
    char text[MAX_COACH_TYPES][64];
    int count = state->core->coach_types.length;
    int i;
    int picked;

    if (count == 0) {
        tui_set_message(state, 1, "暂无车厢类型");
        return nullptr;
    }
    for (i = 0; i < count; ++i) {
        const CoachType *type = &state->core->coach_types.data[i];

        snprintf(text[i], sizeof(text[i]), "%-12s %3d 座",
                 type->name, type->capacity);
        items[i] = text[i];
    }
    picked = tui_pick_index("选择车厢类型", items, count);
    if (picked < 0) {
        return nullptr;
    }
    return &state->core->coach_types.data[picked];
}

// 从当前日期已有车次中选择一个尚未编组的车次。
static const Train *tui_pick_ungrouped_train(TuiState *state)
{
    int matches[MAX_TRAINS];
    const char *items[MAX_TRAINS];
    char text[MAX_TRAINS][96];
    int count = 0;
    int i;
    int picked;

    for (i = 0; i < state->core->trains.length; ++i) {
        const Train *train = &state->core->trains.data[i];

        if (group_find(state->core->groups, state->core->group_count,
                       train->id) == nullptr) {
            matches[count] = i;
            snprintf(text[count], sizeof(text[count]), "%-8s %s -> %s",
                     train->id, train->from, train->to);
            items[count] = text[count];
            ++count;
        }
    }
    if (count == 0) {
        tui_set_message(state, 1, "没有未编组车次，请先创建车次");
        return nullptr;
    }
    picked = tui_pick_index("选择未编组车次", items, count);
    if (picked < 0) {
        return nullptr;
    }
    return &state->core->trains.data[matches[picked]];
}

// 选择编组方式：1 模板编组，0 自定义编组，-1 取消。
static int tui_pick_group_mode(TuiState *state)
{
    const char *items[2] = {"模板编组", "自定义编组"};
    int picked;

    (void)state;
    picked = tui_pick_index("选择编组方式", items, 2);
    if (picked < 0) {
        return -1;
    }
    return picked == 0 ? 1 : 0;
}

// 选择一个模板编组；模板为空时提示并返回 nullptr。
static const FormationTemplate *tui_pick_template(TuiState *state)
{
    const char *items[MAX_FORMATION_TEMPLATES];
    char text[MAX_FORMATION_TEMPLATES][64];
    int count = state->core->formation_templates.length;
    int i;
    int picked;

    if (count == 0) {
        tui_set_message(state, 1, "暂无模板编组，请使用自定义编组");
        return nullptr;
    }
    for (i = 0; i < count; ++i) {
        const FormationTemplate *tmpl =
            &state->core->formation_templates.data[i];

        snprintf(text[i], sizeof(text[i]), "%s", tmpl->name);
        items[i] = text[i];
    }
    picked = tui_pick_index("选择模板编组", items, count);
    if (picked < 0) {
        return nullptr;
    }
    return &state->core->formation_templates.data[picked];
}

// 按模板一次性创建整列编组；失败时回滚已创建车厢。
static int tui_apply_template(TuiState *state, const char *train_id,
                              const FormationTemplate *tmpl,
                              RailsysError *error)
{
    int i;

    for (i = 0; i < tmpl->coach_count; ++i) {
        char coach_id[32];

        group_format_coach_id(i + 1, coach_id, sizeof(coach_id));
        if (i == 0) {
            if (service_group_create(state->core, train_id,
                                     tmpl->type_ids[i], error) != 0) {
                return -1;
            }
        } else if (service_group_add_coach(state->core, train_id,
                                           coach_id, tmpl->type_ids[i],
                                           error) != 0) {
            int j;
            for (j = i; j >= 1; --j) {
                char rollback_id[32];
                group_format_coach_id(j + 1, rollback_id,
                                      sizeof(rollback_id));
                (void)service_group_del_coach(state->core, train_id,
                                              rollback_id, error);
            }
            return -1;
        }
    }
    return 0;
}

// 为未编组车次新建编组，可选择模板或自定义。
static void tui_add_group(TuiState *state)
{
    const Train *train = tui_pick_ungrouped_train(state);
    int mode;
    RailsysError error;

    if (train == nullptr) {
        return;
    }
    mode = tui_pick_group_mode(state);
    if (mode < 0) {
        tui_set_message(state, 0, "已取消新建编组");
        return;
    }
    if (mode == 1) {
        const FormationTemplate *tmpl = tui_pick_template(state);
        if (tmpl == nullptr) {
            return;
        }
        if (tui_apply_template(state, train->id, tmpl, &error) != 0) {
            tui_report_error(state, &error);
            return;
        }
        state->group_selected = state->core->group_count - 1;
        state->group_coach_selected = 0;
        state->seat_selected = 0;
        tui_set_message(state, 0, "已为 %s 应用模板 %s（%d 节）",
                        train->id, tmpl->name, tmpl->coach_count);
        return;
    }
    {
        const CoachType *type = tui_pick_coach_type(state);
        if (type == nullptr) {
            tui_set_message(state, 0, "已取消新建编组");
            return;
        }
        if (service_group_create(state->core, train->id, type->id,
                                 &error) != 0) {
            tui_report_error(state, &error);
            return;
        }
        state->group_selected = state->core->group_count - 1;
        state->group_coach_selected = 0;
        state->seat_selected = 0;
        tui_set_message(state, 0, "已为 %s 新建编组 C1（%s，%d 座）",
                        train->id, type->name, type->capacity);
    }
}

// 向当前选中编组追加一节车厢。
static void tui_add_coach(TuiState *state)
{
    Group *group = tui_selected_group(state);
    char coach_id[16];
    RailsysError error;

    if (group == nullptr) {
        tui_set_message(state, 1, "请先新建或选择编组");
        return;
    }
    group_format_coach_id(group_next_coach_number(group),
                          coach_id, sizeof(coach_id));
    {
        const CoachType *type = tui_pick_coach_type(state);
        if (type == nullptr) {
            tui_set_message(state, 0, "已取消添加车厢");
            return;
        }
        if (service_group_add_coach(state->core, group->train_id,
                                    coach_id, type->id,
                                    &error) != 0) {
            tui_report_error(state, &error);
            return;
        }
        tui_set_message(state, 0, "已为 %s 添加车厢 %s（%s，%d 座）",
                        group->train_id, coach_id, type->name,
                        type->capacity);
    }

    state->group_coach_selected = tui_group_coach_count(group) - 1;
    state->seat_selected = 0;
}

// 修改当前选中车厢的类型。
static void tui_change_coach_type(TuiState *state)
{
    Group *group = tui_selected_group(state);
    Coach *coach = tui_selected_coach(state);
    const CoachType *type;
    RailsysError error;

    if (group == nullptr || coach == nullptr) {
        tui_set_message(state, 1, "请先选择一节车厢");
        return;
    }
    type = tui_pick_coach_type(state);
    if (type == nullptr) {
        tui_set_message(state, 0, "已取消修改车厢类型");
        return;
    }
    if (service_group_update_coach_type(state->core, group->train_id,
                                        coach->id, type->id,
                                        &error) != 0) {
        tui_report_error(state, &error);
        return;
    }
    state->seat_selected = 0;
    state->seat_row_scroll = 0;
    tui_set_message(state, 0, "已将 %s / %s 改为 %s（%d 座）",
                    group->train_id, coach->id, type->name,
                    type->capacity);
}

// 清空当前车厢在当前日期的全部座席占用。
static void tui_clear_coach_seats(TuiState *state)
{
    Group *group = tui_selected_group(state);
    Coach *coach = tui_selected_coach(state);
    char question[128];
    RailsysError error;
    int cleared = 0;

    if (group == nullptr || coach == nullptr) {
        tui_set_message(state, 1, "请先选择一节车厢");
        return;
    }
    snprintf(question, sizeof(question),
             "确认取消 %s / %s 的全部座席？[y/N]: ",
             group->train_id, coach->id);
    if (!tui_confirm(question)) {
        tui_set_message(state, 0, "已取消清空座席");
        return;
    }
    if (service_seat_clear_coach(state->core, group->train_id,
                                 coach->id, &cleared,
                                 &error) != 0) {
        tui_report_error(state, &error);
        return;
    }
    state->seat_selected = 0;
    tui_set_message(state, 0, "已取消 %s / %s 的 %d 个座席",
                    group->train_id, coach->id, cleared);
}

// 删除当前选中的车厢；删掉最后一节时同时删除编组。
static void tui_delete_coach(TuiState *state)
{
    Group *group = tui_selected_group(state);
    char train_id[16];
    char coach_id[16];
    char question[128];
    RailsysError error;

    if (group == nullptr || group->tail == nullptr) {
        tui_set_message(state, 1, "没有可出栈的车厢");
        return;
    }
    snprintf(train_id, sizeof(train_id), "%s", group->train_id);
    snprintf(coach_id, sizeof(coach_id), "%s", group->tail->id);
    snprintf(question, sizeof(question),
             "栈顶车厢为 %s，确认出栈？[y/N]: ", coach_id);
    if (!tui_confirm(question)) {
        tui_set_message(state, 0, "已取消出栈");
        return;
    }
    if (service_group_pop_coach(state->core, train_id, coach_id,
                                sizeof(coach_id), &error) != 0) {
        tui_report_error(state, &error);
        return;
    }
    state->group_coach_selected = 0;
    state->group_coach_scroll = 0;
    state->seat_selected = 0;
    if (state->core->group_count == 0) {
        state->group_selected = 0;
        state->group_scroll = 0;
        tui_set_message(state, 0, "已弹出 %s，编组已清空", train_id);
    } else {
        if (state->group_selected >= state->core->group_count) {
            state->group_selected = state->core->group_count - 1;
        }
        tui_set_message(state, 0, "已弹出 %s 的栈顶车厢 %s",
                        train_id, coach_id);
    }
}

// 分配当前选中的空闲座席并保存状态。
static void tui_allocate_one(TuiState *state)
{
    Group *group = tui_selected_group(state);
    Coach *coach = tui_selected_coach(state);
    RailsysError error;
    char seat_id[8];
    int index = state->seat_selected;

    if (group == nullptr || coach == nullptr) {
        tui_set_message(state, 1, "请先在编组页选择车厢");
        return;
    }
    if (coach->seats.capacity == 0) {
        tui_set_message(state, 1, "餐车不载客，不能分配座席");
        return;
    }
    if (index < 0 || index >= coach->seats.capacity) {
        tui_set_message(state, 1, "没有选中的座席");
        return;
    }
    if (coach->seats.slots[index].used != 0) {
        tui_set_message(state, 1, "座席 %s 已被占用",
                        coach->seats.slots[index].id);
        return;
    }
    snprintf(seat_id, sizeof(seat_id), "%s",
             coach->seats.slots[index].id);
    if (service_seat_alloc_selected(state->core, group->train_id,
                                    coach->id, seat_id,
                                    &error) != 0) {
        tui_report_error(state, &error);
        return;
    }
    tui_set_message(state, 0, "已为 %s / %s 分配选中座席 %s",
                    group->train_id, coach->id, seat_id);
}

// 为当前选中车厢按指定数量连续分配座席并保存状态。
static void tui_allocate_many(TuiState *state)
{
    Group *group = tui_selected_group(state);
    Coach *coach = tui_selected_coach(state);
    char text[32];
    char ids[SEAT_TOTAL][8];
    RailsysError error;
    char *end = nullptr;
    long value;
    int requested;
    int allocated = 0;
    int i;

    if (group == nullptr || coach == nullptr) {
        tui_set_message(state, 1, "请先在编组页选择车厢");
        return;
    }
    if (coach->seats.capacity == 0) {
        tui_set_message(state, 1, "餐车不载客，不能分配座席");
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

    if (service_seat_alloc(state->core, group->train_id, coach->id,
                           requested, ids, SEAT_TOTAL, &allocated,
                           &error) != 0) {
        tui_report_error(state, &error);
        return;
    }
    if (allocated == 0) {
        tui_set_message(state, 1, "该车厢座席已满，没有分配任何座席");
        return;
    }

    for (i = 0; i < coach->seats.capacity; ++i) {
        if (strcmp(coach->seats.slots[i].id, ids[allocated - 1]) == 0) {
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
                        group->train_id, coach->id, allocated,
                        ids[allocated - 1]);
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
    RailsysError error;

    if (group == nullptr || coach == nullptr) {
        tui_set_message(state, 1, "请先在编组页选择车厢");
        return;
    }
    if (coach->seats.capacity == 0) {
        tui_set_message(state, 1, "餐车不载客，没有可释放的座席");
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
    if (service_seat_free(state->core, group->train_id, coach->id,
                          seat_id, &error) != 0) {
        tui_report_error(state, &error);
        return;
    }
    tui_set_message(state, 0, "已释放 %s / %s 的座席 %s",
                    group->train_id, coach->id, seat_id);
}

// 判断当前日期是否允许修改，只读时显示提示。
static int tui_require_edit(TuiState *state)
{
    if (!date_can_edit(state->core->current_date, state->core->today)) {
        tui_set_message(state, 1, "当前日期只读：%s",
                        state->core->current_date);
        return 0;
    }
    return 1;
}

// 切换到指定日期并重新装载该日期的车次和座席。
static void tui_switch_date(TuiState *state, const char *date)
{
    RailsysError error;

    if (!date_can_view(date, state->core->today)) {
        tui_set_message(state, 1, "日期超出可查看范围");
        return;
    }
    if (railsys_state_switch_date(state->core, date, &error) != 0) {
        tui_report_error(state, &error);
        return;
    }
    state->train_selected = 0;
    state->train_scroll = 0;
    state->seat_selected = 0;
    tui_set_message(state, 0, "已切换到日期 %s", date);
}

// 按天数前后移动日期。
static void tui_step_date(TuiState *state, int days)
{
    char date[DATE_TEXT];

    if (date_add_days(state->core->current_date, days, date) != 0) {
        tui_set_message(state, 1, "日期计算失败");
        return;
    }
    tui_switch_date(state, date);
}

// 手动输入日期并切换。
static void tui_prompt_date(TuiState *state)
{
    char input[32];

    if (!tui_read_line("日期 YYYY-MM-DD（留空取消）: ", input,
                       (int)sizeof(input)) ||
        input[0] == '\0') {
        tui_set_message(state, 0, "已取消日期切换");
        return;
    }
    if (!date_is_valid(input)) {
        tui_set_message(state, 1, "日期格式错误，应为 YYYY-MM-DD");
        return;
    }
    tui_switch_date(state, input);
}

// 回到今天。
static void tui_go_today(TuiState *state)
{
    char today[DATE_TEXT];

    if (date_today(today) != 0) {
        tui_set_message(state, 1, "无法获取今天日期");
        return;
    }
    tui_switch_date(state, today);
}

// 打开时间调整：支持 +1h/-30m/+10s，R 读取本机现实时间。
static void tui_prompt_time(TuiState *state)
{
    char input[64];
    char time_text[16];
    const char *p;
    const char *end;
    long delta;

    if (!tui_read_line("时间调整（+1h/-30m/+10s；R=现实时间，留空取消）: ",
                       input, (int)sizeof(input))) {
        return;
    }
    p = input;
    while (*p == ' ' || *p == '\t') {
        ++p;
    }
    if (*p == '\0') {
        tui_set_message(state, 0, "未调整时间");
        return;
    }
    end = p + strlen(p);
    while (end > p &&
           (end[-1] == ' ' || end[-1] == '\t')) {
        --end;
    }
    if (end == p + 1 && tolower((unsigned char)*p) == 'r') {
        tui_clock_reset(state);
        tui_clock_text(state, time_text, sizeof(time_text));
        tui_set_message(state, 0, "已调整至现实时间 %s", time_text);
        return;
    }
    if (tui_parse_time_delta(input, &delta) != 1) {
        tui_set_message(state, 1,
                        "时间格式错误，示例：+1h、-30m、+10s");
        return;
    }
    if (delta == 0) {
        tui_set_message(state, 0, "时间未变化");
        return;
    }
    state->clock_now += delta;
    state->clock_last_real = time(nullptr);
    tui_clock_text(state, time_text, sizeof(time_text));
    tui_set_message(state, 0, "时间调整为 %s", time_text);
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
    case '\r':
    case '\n':
        if (tui_selected_train_index(state) >= 0) {
            state->tab = TAB_ROUTE;
        }
        break;
    case 'd':
    case 'D':
        if (tui_require_edit(state)) {
            tui_delete_train(state);
        }
        break;
    case 'e':
    case 'E':
        if (tui_require_edit(state)) {
            tui_edit_train(state);
        }
        break;
    case 'f':
    case 'F':
        tui_filter_train(state);
        break;
    case 'c':
    case 'C':
        tui_clear_filters(state);
        break;
    default:
        break;
    }
}

// 处理站点页面的键盘操作。
static void tui_handle_station_key(TuiState *state, int key)
{
    int visible[MAX_STATIONS];
    int count = tui_visible_stations(state, visible,
                                     state->station_filter_city,
                                     state->station_filter_station);

    switch (key) {
    case KEY_UP:
        if (state->station_selected > 0) {
            --state->station_selected;
        }
        break;
    case KEY_DOWN:
        if (state->station_selected + 1 < count) {
            ++state->station_selected;
        }
        break;
    case 'f':
    case 'F':
        {
            char city[32];
            char station[32];

            if (!tui_read_line("站点筛选（留空跳过）: ", station,
                               (int)sizeof(station)) ||
                !tui_read_line("城市筛选（留空跳过）: ", city,
                               (int)sizeof(city))) {
                break;
            }
            (void)tui_copy_field(state->station_filter_city,
                                 sizeof(state->station_filter_city),
                                 city);
            (void)tui_copy_field(state->station_filter_station,
                                 sizeof(state->station_filter_station),
                                 station);
            state->station_selected = 0;
            state->station_scroll = 0;
            tui_set_message(state, 0, "站点筛选已更新");
        }
        break;
    case 'c':
    case 'C':
        state->station_filter_city[0] = '\0';
        state->station_filter_station[0] = '\0';
        state->station_selected = 0;
        state->station_scroll = 0;
        tui_set_message(state, 0, "已清除站点筛选");
        break;
    default:
        break;
    }
}

// 处理创建车次页面的键盘操作。
static void tui_handle_create_key(TuiState *state, int key)
{
    int visible[MAX_TRAINS];
    int count = tui_visible_templates(state, visible);

    switch (key) {
    case KEY_UP:
        if (state->create_selected > 0) {
            --state->create_selected;
        }
        break;
    case KEY_DOWN:
        if (state->create_selected + 1 < count) {
            ++state->create_selected;
        }
        break;
    case '\r':
    case '\n':
        tui_create_from_template(state);
        break;
    case 'a':
    case 'A':
        if (tui_confirm("按每日计划路线调度当前站可用列车开行？[y/N]: ")) {
            RailsysError error;
            int created = 0;
            int skipped = 0;
            int missing = 0;

            if (service_create_all_trains(state->core, &created,
                                          &skipped, &missing,
                                          &error) != 0) {
                tui_report_error(state, &error);
            } else {
                state->create_selected = 0;
                state->create_scroll = 0;
                tui_set_message(state,
                                0,
                                "已开行 %d 趟，跳过 %d 条，缺车路线 %d 条",
                                created, skipped, missing);
            }
        }
        break;
    case 'f':
    case 'F':
        tui_filter_create(state);
        break;
    case 'c':
    case 'C':
        tui_clear_create_filter(state);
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
    int visible_groups[MAX_GROUPS];
    int group_total = tui_visible_groups(state, visible_groups);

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
        if (state->group_selected + 1 < group_total) {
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
    case '\r':
    case '\n':
        if (group != nullptr && count > 0) {
            state->seat_selected = 0;
            state->seat_row_scroll = 0;
            state->seat_return_tab = TAB_GROUPS;
            state->tab = TAB_SEATS;
        } else {
            tui_set_message(state, 1, "请先选择一节车厢");
        }
        break;
    case 'a':
    case 'A':
        if (tui_require_edit(state)) {
            tui_add_group(state);
        }
        break;
    case 'c':
    case 'C':
        if (tui_require_edit(state)) {
            tui_add_coach(state);
        }
        break;
    case 'e':
    case 'E':
        if (tui_require_edit(state)) {
            tui_change_coach_type(state);
        }
        break;
    case 'f':
    case 'F':
        {
            char id[16];

            if (tui_read_line("车次筛选（留空清除）: ", id,
                              (int)sizeof(id))) {
                (void)tui_copy_field(state->group_filter_id,
                                     sizeof(state->group_filter_id), id);
                state->group_selected = 0;
                state->group_scroll = 0;
                tui_set_message(state, 0, id[0] != '\0'
                                    ? "编组筛选已更新" : "已清除编组筛选");
            }
        }
        break;
    case 'x':
    case 'X':
        if (tui_require_edit(state)) {
            tui_clear_coach_seats(state);
        }
        break;
    case 'p':
    case 'P':
        if (tui_selected_group(state) != nullptr) {
            state->passenger_selected = 0;
            state->passenger_scroll = 0;
            state->tab = TAB_PASSENGERS;
        } else {
            tui_set_message(state, 1, "请先选择编组");
        }
        break;
    case 'd':
    case 'D':
        if (tui_require_edit(state)) {
            tui_delete_coach(state);
        }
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
    int columns = (coach != nullptr && coach->columns > 0)
                  ? coach->columns : 1;

    switch (key) {
    case '\r':
    case '\n':
        state->passenger_selected = 0;
        state->passenger_scroll = 0;
        state->passenger_return_tab = TAB_SEATS;
        state->tab = TAB_PASSENGERS;
        break;
    case KEY_UP:
        if (state->seat_selected >= columns) {
            state->seat_selected -= columns;
        }
        break;
    case KEY_DOWN:
        if (state->seat_selected + columns < capacity) {
            state->seat_selected += columns;
        }
        break;
    case KEY_LEFT:
        if (state->seat_selected % columns != 0) {
            --state->seat_selected;
        }
        break;
    case KEY_RIGHT:
        if (state->seat_selected % columns != columns - 1 &&
            state->seat_selected + 1 < capacity) {
            ++state->seat_selected;
        }
        break;
    case 'a':
    case 'A':
        if (tui_require_edit(state)) {
            tui_allocate_one(state);
        }
        break;
    case 'm':
    case 'M':
        if (tui_require_edit(state)) {
            tui_allocate_many(state);
        }
        break;
    case 'f':
    case 'F':
        if (tui_require_edit(state)) {
            tui_release_seat(state);
        }
        break;
    default:
        break;
    }
}

// 重新加载状态并重置界面（等同重启 TUI）。
static void tui_restart(TuiState *state)
{
    char date[DATE_TEXT];
    RailsysError error;

    snprintf(date, sizeof(date), "%s", state->core->current_date);
    if (date[0] == '\0') {
        if (date_today(date) != 0) {
            tui_set_message(state, 1, "无法获取今天日期");
            return;
        }
    }
    railsys_state_destroy(state->core);
    railsys_state_init(state->core);
    if (railsys_state_load_date(state->core, date, &error) != 0) {
        tui_report_error(state, &error);
        return;
    }
    state->tab = TAB_TRAINS;
    state->train_selected = 0;
    state->train_scroll = 0;
    state->filter_from[0] = '\0';
    state->filter_to[0] = '\0';
    state->filter_id[0] = '\0';
    state->create_selected = 0;
    state->create_scroll = 0;
    state->create_filter_from[0] = '\0';
    state->create_filter_to[0] = '\0';
    state->create_filter_id[0] = '\0';
    state->station_selected = 0;
    state->station_scroll = 0;
    state->station_filter_city[0] = '\0';
    state->station_filter_station[0] = '\0';
    state->dest_filter_city[0] = '\0';
    state->dest_filter_station[0] = '\0';
    state->group_filter_id[0] = '\0';
    state->group_selected = 0;
    state->group_scroll = 0;
    state->group_coach_selected = 0;
    state->group_coach_scroll = 0;
    state->seat_selected = 0;
    state->seat_row_scroll = 0;
    state->passenger_selected = 0;
    state->passenger_scroll = 0;
    state->seat_return_tab = TAB_GROUPS;
    state->passenger_return_tab = TAB_GROUPS;
    state->clock_now = time(nullptr);
    state->clock_last_real = state->clock_now;
    tui_set_message(state, 0, "TUI 已重启，日期 %s", date);
}

// 完全重启：恢复终端后以相同日期重新执行本程序。
static void tui_full_restart(TuiState *state)
{
    char exe[512];
    char date[DATE_TEXT];
    ssize_t len;

    len = readlink("/proc/self/exe", exe, sizeof(exe) - 1);
    if (len <= 0 || (size_t)len >= sizeof(exe) - 1) {
        tui_restart(state);
        return;
    }
    exe[len] = '\0';
    snprintf(date, sizeof(date), "%s", state->core->current_date);
    if (date[0] == '\0') {
        if (date_today(date) != 0) {
            tui_restart(state);
            return;
        }
    }
    {
        char script[600];
        char *slash = strrchr(exe, '/');

        if (slash != nullptr) {
            *slash = '\0';
            snprintf(script, sizeof(script), "%s/scripts/restart_tui.sh",
                     exe);
            if (access(script, R_OK) == 0) {
                tui_terminal_restore();
                execl("/bin/sh", "sh", script, date,
                      (char *)nullptr);
                *slash = '/';
            } else {
                *slash = '/';
            }
        }
    }
    tui_terminal_restore();
    execl(exe, exe, "tui", "--date", date, (char *)nullptr);
    tui_set_message(state, 1, "重启失败，已回退到软重启");
    (void)tui_terminal_enter();
    tui_restart(state);
}


// 启动入口：全屏选择购票或管理员系统。
static int tui_select_mode(void)
{
    int selected = 0;
    const char *items[2] = {"购票系统", "管理员系统"};
    const char *descs[2] = {
        "查询车次、填写乘客信息并出票",
        "管理车次、编组、座席与乘客"
    };
    int rows;
    int cols;
    int i;

    while (!g_stop) {
        int key;
        int title_row;

        tui_get_size(&rows, &cols);
        fputs("\033[2J\033[H\033[?25l", stdout);
        title_row = rows / 2 - 4;
        if (title_row < 2) {
            title_row = 2;
        }
        tui_move(title_row, (cols - 18) / 2);
        fputs(C_TITLE "railsys 铁路客运系统" C_RESET, stdout);
        tui_move(title_row + 1, (cols - 14) / 2);
        fputs(C_DIM "请选择进入的系统" C_RESET, stdout);
        for (i = 0; i < 2; ++i) {
            int row = title_row + 3 + i * 2;
            int left = (cols - 40) / 2;

            if (left < 2) {
                left = 2;
            }
            tui_move(row, left);
            if (i == selected) {
                fputs(C_ACTIVE, stdout);
            }
            printf("%s %-10s %s", i == selected ? ">" : " ", items[i],
                   descs[i]);
            fputs(C_RESET, stdout);
        }
        tui_move(rows - 1, 2);
        fputs(C_DIM "↑↓选择  Enter确认  1 购票  2 管理员  Esc退出"
              C_RESET, stdout);
        fflush(stdout);

        key = tui_read_key(1000);
        if (key == KEY_ESC || key == 3) {
            return -1;
        }
        if (key == KEY_UP) {
            selected = 0;
        } else if (key == KEY_DOWN) {
            selected = 1;
        } else if (key == '1') {
            return 0;
        } else if (key == '2') {
            return 1;
        } else if (key == '\r' || key == '\n') {
            return selected;
        }
    }
    return -1;
}

// 购票界面：全屏标题、分隔线与底部提示。
static int tui_ticket_begin(int *cols_out, const char *step,
                            const char *heading)
{
    int rows;
    int cols;
    int i;

    tui_get_size(&rows, &cols);
    fputs("\033[2J\033[H\033[?25l", stdout);
    tui_move(1, 2);
    fputs(C_TITLE "railsys 购票系统" C_RESET, stdout);
    tui_move(1, cols > 20 ? cols - 18 : 2);
    fputs(C_DIM, stdout);
    fputs(step, stdout);
    fputs(C_RESET, stdout);
    tui_move(2, 1);
    fputs(C_DIM, stdout);
    for (i = 0; i < cols - 1; ++i) {
        fputc('-', stdout);
    }
    fputs(C_RESET, stdout);
    tui_move(3, 2);
    fputs(C_TITLE, stdout);
    fputs(heading, stdout);
    fputs(C_RESET, stdout);
    *cols_out = cols;
    return rows;
}

// 购票界面底部提示行。
static void tui_ticket_footer(int rows, int cols, const char *hint)
{
    int i;

    tui_move(rows - 1, 1);
    fputs(C_DIM, stdout);
    for (i = 0; i < cols - 1; ++i) {
        fputc('-', stdout);
    }
    fputs(C_RESET, stdout);
    tui_move(rows, 2);
    fputs(C_DIM, stdout);
    fputs(hint, stdout);
    fputs(C_RESET, stdout);
}

// 购票第 1 步：选择出发地或目的地。
static int tui_ticket_pick_station(const StationList *stations,
                                   const char *title, const char *step,
                                   const char *exclude)
{
    int selected = 0;
    int scroll = 0;
    char filter[32];

    filter[0] = '\0';
    while (!g_stop) {
        int rows;
        int cols;
        int count = 0;
        int visible[MAX_STATIONS];
        int capacity;
        int shown;
        int i;
        int line;
        int base;
        int key;

        for (i = 0; i < stations->length; ++i) {
            const Station *station = &stations->data[i];

            if (exclude != nullptr &&
                strcmp(station->station, exclude) == 0) {
                continue;
            }
            if (filter[0] != '\0' &&
                strstr(station->station, filter) == nullptr &&
                strstr(station->city, filter) == nullptr) {
                continue;
            }
            visible[count++] = i;
        }
        rows = tui_ticket_begin(&cols, step, title);
        capacity = rows - 8;
        if (capacity < 1) {
            capacity = 1;
        }
        shown = count < capacity ? count : capacity;
        if (selected >= count) {
            selected = count > 0 ? count - 1 : 0;
        }
        if (selected < scroll) {
            scroll = selected;
        }
        if (selected >= scroll + shown) {
            scroll = selected - shown + 1;
        }

        tui_move(5, 2);
        if (filter[0] != '\0') {
            fputs(C_DIM, stdout);
            printf("查找: %s   共 %d 个车站", filter, count);
            fputs(C_RESET, stdout);
        } else {
            fputs(C_DIM, stdout);
            printf("共 %d 个车站", count);
            fputs(C_RESET, stdout);
        }
        base = 6;
        for (line = 0; line < shown && scroll + line < count; ++line) {
            int index = scroll + line;
            const Station *station = &stations->data[visible[index]];

            tui_move(base + line, 2);
            if (index == selected) {
                fputs(C_ACTIVE, stdout);
                printf("> ");
            } else {
                printf("  ");
            }
            printf("%-16s", station->station);
            fputs(C_DIM, stdout);
            fputs(station->city, stdout);
            fputs(C_RESET, stdout);
        }
        if (count == 0) {
            tui_move(base, 4);
            fputs("没有匹配的车站", stdout);
        }
        tui_ticket_footer(rows, cols,
                          "↑↓ 选择   Enter 确认   F 查找   C 清除   q 返回");
        fflush(stdout);

        key = tui_read_key(1000);
        if (key == KEY_ESC || key == 3) {
            g_stop = 1;
            return -1;
        }
        if (key == 'q' || key == 'Q') {
            return -1;
        }
        if (key == 'f' || key == 'F') {
            char text[32];

            if (tui_read_line("查找车站或城市（留空清除）: ", text,
                              (int)sizeof(text))) {
                (void)tui_copy_field(filter, sizeof(filter), text);
                selected = 0;
                scroll = 0;
            }
        } else if (key == 'c' || key == 'C') {
            filter[0] = '\0';
            selected = 0;
            scroll = 0;
        } else if (key == KEY_UP && selected > 0) {
            --selected;
        } else if (key == KEY_DOWN && selected + 1 < count) {
            ++selected;
        } else if ((key == '\r' || key == '\n') && count > 0) {
            return visible[selected];
        }
    }
    return -1;
}

// 车次经停站下标，找不到返回 -1。
static int tui_route_index(const Train *train, const char *station)
{
    int i;

    for (i = 0; i < train->stop_count; ++i) {
        if (strcmp(train->stop_station[i], station) == 0) {
            return i;
        }
    }
    return -1;
}

// 统计某区间的空余座席数。
static int tui_segment_free_seats(const RailsysState *core,
                                  const Train *train,
                                  const Coach *coach, int from_idx,
                                  int to_idx)
{
    int free_seats = 0;
    int slot;
    int b;

    for (slot = 0; slot < coach->seats.capacity; ++slot) {
        const char *seat_id = coach->seats.slots[slot].id;
        int available;

        if (coach->seats.slots[slot].used == 0) {
            ++free_seats;
            continue;
        }
        available = 0;
        for (b = 0; b < core->bookings.length; ++b) {
            const SeatBooking *bk = &core->bookings.data[b];
            int b_idx;
            int a_idx;

            if (strcmp(bk->train_id, train->id) != 0 ||
                strcmp(bk->coach_id, coach->id) != 0 ||
                strcmp(bk->seat_id, seat_id) != 0) {
                continue;
            }
            if (train->stop_count == 0) {
                available = 0;
                break;
            }
            b_idx = tui_route_index(train, bk->board);
            a_idx = tui_route_index(train, bk->alight);
            if (b_idx < 0 || a_idx < 0 ||
                (b_idx < to_idx && from_idx < a_idx)) {
                available = 0;
                break;
            }
            available = 1;
        }
        if (available != 0) {
            ++free_seats;
        }
    }
    return free_seats;
}

// 购票第 2 步：选择车次，成功返回 0。
static int tui_ticket_pick_train(RailsysState *core, const char *from,
                                 const char *to, char *out_id,
                                 size_t out_size)
{
    int visible[MAX_TRAINS];
    int count;
    int selected = 0;
    int scroll = 0;
    int i;
    char filter[16];

    filter[0] = '\0';
    while (!g_stop) {
        int rows;
        int cols;
        int capacity;
        int shown;
        int base;
        int line;
        int key;
        char heading[160];

        count = 0;
        for (i = 0; i < core->trains.length; ++i) {
            const Train *candidate = &core->trains.data[i];

            if (candidate->stop_count > 0) {
                int fi = tui_route_index(candidate, from);
                int ti = tui_route_index(candidate, to);

                if (fi < 0 || ti < 0 || fi >= ti) {
                    continue;
                }
            } else if (strcmp(candidate->from, from) != 0 ||
                       strcmp(candidate->to, to) != 0) {
                continue;
            }
            if (filter[0] != '\0' &&
                strstr(core->trains.data[i].id, filter) == nullptr) {
                continue;
            }
            visible[count++] = i;
        }
        for (i = 1; i < count; ++i) {
            int index = visible[i];
            const char *depart = core->trains.data[index].depart;
            int j = i - 1;

            while (j >= 0 &&
                   strcmp(core->trains.data[visible[j]].depart,
                          depart) > 0) {
                visible[j + 1] = visible[j];
                --j;
            }
            visible[j + 1] = index;
        }
        snprintf(heading, sizeof(heading), "%s  →  %s", from, to);
        rows = tui_ticket_begin(&cols, "第 2 步 / 共 5 步",
                                "选择车次");
        tui_move(4, 2);
        fputs(C_DIM, stdout);
        fputs(heading, stdout);
        if (filter[0] != '\0') {
            printf("   查找: %s", filter);
        }
        fputs(C_RESET, stdout);
        capacity = rows - 9;
        if (capacity < 1) {
            capacity = 1;
        }
        shown = count < capacity ? count : capacity;
        if (selected >= count) {
            selected = count > 0 ? count - 1 : 0;
        }
        if (selected < scroll) {
            scroll = selected;
        }
        if (selected >= scroll + shown) {
            scroll = selected - shown + 1;
        }

        tui_move(5, 2);
        fputs(C_DIM, stdout);
        printf("共 %d 趟列车", count);
        fputs(C_RESET, stdout);
        tui_move(6, 4);
        fputs(C_DIM, stdout);
        printf("%-10s %-10s %-14s %s", "车次", "上车站发车",
               "下车站预计到达", "区间历时");
        fputs(C_RESET, stdout);
        base = 7;
        for (line = 0; line < shown && scroll + line < count; ++line) {
            int index = scroll + line;
            const Train *train = &core->trains.data[visible[index]];
            const char *dep_text = train->depart;
            const char *arr_text = train->arrive;
            char arr_buf[24];
            int dep;
            int arr;
            int fi = -1;
            int ti = -1;

            if (train->stop_count > 0) {
                fi = tui_route_index(train, from);
                ti = tui_route_index(train, to);
                if (fi >= 0 && ti >= 0 && fi < ti) {
                    dep_text = train->stop_depart[fi];
                    arr_text = train->stop_arrive[ti];
                }
            }
            dep = tui_parse_hhmm(dep_text);
            arr = tui_parse_hhmm(arr_text);
            if (dep < 0) {
                dep = 0;
            }
            if (arr < 0) {
                arr = dep;
            }
            if (arr < dep) {
                arr += 24 * 60;
            }
            if (arr >= 24 * 60) {
                snprintf(arr_buf, sizeof(arr_buf), "次日%02d:%02d",
                         (arr % (24 * 60)) / 60, arr % 60);
                arr_text = arr_buf;
            }
            tui_move(base + line, 2);
            if (index == selected) {
                fputs(C_ACTIVE, stdout);
                printf("> ");
            } else {
                printf("  ");
            }
            printf("%-10s %-10s %-14s %d 分钟", train->id, dep_text,
                   arr_text, arr - dep);
            fputs(C_RESET, stdout);
        }
        if (count == 0) {
            tui_move(base, 4);
            fputs("暂无符合该区间的列车", stdout);
        }
        tui_ticket_footer(rows, cols,
                          "↑↓ 选择   Enter 确认   F 查找   C 清除   q 返回");
        fflush(stdout);

        key = tui_read_key(1000);
        if (key == KEY_ESC || key == 3) {
            g_stop = 1;
            return -1;
        }
        if (key == 'q' || key == 'Q') {
            return -1;
        }
        if (key == 'f' || key == 'F') {
            char text[16];

            if (tui_read_line("查找车次编号（留空清除）: ", text,
                              (int)sizeof(text))) {
                (void)tui_copy_field(filter, sizeof(filter), text);
                selected = 0;
                scroll = 0;
            }
        } else if (key == 'c' || key == 'C') {
            filter[0] = '\0';
            selected = 0;
            scroll = 0;
        } else if (key == KEY_UP && selected > 0) {
            --selected;
        } else if (key == KEY_DOWN && selected + 1 < count) {
            ++selected;
        } else if ((key == '\r' || key == '\n') && count > 0) {
            snprintf(out_id, out_size, "%s",
                     core->trains.data[visible[selected]].id);
            return 0;
        }
    }
    return -1;
}

// 按车次首字母给出可售席别，返回数量。
static int tui_ticket_types_for(const char *train_id,
                                const char *types[8])
{
    static const char *const g_types[3] = {"business", "first_seat",
                                           "second_seat"};
    static const char *const d_types[4] = {"second_seat", "first_sleeper",
                                           "second_sleeper", "business"};
    static const char *const c_types[2] = {"first_seat", "second_seat"};
    static const char *const k_types[3] = {"soft_sleeper", "hard_sleeper",
                                           "second_seat"};
    int i;

    if (train_id[0] == 'G') {
        for (i = 0; i < 3; ++i) {
            types[i] = g_types[i];
        }
        return 3;
    }
    if (train_id[0] == 'D') {
        for (i = 0; i < 4; ++i) {
            types[i] = d_types[i];
        }
        return 4;
    }
    if (train_id[0] == 'C') {
        for (i = 0; i < 2; ++i) {
            types[i] = c_types[i];
        }
        return 2;
    }
    if (train_id[0] == 'K') {
        for (i = 0; i < 3; ++i) {
            types[i] = k_types[i];
        }
        return 3;
    }
    return 0;
}

// 购票第 3 步：选择座位类型，成功返回 0。
static int tui_ticket_pick_type(RailsysState *core, const char *train_id,
                                const char *from, const char *to,
                                char *out_type, size_t out_size)
{
    const Train *train =
        seqlist_find_by_id((SeqList *)&core->trains, train_id);
    int from_idx = 0;
    int to_idx = 0;
    const char *allowed[8];
    int allowed_count = tui_ticket_types_for(train_id, allowed);
    char type_ids[8][24];
    int free_counts[8];
    int type_count = 0;
    int selected = 0;
    Group *group = group_find(core->groups, core->group_count, train_id);
    int i;

    if (group == nullptr || group->head == nullptr || train == nullptr) {
        return -1;
    }
    if (train->stop_count > 0) {
        from_idx = tui_route_index(train, from);
        to_idx = tui_route_index(train, to);
        if (from_idx < 0 || to_idx < 0 || from_idx >= to_idx) {
            return -1;
        }
    }
    for (i = 0; i < allowed_count; ++i) {
        Coach *coach;
        int free_seats = 0;

        for (coach = group->head; coach != nullptr; coach = coach->next) {
            if (strcmp(coach->type_id, allowed[i]) != 0) {
                continue;
            }
            free_seats += tui_segment_free_seats(core, train, coach,
                                                 from_idx, to_idx);
        }
        if (free_seats <= 0) {
            continue;
        }
        snprintf(type_ids[type_count], sizeof(type_ids[type_count]),
                 "%s", allowed[i]);
        free_counts[type_count] = free_seats;
        ++type_count;
    }
    if (type_count == 0) {
        return -1;
    }

    while (!g_stop) {
        int rows;
        int cols;
        int base = 6;
        int key;

        rows = tui_ticket_begin(&cols, "第 3 步 / 共 5 步",
                                "选择座位类型");
        tui_move(4, 2);
        fputs(C_DIM, stdout);
        printf("车次 %s   共 %d 种席别可选", train_id, type_count);
        fputs(C_RESET, stdout);
        for (i = 0; i < type_count && base + i < rows - 3; ++i) {
            const CoachType *type =
                coach_type_find(&core->coach_types, type_ids[i]);

            tui_move(base + i, 2);
            if (i == selected) {
                fputs(C_ACTIVE, stdout);
                printf("> ");
            } else {
                printf("  ");
            }
            printf("%-12s 空余 %d 座",
                   type != nullptr ? type->name : type_ids[i],
                   free_counts[i]);
            fputs(C_RESET, stdout);
        }
        tui_ticket_footer(rows, cols,
                          "↑↓ 选择   Enter 确认   q 返回");
        fflush(stdout);

        key = tui_read_key(1000);
        if (key == KEY_ESC || key == 3) {
            g_stop = 1;
            return -1;
        }
        if (key == 'q' || key == 'Q') {
            return -1;
        }
        if (key == KEY_UP && selected > 0) {
            --selected;
        } else if (key == KEY_DOWN && selected + 1 < type_count) {
            ++selected;
        } else if (key == '\r' || key == '\n') {
            snprintf(out_type, out_size, "%s", type_ids[selected]);
            return 0;
        }
    }
    return -1;
}

// 购票第 4 步：填写并校验收票人信息，成功返回 0。
static int tui_ticket_fill_form(const char *from, const char *to,
                                const char *train_id, char *name,
                                int name_size, char *id_number,
                                int id_size, char *phone, int phone_size,
                                char *email, int email_size)
{
    char error_text[128];

    error_text[0] = '\0';
    for (;;) {
        int rows;
        int cols;

        rows = tui_ticket_begin(&cols, "第 5 步 / 共 5 步",
                                "填写乘客信息");
        tui_move(5, 2);
        fputs(C_DIM, stdout);
        printf("%s  →  %s   车次 %s", from, to, train_id);
        fputs(C_RESET, stdout);

        tui_move(7, 2);
        fputs("姓名", stdout);
        tui_move(7, 16);
        fputs(name[0] != '\0' ? name : "____________", stdout);
        tui_move(8, 2);
        fputs("身份证号码", stdout);
        tui_move(8, 16);
        fputs(id_number[0] != '\0' ? id_number : "__________________",
              stdout);
        tui_move(9, 2);
        fputs("手机号码", stdout);
        tui_move(9, 16);
        fputs(phone[0] != '\0' ? phone : "(选填)", stdout);
        tui_move(10, 2);
        fputs("电子邮箱", stdout);
        tui_move(10, 16);
        fputs(email[0] != '\0' ? email : "(选填)", stdout);

        tui_move(12, 2);
        fputs(C_DIM "身份证 18 位；手机 11 位；手机与邮箱至少填一项"
              C_RESET, stdout);
        if (error_text[0] != '\0') {
            tui_move(14, 2);
            fputs(C_ERROR, stdout);
            fputs(error_text, stdout);
            fputs(C_RESET, stdout);
        }
        tui_ticket_footer(rows, cols,
                          "逐项填写，回车确认；Esc 退出");
        fflush(stdout);

        if (!tui_read_line("姓名: ", name, name_size) ||
            !tui_read_line("身份证号码: ", id_number, id_size) ||
            !tui_read_line("手机号码（选填）: ", phone, phone_size) ||
            !tui_read_line("电子邮箱（选填）: ", email, email_size)) {
            return -1;
        }

        error_text[0] = '\0';
        if (name[0] == '\0') {
            snprintf(error_text, sizeof(error_text), "姓名不能为空");
        } else if (passenger_validate_id(id_number, NULL) != 0) {
            snprintf(error_text, sizeof(error_text),
                     "身份证号码格式错误：应为 18 位，前 17 位数字，末位数字或 X");
        } else if (phone[0] == '\0' && email[0] == '\0') {
            snprintf(error_text, sizeof(error_text),
                     "请至少填写手机号码或电子邮箱");
        } else if (phone[0] != '\0' &&
                   passenger_validate_phone(phone, NULL) != 0) {
            snprintf(error_text, sizeof(error_text),
                     "手机号码格式错误：应为 11 位数字且号段有效");
        } else if (email[0] != '\0' &&
                   passenger_validate_email(email, NULL) != 0) {
            snprintf(error_text, sizeof(error_text),
                     "电子邮箱格式错误：应为 name@example.com 形式");
        }
        if (error_text[0] == '\0') {
            return 0;
        }
    }
}

// 出票前确认信息，返回 1 确认、0 取消、-1 退出。
// 购票第 4 步：选择车厢与座位，成功返回 0。
static int tui_ticket_pick_seat(RailsysState *core, const char *train_id,
                                const char *type_id, const char *from,
                                const char *to, char *out_coach,
                                size_t coach_size, char *out_seat,
                                size_t seat_size)
{
    const Train *train =
        seqlist_find_by_id((SeqList *)&core->trains, train_id);
    Group *group = group_find(core->groups, core->group_count, train_id);
    char coach_ids[32][16];
    int coach_count = 0;
    int selected_coach = 0;
    Coach *coach;
    Coach *picked;
    const CoachType *type;
    int columns;
    int total_rows;
    int total_slots;
    int selected_slot = 0;
    int i;

    if (train == nullptr || group == nullptr) {
        return -1;
    }
    for (coach = group->head; coach != nullptr; coach = coach->next) {
        int available = 0;

        if (strcmp(coach->type_id, type_id) != 0) {
            continue;
        }
        for (i = 0; i < coach->seats.capacity; ++i) {
            if (service_seat_available_for_segment(
                    core, train, coach, coach->seats.slots[i].id, from,
                    to) != 0) {
                ++available;
            }
        }
        if (available > 0 && coach_count < 32) {
            snprintf(coach_ids[coach_count], sizeof(coach_ids[0]), "%s",
                     coach->id);
            ++coach_count;
        }
    }
    if (coach_count == 0) {
        return -1;
    }
    for (;;) {
        int rows;
        int cols;
        int base;
        int key;

        rows = tui_ticket_begin(&cols, "第 4 步 / 共 5 步",
                                "选择车厢");
        tui_move(4, 2);
        fputs(C_DIM, stdout);
        printf("%s  →  %s   车次 %s", from, to, train_id);
        fputs(C_RESET, stdout);
        base = 6;
        for (i = 0; i < coach_count; ++i) {
            coach = group_find_coach(group, coach_ids[i]);
            tui_move(base + i, 2);
            if (i == selected_coach) {
                fputs(C_ACTIVE, stdout);
                printf("> ");
            } else {
                printf("  ");
            }
            printf("%-8s  %s", coach_ids[i],
                   coach != nullptr ? coach->type_id : "");
            fputs(C_RESET, stdout);
        }
        tui_ticket_footer(rows, cols,
                          "↑↓ 选择   Enter 确认   q 返回");
        fflush(stdout);
        key = tui_read_key(0);
        if (key == KEY_ESC || key == 3) {
            g_stop = 1;
            return -1;
        }
        if (key == 'q' || key == 'Q') {
            return -1;
        }
        if (key == KEY_UP && selected_coach > 0) {
            --selected_coach;
        } else if (key == KEY_DOWN && selected_coach + 1 < coach_count) {
            ++selected_coach;
        } else if (key == '\r' || key == '\n') {
            break;
        }
    }
    picked = group_find_coach(group, coach_ids[selected_coach]);
    if (picked == nullptr) {
        return -1;
    }
    type = coach_type_find(&core->coach_types, picked->type_id);
    columns = picked->seats.columns > 0 ? picked->seats.columns : 5;
    total_slots = picked->seats.capacity;
    total_rows = picked->seats.rows > 0
                     ? picked->seats.rows
                     : (total_slots + columns - 1) / columns;
    for (i = 0; i < total_slots; ++i) {
        if (service_seat_available_for_segment(
                core, train, picked, picked->seats.slots[i].id, from,
                to) != 0) {
            selected_slot = i;
            break;
        }
    }
    for (;;) {
        int rows;
        int cols;
        int capacity;
        int start_row;
        int end_row;
        int r;
        int c;
        int key;
        int aisle = type != nullptr && type->aisle_after > 0
                        ? type->aisle_after
                        : columns;

        rows = tui_ticket_begin(&cols, "第 4 步 / 共 5 步",
                                "选择座位");
        tui_move(4, 2);
        fputs(C_DIM, stdout);
        printf("%s  %s → %s   %s   %s", train_id, from, to,
               type != nullptr ? type->name : picked->type_id,
               picked->id);
        fputs(C_RESET, stdout);
        capacity = rows - 8;
        if (capacity < 1) {
            capacity = 1;
        }
        start_row = selected_slot / columns;
        if (start_row >= capacity) {
            start_row = start_row - capacity + 1;
        }
        if (start_row > total_rows - capacity) {
            start_row = total_rows - capacity;
        }
        if (start_row < 0) {
            start_row = 0;
        }
        end_row = start_row + capacity;
        if (end_row > total_rows) {
            end_row = total_rows;
        }
        for (r = start_row; r < end_row; ++r) {
            tui_move(6 + (r - start_row), 2);
            printf("%2d排 ", r + 1);
            for (c = 0; c < columns; ++c) {
                int slot = r * columns + c;
                int col = 4 + (c + (c >= aisle ? 1 : 0)) * 5;

                if (slot >= total_slots) {
                    continue;
                }
                tui_move(6 + (r - start_row), col);
                if (slot == selected_slot) {
                    fputs(C_ACTIVE, stdout);
                } else if (service_seat_available_for_segment(
                               core, train, picked,
                               picked->seats.slots[slot].id, from,
                               to) != 0) {
                    fputs(C_OK, stdout);
                } else {
                    fputs(C_DIM, stdout);
                }
                printf("%-4s", picked->seats.slots[slot].id);
                fputs(C_RESET, stdout);
            }
        }
        tui_ticket_footer(rows, cols,
                          "↑↓←→ 选座   Enter 确认   q 返回车厢");
        fflush(stdout);
        key = tui_read_key(0);
        if (key == KEY_ESC || key == 3) {
            g_stop = 1;
            return -1;
        }
        if (key == 'q' || key == 'Q') {
            return tui_ticket_pick_seat(core, train_id, type_id, from,
                                        to, out_coach, coach_size,
                                        out_seat, seat_size);
        }
        if (key == KEY_LEFT && selected_slot % columns > 0) {
            --selected_slot;
        } else if (key == KEY_RIGHT &&
                   selected_slot % columns + 1 < columns &&
                   selected_slot + 1 < total_slots) {
            ++selected_slot;
        } else if (key == KEY_UP && selected_slot >= columns) {
            selected_slot -= columns;
        } else if (key == KEY_DOWN &&
                   selected_slot + columns < total_slots) {
            selected_slot += columns;
        } else if (key == '\r' || key == '\n') {
            if (service_seat_available_for_segment(
                    core, train, picked,
                    picked->seats.slots[selected_slot].id, from,
                    to) == 0) {
                continue;
            }
            snprintf(out_coach, coach_size, "%s", picked->id);
            snprintf(out_seat, seat_size, "%s",
                     picked->seats.slots[selected_slot].id);
            return 0;
        }
    }
}

static int tui_ticket_confirm(const char *from, const char *to,
                              const char *train_id, const char *type_name,
                              const char *coach, const char *seat,
                              const char *arrive_text, const char *name,
                              const char *id_number, const char *phone,
                              const char *email)
{
    int rows;
    int cols;
    int key;

    rows = tui_ticket_begin(&cols, "确认信息", "确认购票信息");
    tui_move(5, 2);
    fputs(C_OK, stdout);
    printf("%s   %s → %s", train_id, from, to);
    fputs(C_RESET, stdout);
    tui_move(7, 2);
    printf("座位类型   %s    车厢 %s    座位 %s", type_name, coach,
           seat);
    tui_move(8, 2);
    printf("预计到达   %s", arrive_text);
    tui_move(9, 2);
    printf("姓名       %s", name);
    tui_move(10, 2);
    printf("身份证号码 %s", id_number);
    tui_move(11, 2);
    printf("手机号码   %s", phone[0] != '\0' ? phone : "(未填写)");
    tui_move(12, 2);
    printf("电子邮箱   %s", email[0] != '\0' ? email : "(未填写)");
    tui_move(14, 2);
    fputs("确认无误后按 Enter 出票", stdout);
    tui_ticket_footer(rows, cols,
                      "Enter 确认购票   q 返回修改   Esc 退出");
    fflush(stdout);

    for (;;) {
        key = tui_read_key(0);
        if (key == KEY_ESC || key == 3) {
            g_stop = 1;
            return -1;
        }
        if (key == 'q' || key == 'Q') {
            return 0;
        }
        if (key == '\r' || key == '\n') {
            return 1;
        }
    }
}

// 购票成功页。
static void tui_ticket_success(const char *from, const char *to,
                               const char *train_id, const char *type_name,
                               const char *coach, const char *seat,
                               const char *arrive_text, const char *name,
                               const char *id_number, const char *phone,
                               const char *email)
{
    int rows;
    int cols;

    rows = tui_ticket_begin(&cols, "购票完成", "购票成功");
    tui_move(5, 2);
    fputs(C_OK, stdout);
    printf("%s   %s → %s", train_id, from, to);
    fputs(C_RESET, stdout);
    tui_move(7, 2);
    printf("座位类型   %s    车厢 %s    座位 %s", type_name, coach,
           seat);
    tui_move(8, 2);
    printf("预计到达   %s", arrive_text);
    tui_move(10, 2);
    printf("姓名       %s", name);
    tui_move(11, 2);
    printf("身份证号码 %s", id_number);
    tui_move(12, 2);
    printf("手机号码   %s", phone[0] != '\0' ? phone : "(未填写)");
    tui_move(13, 2);
    printf("电子邮箱   %s", email[0] != '\0' ? email : "(未填写)");
    tui_ticket_footer(rows, cols, "按 Enter 返回首页");
    fflush(stdout);
}

// 购票流程：选起终点、选车次与席别、填信息并出票。
static void tui_ticket_flow(TuiState *state)
{
    RailsysState *core = state->core;
    char from[32];
    char to[32];
    char train_id[16];
    char name[32];
    char id_number[24];
    char phone[16];
    char email[64];
    char coach[16];
    char seat[8];
    char type_id[24];
    char type_name[32];
    char arrive_text[32];
    RailsysError error;
    int index;

    for (;;) {
        index = tui_ticket_pick_station(&core->stations,
                                        "选择出发地",
                                        "第 1 步 / 共 5 步", nullptr);
        if (index < 0) {
            return;
        }
        snprintf(from, sizeof(from), "%s",
                 core->stations.data[index].station);
        index = tui_ticket_pick_station(&core->stations,
                                        "选择目的地",
                                        "第 1 步 / 共 5 步", from);
        if (index < 0) {
            return;
        }
        snprintf(to, sizeof(to), "%s", core->stations.data[index].station);
        if (tui_ticket_pick_train(core, from, to, train_id,
                                  sizeof(train_id)) != 0) {
            continue;
        }
        if (tui_ticket_pick_type(core, train_id, from, to, type_id,
                                 sizeof(type_id)) != 0) {
            continue;
        }
        {
            const CoachType *type =
                coach_type_find(&core->coach_types, type_id);

            snprintf(type_name, sizeof(type_name), "%s",
                     type != nullptr ? type->name : type_id);
        }
        if (tui_ticket_pick_seat(core, train_id, type_id, from, to,
                                 coach, sizeof(coach), seat,
                                 sizeof(seat)) != 0) {
            continue;
        }
        {
            const Train *train =
                seqlist_find_by_id((SeqList *)&core->trains, train_id);
            int dep = 0;
            int arr = 0;

            arrive_text[0] = '\0';
            if (train != nullptr) {
                const char *dep_text = train->depart;
                const char *arr_text = train->arrive;

                if (train->stop_count > 0) {
                    int fi = tui_route_index(train, from);
                    int ti = tui_route_index(train, to);

                    if (fi >= 0 && ti >= 0 && fi < ti) {
                        dep_text = train->stop_depart[fi];
                        arr_text = train->stop_arrive[ti];
                    }
                }
                dep = tui_parse_hhmm(dep_text);
                arr = tui_parse_hhmm(arr_text);
                if (dep < 0) {
                    dep = 0;
                }
                if (arr < 0) {
                    arr = dep;
                }
                if (arr < dep) {
                    arr += 24 * 60;
                }
                snprintf(arrive_text, sizeof(arrive_text), "%s%02d:%02d",
                         arr >= 24 * 60 ? "次日" : "",
                         (arr % (24 * 60)) / 60, arr % 60);
            }
        }
        name[0] = '\0';
        id_number[0] = '\0';
        phone[0] = '\0';
        email[0] = '\0';
        if (tui_ticket_fill_form(from, to, train_id, name,
                                 (int)sizeof(name), id_number,
                                 (int)sizeof(id_number), phone,
                                 (int)sizeof(phone), email,
                                 (int)sizeof(email)) != 0) {
            return;
        }
        {
            int ok = tui_ticket_confirm(from, to, train_id, type_name,
                                        coach, seat, arrive_text, name,
                                        id_number, phone, email);

            if (ok < 0) {
                return;
            }
            if (ok == 0) {
                continue;
            }
        }
        if (service_passenger_purchase_seat(
                core, train_id, type_id, from, to, name, id_number,
                phone, email, coach, seat, coach, sizeof(coach), seat,
                sizeof(seat), &error) != 0) {
            int rows2;
            int cols2;

            rows2 = tui_ticket_begin(&cols2, "购票失败", "购票失败");
            tui_move(5, 2);
            fputs(C_ERROR, stdout);
            fputs(error.message, stdout);
            fputs(C_RESET, stdout);
            tui_ticket_footer(rows2, cols2, "按任意键返回首页");
            fflush(stdout);
            tui_read_key(0);
            return;
        }
        tui_ticket_success(from, to, train_id, type_name, coach, seat,
                           arrive_text, name, id_number, phone, email);
        tui_read_key(0);
        return;
    }
}

// 运行交互式终端界面，正常退出返回 0。
int run_tui(RailsysState *core)
{
    TuiState state;
    int key;

    memset(&state, 0, sizeof(state));
    state.core = core;
    state.tab = TAB_TRAINS;
    state.seat_return_tab = TAB_GROUPS;
    state.passenger_return_tab = TAB_GROUPS;
    state.clock_now = time(nullptr);
    state.clock_last_real = state.clock_now;
    tui_set_message(&state, 0, "就绪：Tab/q 切换页面，T 调时，Esc 退出");

    if (tui_terminal_enter() != 0) {
        return 1;
    }

    {
        int back_to_menu = 1;

        while (!g_stop && back_to_menu) {
            int mode = tui_select_mode();

            if (mode < 0) {
                break;
            }
            if (mode == 0) {
                tui_ticket_flow(&state);
                continue;
            }
            back_to_menu = 0;
            tui_draw(&state);
            while (!g_stop) {
        key = tui_read_key(1000);
        tui_clock_tick(&state);
        if (g_stop) {
            break;
        }
        if (key == KEY_NONE) {
            if (g_resize) {
                g_resize = 0;
            }
            tui_draw(&state);
            continue;
        }
        if (key == KEY_ESC || key == 3) {
            break;
        }
        if (key == 'q' || key == 'Q') {
            if (state.tab == TAB_SEATS) {
                state.tab = state.seat_return_tab;
            } else if (state.tab == TAB_ROUTE) {
                state.tab = TAB_TRAINS;
            } else if (state.tab == TAB_PASSENGERS) {
                state.tab = state.passenger_return_tab;
            } else if (state.tab == TAB_STATIONS) {
                state.tab = state.station_return_tab;
            } else if (state.tab == TAB_TRAINS) {
                back_to_menu = 1;
                break;
            } else {
                state.tab = (state.tab + TAB_COUNT - 1) % TAB_COUNT;
            }
            tui_draw(&state);
            continue;
        }
        if (key == 'r' || key == 'R') {
            tui_full_restart(&state);
            tui_draw(&state);
            continue;
        }
        if (key == '?') {
            int rows_now;
            int cols_now;

            tui_get_size(&rows_now, &cols_now);
            tui_set_message(&state, 0, "窗口 %d 行 x %d 列；注释栏需 >=90 列",
                            rows_now, cols_now);
            tui_draw(&state);
            continue;
        }
        if (key == 'p' || key == 'P') {
            if (state.tab == TAB_STATIONS) {
                state.tab = state.station_return_tab;
            } else {
                state.station_return_tab = state.tab;
                state.station_selected = 0;
                state.station_scroll = 0;
                state.tab = TAB_STATIONS;
            }
            tui_draw(&state);
            continue;
        }
        if (key == 't' || key == 'T') {
            tui_prompt_time(&state);
            tui_draw(&state);
            continue;
        }
        if (key == '[') {
            tui_step_date(&state, -1);
        } else if (key == ']') {
            tui_step_date(&state, 1);
        } else if (key == 'y' || key == 'Y') {
            tui_prompt_date(&state);
        } else if (key == 'h' || key == 'H') {
            tui_go_today(&state);
        } else if (key == '\t') {
            if (state.tab == TAB_SEATS) {
                state.tab = state.seat_return_tab;
            } else if (state.tab == TAB_ROUTE) {
                state.tab = TAB_TRAINS;
            } else if (state.tab == TAB_PASSENGERS) {
                state.tab = state.passenger_return_tab;
            } else if (state.tab == TAB_STATIONS) {
                state.tab = state.station_return_tab;
            } else {
                state.tab = (state.tab + 1) % TAB_COUNT;
            }
        } else if (state.tab == TAB_PASSENGERS) {
            if (key == 'p' || key == 'P' || key == 'q' || key == 'Q') {
                state.tab = TAB_GROUPS;
            } else if (key == KEY_UP && state.passenger_selected > 0) {
                --state.passenger_selected;
            } else if (key == KEY_DOWN) {
                ++state.passenger_selected;
            } else if (key == 'a' || key == 'A') {
                Group *group = tui_selected_group(&state);
                Coach *coach = tui_selected_coach(&state);
                RailsysError error;

                if (!tui_require_edit(&state)) {
                    ;
                } else if (group == nullptr) {
                    tui_set_message(&state, 1, "请先选择编组");
                } else if (service_passenger_add_test(
                               state.core, group->train_id,
                               coach != nullptr ? coach->id : nullptr,
                               &error) != 0) {
                    tui_report_error(&state, &error);
                } else {
                    int total = 0;
                    int i;
                    for (i = 0; i < state.core->passengers.length; ++i) {
                        if (strcmp(state.core->passengers.data[i]
                                       .train_id,
                                   group->train_id) == 0) {
                            ++total;
                        }
                    }
                    state.passenger_selected = total > 0 ? total - 1 : 0;
                    tui_set_message(&state, 0,
                                    "已添加测试乘客（共 %d 人）", total);
                }
            }
        } else if (state.tab == TAB_SEATS) {
            tui_handle_seat_key(&state, key);
        } else if (state.tab == TAB_TRAINS) {
            tui_handle_train_key(&state, key);
        } else if (state.tab == TAB_CREATE) {
            tui_handle_create_key(&state, key);
        } else if (state.tab == TAB_STATIONS) {
            tui_handle_station_key(&state, key);
        } else if (state.tab == TAB_GROUPS) {
            tui_handle_group_key(&state, key);
        } else if (state.tab == TAB_ROUTE) {
            ;
        } else {
            tui_handle_seat_key(&state, key);
        }
        tui_draw(&state);
            }
        }
    }

    tui_terminal_restore();
    return 0;
}