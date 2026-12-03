// src/main.cpp - 程序入口、核心状态生命周期与子命令分发

#include "railsys.hpp"

#include <cstdio>
#include <cstring>

static const Cmd kCommands[] = {
    {"train", "list", cmd_train_list, "列出全部车次"},
    {"train", "add", cmd_train_add, "新增车次"},
    {"train", "update", cmd_train_update, "修改车次信息"},
    {"train", "del", cmd_train_del, "删除车次"},
    {"group", "list", cmd_group_list, "列出全部车组"},
    {"group", "add", cmd_group_add, "新增车组"},
    {"group", "del", cmd_group_del, "删除车厢"},
    {"seat", "alloc", cmd_seat_alloc, "分配座席"},
    {"seat", "free", cmd_seat_free, "释放座席"},
    {"seat", "list", cmd_seat_list, "列出已占用座席"},
};

static const int kCommandCount =
    (int)(sizeof(kCommands) / sizeof(kCommands[0]));

// 打印用法、选项和全部已注册子命令。
static void print_usage(void)
{
    printf("用法: railsys <noun> <action> [参数]\n");
    printf("      railsys train list [--date YYYY-MM-DD] "
           "[--from 站名] [--to 站名]\n");
    printf("      railsys tui [--date YYYY-MM-DD]\n");
    printf("      railsys --help\n");
    printf("      railsys --version\n");
    printf("\n命令:\n");
    for (int i = 0; i < kCommandCount; ++i) {
        printf("  %s %s\t%s\n", kCommands[i].noun,
               kCommands[i].action, kCommands[i].desc);
    }
    printf("\n筛选选项 (train list):\n");
    printf("  --from 站名\t只显示从该站出发的车次\n");
    printf("  --to 站名\t只显示到达该站的车次\n");
    printf("\n全局选项:\n");
    printf("  --date YYYY-MM-DD\t指定运行日期，缺省为今天\n");
    printf("  --help\t显示本帮助\n");
    printf("  --version\t显示版本号\n");
    printf("\n交互界面:\n");
    printf("  railsys tui\t进入全屏终端界面\n");
}

// 按 noun/action 查找并执行子命令；未找到时返回用法错误。
static int dispatch_command(RailsysState *state, int argc, char **argv)
{
    if (argc >= 3) {
        for (int i = 0; i < kCommandCount; ++i) {
            if (strcmp(argv[1], kCommands[i].noun) == 0 &&
                strcmp(argv[2], kCommands[i].action) == 0) {
                return kCommands[i].fn(state, argc - 3, argv + 3);
            }
        }
    }

    fprintf(stderr, "error: unknown command:");
    for (int i = 1; i < argc; ++i) {
        fprintf(stderr, " %s", argv[i]);
    }
    fprintf(stderr, "\n");
    return 2;
}


// 过滤命令行中的 --date 并确定运行日期，成功返回 0。
static int filter_date_args(int *argc, char **argv, char out[DATE_TEXT],
                            RailsysError *error)
{
    char today[DATE_TEXT];
    int input;
    int output = 1;

    if (date_today(today) != 0) {
        railsys_error_set(error, "cannot determine today's date");
        return -1;
    }
    snprintf(out, DATE_TEXT, "%s", today);
    for (input = 1; input < *argc; ++input) {
        if (strcmp(argv[input], "--date") == 0) {
            if (input + 1 >= *argc) {
                railsys_error_set(error, "missing value for --date");
                return -1;
            }
            if (!date_is_valid(argv[input + 1])) {
                railsys_error_set(error, "invalid date: %s",
                                  argv[input + 1]);
                return -1;
            }
            snprintf(out, DATE_TEXT, "%s", argv[input + 1]);
            ++input;
        } else {
            argv[output++] = argv[input];
        }
    }
    argv[output] = nullptr;
    *argc = output;
    return 0;
}

// 解析全局选项、装载核心状态、分发子命令并在退出前释放编组。
int main(int argc, char **argv)
{
    RailsysState state;
    RailsysError error;
    char date[DATE_TEXT];
    int exit_code = 0;

    if (filter_date_args(&argc, argv, date, &error) != 0) {
        fprintf(stderr, "error: %s\n", error.message);
        return 2;
    }
    if (argc == 1) {
        print_usage();
        return 0;
    }
    if (strcmp(argv[1], "--help") == 0) {
        print_usage();
        return 0;
    }
    if (strcmp(argv[1], "--version") == 0) {
        printf("%s\n", RAILSYS_VERSION);
        return 0;
    }
    if (strcmp(argv[1], "tui") == 0 && argc != 2) {
        fprintf(stderr, "error: usage: railsys tui\n");
        return 2;
    }
    railsys_state_init(&state);
    if (railsys_state_load_date(&state, date, &error) != 0) {
        fprintf(stderr, "error: %s\n", error.message);
        railsys_state_destroy(&state);
        return 1;
    }

    if (strcmp(argv[1], "tui") == 0) {
        exit_code = run_tui(&state);
    } else {
        exit_code = dispatch_command(&state, argc, argv);
    }

    railsys_state_destroy(&state);
    return exit_code;
}