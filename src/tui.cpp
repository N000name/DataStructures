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
    TAB_STATIONS,
    TAB_GROUPS,
    TAB_COUNT,
    TAB_SEATS = TAB_COUNT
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
    char dest_filter_city[32];
    char dest_filter_station[32];
    int group_selected;
    int group_scroll;
    int group_coach_selected;
    int group_coach_scroll;
    int seat_selected;
    int seat_row_scroll;
    char message[160];
    int message_is_error;
    time_t clock_now;
    time_t clock_last_real;
} TuiState;

static const char *const kTabNames[TAB_COUNT] = {"车次", "创建", "站点", "编组"};

static int tui_require_edit(TuiState *state);
static int tui_copy_field(char *dest, size_t size, const char *src);
static int tui_visible_stations(const TuiState *state, int *visible,
                                const char *city, const char *name);
static int tui_text_width(const char *text);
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
    if (state->core->group_count <= 0) {
        return nullptr;
    }
    if (state->group_selected < 0) {
        state->group_selected = 0;
    }
    if (state->group_selected >= state->core->group_count) {
        state->group_selected = state->core->group_count - 1;
    }
    return &state->core->groups[state->group_selected];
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

    tui_move(1, 1);
    fputs(C_TITLE "railsys" C_RESET "    ", stdout);
    for (i = 0; i < TAB_COUNT; ++i) {
        if (i == state->tab ||
            (state->tab == TAB_SEATS && i == TAB_GROUPS)) {
            fputs(C_ACTIVE, stdout);
        }
        printf("[%s]", kTabNames[i]);
        fputs(C_RESET " ", stdout);
    }
    tui_clock_text(state, time_text, sizeof(time_text));
    snprintf(date_info, sizeof(date_info), "%s %s%s",
             state->core->current_date, time_text,
             date_can_edit(state->core->current_date,
                           state->core->today) ? "" : " [只读]");
    tui_move(1, 48);
    fputs(C_DIM, stdout);
    tui_print_field(date_info, cols > 48 ? cols - 48 : 1);
    fputs(C_RESET, stdout);
    tui_hline(2, cols, '=');
}

// 右侧注释栏宽度（含分隔线）。
static int tui_note_width(void)
{
    return 22;
}

// 内容区可用宽度：右侧注释栏启用时扣除其宽度。
static int tui_content_width(int cols)
{
    int width = cols - 1;

    if (cols >= 100) {
        width = cols - tui_note_width() - 2;
    }
    return width > 0 ? width : 1;
}

// 按显示宽度折行，返回折出的行数。
static int tui_wrap_text(const char *text, int width,
                         char lines[][96], int max_lines)
{
    const char *cursor = text;
    int count = 0;

    while (*cursor != '\0' && count < max_lines) {
        const char *start = cursor;
        const char *last_space = nullptr;
        int used = 0;
        int bytes = 0;

        while (*cursor != '\0') {
            unsigned int codepoint;
            int length = tui_utf8_decode(cursor, &codepoint);
            int cells = tui_codepoint_width(codepoint);

            if (length <= 0) {
                break;
            }
            if (*cursor == ' ') {
                last_space = cursor;
            }
            if (used + cells > width) {
                break;
            }
            used += cells;
            bytes += length;
            cursor += length;
        }
        if (*cursor != '\0' && last_space != nullptr &&
            last_space > start) {
            bytes = (int)(last_space - start);
            cursor = last_space + 1;
        }
        if (bytes <= 0) {
            break;
        }
        if (bytes >= 96) {
            bytes = 95;
        }
        memcpy(lines[count], start, (size_t)bytes);
        lines[count][bytes] = '\0';
        ++count;
    }
    return count;
}

// 在右侧纵向绘制注释栏，返回是否已绘制。
static int tui_draw_side_note(int rows, int cols, const char *note)
{
    char lines[24][96];
    int width;
    int count;
    int start_col;
    int i;

    if (cols < 100) {
        return 0;
    }
    width = tui_note_width() - 3;
    count = tui_wrap_text(note, width, lines, 24);
    start_col = cols - tui_note_width() + 1;
    for (i = 0; i < rows - 2; ++i) {
        tui_move(i + 1, cols - tui_note_width());
        fputs(C_DIM, stdout);
        fputc('|', stdout);
        fputs(C_RESET, stdout);
    }
    for (i = 0; i < count && 3 + i <= rows - 4; ++i) {
        tui_move(3 + i, start_col);
        fputs(C_DIM, stdout);
        fputs(lines[i], stdout);
        fputs(C_RESET, stdout);
    }
    return 1;
}

