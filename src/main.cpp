// src/main.cpp - 程序入口、编组状态生命周期与子命令分发

#include "railsys.hpp"

#include <cstdio>
#include <cstring>

// 当前进程的编组存储，由 main 统一初始化并释放。
Group g_groups[MAX_GROUPS];
int g_group_count = 0;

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
    printf("      railsys train list [--from 站名] [--to 站名]\n");
    printf("      railsys tui\n");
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
    printf("  --help\t显示本帮助\n");
    printf("  --version\t显示版本号\n");
    printf("\n交互界面:\n");
    printf("  railsys tui\t进入全屏终端界面\n");
}

// 按 noun/action 查找并执行子命令；未找到时返回用法错误。
static int dispatch_command(int argc, char **argv)
{
    if (argc >= 3) {
        for (int i = 0; i < kCommandCount; ++i) {
            if (strcmp(argv[1], kCommands[i].noun) == 0 &&
                strcmp(argv[2], kCommands[i].action) == 0) {
                return kCommands[i].fn(argc - 3, argv + 3);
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

// 解析全局选项、分发子命令，并在退出前释放编组链表。
int main(int argc, char **argv)
{
    int exit_code = 0;

    group_init_all(g_groups, &g_group_count);
    if (group_load_state(g_groups, &g_group_count) != 0) {
        group_destroy_all(g_groups, g_group_count);
        return 1;
    }
    if (seat_state_load(g_groups, g_group_count) != 0) {
        group_destroy_all(g_groups, g_group_count);
        return 1;
    }

    if (argc == 1) {
        print_usage();
    } else if (strcmp(argv[1], "--help") == 0) {
        print_usage();
    } else if (strcmp(argv[1], "--version") == 0) {
        printf("%s\n", RAILSYS_VERSION);
    } else if (strcmp(argv[1], "tui") == 0) {
        if (argc != 2) {
            fprintf(stderr, "error: usage: railsys tui\n");
            exit_code = 2;
        } else {
            exit_code = run_tui();
        }
    } else {
        exit_code = dispatch_command(argc, argv);
    }

    group_destroy_all(g_groups, g_group_count);
    return exit_code;
}