// 绘制注释栏、状态栏和快捷键提示。
static void tui_draw_footer(const TuiState *state, int rows, int cols)
{
    const char *hint;
    const char *note;
    int status_row = rows - 2;
    int width = cols > 1 ? cols - 1 : 1;

    if (state->tab == TAB_TRAINS) {
        hint = "↑↓ 选择 E 改 D 删 F 筛选 C 清除 Tab 下页 q 上页 Esc 退";
        note = "注: 黄色到达时间表示跨日列车（到达时间早于出发时间）；"
               "编辑/删除需当天已创建该车次";
    } else if (state->tab == TAB_CREATE) {
        hint = "↑↓ 选模板 Enter 创建 F 筛选 C 清除 Tab 下页 q 上页 Esc 退";
        note = "注: 起点自动取模板当前站；终点与时间用方向键选择；"
               "已创建模板置顶高亮";
    } else if (state->tab == TAB_STATIONS) {
        hint = "↑↓ 站点 F 筛选 C 清除 Tab 下页 q 上页 Esc 退";
        note = "注: F 依次筛选站点、城市，空项跳过；站点数据来自 "
               "data/stations.csv，本页只读";
    } else if (state->tab == TAB_GROUPS) {
        hint = "↑↓ 编组 ←→ 车厢 Enter 座位 A 建组 C 入栈 E 改型 D 出栈";
        note = "注: 自定义编组为栈结构，车厢自动编号为 N号车；"
               "A 可选模板编组或自定义编组";
    } else {
        hint = "方向键 选座 A 分配 M 批量 F 释放 q 返回 Esc 退出";
        note = "注: 每排字母独立从 A 开始；* 表示已占用；"
               "卧铺每两排一条虚线，右侧为过道";
    }

    if (!tui_draw_side_note(rows, cols, note)) {
        tui_move(rows - 3, 1);
        fputs(C_DIM, stdout);
        tui_print_field(note, width);
        fputs(C_RESET, stdout);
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

    snprintf(info, sizeof(info),
             "起点: %s  终点: %s  ID: %s  匹配: %d 条",
             state->filter_from[0] != '\0'
                 ? state->filter_from : "(全部)",
             state->filter_to[0] != '\0'
                 ? state->filter_to : "(全部)",
             state->filter_id[0] != '\0'
                 ? state->filter_id : "(全部)",
             count);
    tui_move(3, 1);
    tui_print_field(info, tui_content_width(cols));

    tui_move(4, 1);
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
        tui_move(5, 1);
        fputs("没有匹配的车次", stdout);
        return;
    }

    row = 5;
    for (i = start; i < count && row <= rows - 4; ++i) {
        const Train *train = &state->core->trains.data[visible[i]];
        TrainSeatStats stats;

        service_train_seat_stats(state->core, train->id, &stats);
        tui_move(row, 1);
        if (i == state->train_selected) {
            fputs(C_ACTIVE, stdout);
        }
        fputs(i == state->train_selected ? "> " : "  ", stdout);
        tui_print_field(train->id, 8);
        tui_print_field(train->from, 10);
        tui_print_field(train->to, 10);
        tui_print_field(train->depart, 6);
        if (tui_is_cross_day(train)) {
            fputs(C_WARN, stdout);
        }
        tui_print_field(train->arrive, 6);
        if (tui_is_cross_day(train)) {
            fputs(C_RESET, stdout);
            if (i == state->train_selected) {
                fputs(C_ACTIVE, stdout);
            }
        }
        tui_print_field(train->current_station, 10);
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

// 判断模板是否匹配创建页的分项筛选条件。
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

// 生成创建页可见模板下标：已创建优先，再按模板顺序。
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

    snprintf(info, sizeof(info),
             "模板:%d 起点:%s 终点:%s ID:%s 匹配:%d %s",
             total,
             state->create_filter_from[0] != '\0'
                 ? state->create_filter_from : "(全部)",
             state->create_filter_to[0] != '\0'
                 ? state->create_filter_to : "(全部)",
             state->create_filter_id[0] != '\0'
                 ? state->create_filter_id : "(全部)",
             count,
             date_can_edit(state->core->current_date,
                           state->core->today) ? "" : "[只读]");
    tui_move(3, 1);
    tui_print_field(info, tui_content_width(cols));

    tui_move(4, 1);
    fputs("  ", stdout);
    tui_print_field("ID", 8);
    tui_print_field("当前站", 14);
    tui_print_field("状态", 8);

    if (count == 0) {
        tui_move(5, 1);
        fputs("没有匹配的模板", stdout);
        return;
    }

    row = 5;
    for (i = state->create_scroll;
         i < count && row <= rows - 4; ++i) {
        const Train *train = &state->core->templates.data[visible[i]];
        int created = tui_template_created(state, train->id);

        tui_move(row, 1);
        if (i == state->create_selected) {
            fputs(C_ACTIVE, stdout);
        } else if (created) {
            fputs(C_OK, stdout);
        }
        fputs(i == state->create_selected ? "> " : "  ", stdout);
        tui_print_field(train->id, 8);
        tui_print_field(train->current_station, 14);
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
        fputs("↑↓选择 Enter确认 Esc取消", stdout);
        fflush(stdout);
        {
            int key = tui_read_key(1000);

            if (key == KEY_ESC || key == 3 || key == 'q' || key == 'Q') {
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

        snprintf(header, sizeof(header), "选择终点站  站点:%s 城市:%s",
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
        fputs("↑↓选择 Enter确认 F筛选 C清除 Esc取消", stdout);
        fflush(stdout);
        {
            int key = tui_read_key(1000);

            if (key == KEY_ESC || key == 3 || key == 'q' || key == 'Q') {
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

    if (template_train == nullptr) {
        tui_set_message(state, 1, "模板库为空");
        return;
    }
    if (!tui_require_edit(state)) {
        return;
    }
    {
        int index = tui_pick_destination(state,
                                        template_train->current_station);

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
    if (tui_pick_time("选择到达时间", 10, arrive,
                      sizeof(arrive)) != 0) {
        tui_set_message(state, 0, "已取消创建车次");
        return;
    }

    memset(&train, 0, sizeof(train));
    if (tui_copy_field(train.id, sizeof(train.id),
                       template_train->id) != 0 ||
        tui_copy_field(train.current_station,
                       sizeof(train.current_station),
                       template_train->current_station) != 0 ||
        tui_copy_field(train.from, sizeof(train.from),
                       template_train->current_station) != 0 ||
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
    tui_set_message(state, 0, "已在 %s 创建车次 %s",
                    state->core->current_date, train.id);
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

    snprintf(info, sizeof(info),
             "站点:%d 城市:%d  城市筛选:%s  站点筛选:%s  匹配:%d",
             total, cities,
             state->station_filter_city[0] != '\0'
                 ? state->station_filter_city : "(全部)",
             state->station_filter_station[0] != '\0'
                 ? state->station_filter_station : "(全部)",
             count);
    tui_move(3, 1);
    tui_print_field(info, tui_content_width(cols));
    tui_move(4, 1);
    fputs("  ", stdout);
    tui_print_field("站点", 24);
    tui_print_field("城市", 14);

    if (total == 0) {
        tui_move(5, 1);
        fputs("站点数据为空，请检查 data/stations.csv", stdout);
        return;
    }
    if (count == 0) {
        tui_move(5, 1);
        fputs("没有匹配的站点", stdout);
        return;
    }

    row = 5;
    for (i = state->station_scroll;
         i < count && row <= rows - 4; ++i) {
        const Station *station =
            &state->core->stations.data[visible[i]];

        tui_move(row, 1);
        if (i == state->station_selected) {
            fputs(C_ACTIVE, stdout);
        }
        fputs(i == state->station_selected ? "> " : "  ", stdout);
        tui_print_field(station->station, 24);
        tui_print_field(station->city, 14);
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
    if (state->core->group_count == 0) {
        state->group_selected = 0;
        state->group_scroll = 0;
        state->group_coach_selected = 0;
        state->group_coach_scroll = 0;
    } else {
        if (state->group_selected < 0) {
            state->group_selected = 0;
        }
        if (state->group_selected >= state->core->group_count) {
            state->group_selected = state->core->group_count - 1;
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
        group = &state->core->groups[state->group_selected];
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
             state->core->group_count, coach_count);
    tui_move(3, 1);
    tui_print_field(info, tui_content_width(cols));

    tui_move(4, 1);
    fputs("  ", stdout);
    tui_print_field("车次", 14);
    tui_print_field("节数", 4);
    tui_move(4, right_col);
    tui_print_field("车厢", 8);
    tui_print_field("类型", 10);
    tui_print_field("座位", 6);
    tui_print_field("已占", 6);

    if (state->core->group_count == 0) {
        tui_move(5, 1);
        fputs("暂无编组，按 A 新建编组（自动生成 C1）", stdout);
        return;
    }

    row = 5;
    for (i = state->group_scroll;
         i < state->core->group_count && row <= rows - 4; ++i) {
        char number[16];

        tui_move(row, 1);
        if (i == state->group_selected) {
            fputs(C_ACTIVE, stdout);
        }
        fputs(i == state->group_selected ? "> " : "  ", stdout);
        tui_print_field(state->core->groups[i].train_id, 14);
        snprintf(number, sizeof(number), "%d",
                 tui_group_coach_count(&state->core->groups[i]));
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

            tui_move(row, right_col);
            if (coach_index == state->group_coach_selected) {
                fputs(C_ACTIVE, stdout);
            }
            fputs(coach_index == state->group_coach_selected ? "> " : "  ",
                  stdout);
            tui_print_field(coach->id, 8);
            {
                const CoachType *coach_type =
                    coach_type_find(&state->core->coach_types,
                                    coach->type_id);

                tui_print_field(coach_type != nullptr
                                    ? coach_type->name : coach->type_id,
                                10);
            }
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
    const CoachType *type = nullptr;
    int used;
    int capacity;
    int columns;
    int visible_rows;
    char info[128];

    if (group == nullptr || coach == nullptr) {
        tui_move(3, 1);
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
        tui_move(3, 1);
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
    tui_move(3, 1);
    tui_print_field(info, tui_content_width(cols));
    tui_move(4, 1);
    fputs("1A* 已占用  1A 空闲  A 分配选中  Esc 返回", stdout);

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
                int col = 9 + column * 4;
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
                    tui_move(5 + sep_visible, 1);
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

    tui_draw_header(state, cols);
    if (state->tab == TAB_TRAINS) {
        tui_draw_trains(state, rows, cols);
    } else if (state->tab == TAB_CREATE) {
        tui_draw_create(state, rows, cols);
    } else if (state->tab == TAB_STATIONS) {
        tui_draw_stations(state, rows, cols);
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

// 分项设置创建页筛选；直接回车留空表示该项不筛选。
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
    tui_set_message(state, 0, "创建页筛选已更新");
}

// 清除创建页筛选。
static void tui_clear_create_filter(TuiState *state)
{
    state->create_filter_from[0] = '\0';
    state->create_filter_to[0] = '\0';
    state->create_filter_id[0] = '\0';
    state->create_selected = 0;
    state->create_scroll = 0;
    tui_set_message(state, 0, "已清除创建页筛选");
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
        if (state->group_selected + 1 < state->core->group_count) {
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

// 运行交互式终端界面，正常退出返回 0。
int run_tui(RailsysState *core)
{
    TuiState state;
    int key;

    memset(&state, 0, sizeof(state));
    state.core = core;
    state.tab = TAB_TRAINS;
    state.clock_now = time(nullptr);
    state.clock_last_real = state.clock_now;
    tui_set_message(&state, 0, "就绪：Tab/q 切换页面，T 调时，Esc 退出");

    if (tui_terminal_enter() != 0) {
        return 1;
    }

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
                state.tab = TAB_GROUPS;
            } else {
                state.tab = (state.tab + TAB_COUNT - 1) % TAB_COUNT;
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
                state.tab = TAB_GROUPS;
            } else {
                state.tab = (state.tab + 1) % TAB_COUNT;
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
        } else {
            tui_handle_seat_key(&state, key);
        }
        tui_draw(&state);
    }

    tui_terminal_restore();
    return 0;
}