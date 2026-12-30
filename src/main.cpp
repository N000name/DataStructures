// src/main.cpp - 程序入口、核心状态生命周期与子命令分发

#include "railsys.hpp"

#include <cstdio>
#include <cstring>

static const Cmd kCommands[] = {
    {"train", "list", cmd_train_list, "列出全部车次"},
    {"train", "add", cmd_train_add, "新增车次"},
    {"train", "update", cmd_train_update, "修改车次信息"},
    {"train", "del", cmd_train_del, "删除车次及其座席、乘客记录"},
    {"train", "seed", cmd_train_seed, "按每日计划路线调度可用列车开行"},
    {"train", "route", cmd_train_route, "查看车次经停路线"},
    {"train", "reassign", cmd_train_reassign,
     "用现有列车修改每日行程（可换车/路线/时间）"},
    {"group", "list", cmd_group_list, "列出全部车组"},
    {"group", "add", cmd_group_add, "新增车组"},
    {"group", "update", cmd_group_update, "修改车厢类型"},
    {"group", "del", cmd_group_del, "删除车厢"},
    {"seat", "alloc", cmd_seat_alloc, "分配座席"},
    {"seat", "free", cmd_seat_free, "释放座席"},
    {"seat", "list", cmd_seat_list, "列出已占用座席"},
    {"ticket", "buy", cmd_ticket_buy, "按区间购票并出票"},
    {"ticket", "transfer", cmd_ticket_transfer, "查询中转优选方案"},
    {"search", "station", cmd_search_station,
     "用 KMP 在站点名称中搜索关键词"},
    {"search", "train", cmd_search_train,
     "用 KMP 在车次编号/站名/经停站中搜索关键词"},
    {"station", "query", cmd_station_query,
     "用哈希表按站点编号 S001 或站名精确查找"},
    {"index", "query", cmd_index_query,
     "用 BST/哈希/B树索引查询当前日期车次"},
    {"index", "range", cmd_index_range,
     "用 BST 按车次编号闭区间范围查询"},
    {"index", "bench", cmd_index_bench,
     "构建三种索引并测试相同查询次数性能"},
};

static const int kCommandCount =
    (int)(sizeof(kCommands) / sizeof(kCommands[0]));

// 打印用法、选项和全部已注册子命令。
static void print_usage(void)
{
    printf("用法: railsys <noun> <action> [参数]\n");
    printf("      railsys train seed\n");
    printf("      railsys train route --id <id>\n");
    printf("      railsys search station --keyword <关键词>\n");
    printf("      railsys search train --keyword <关键词>\n");
    printf("      railsys station query --id S001 | --name <站名>\n");
    printf("      railsys index query --type bst|hash|btree --id <车次>\n");
    printf("      railsys index range --type bst --low <id> --high <id>\n");
    printf("      railsys index bench --queries 100000\n");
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
    printf("\n编组说明:\n");
    printf("  添加车厢时用 ↑/↓ 选择类型；类型定义见 data/coach_types.csv\n");
    printf("  CLI 可用 --type business/first_seat/second_seat/...\n");
    printf("  自定义编组为栈结构，车厢自动编号为 1号车、2号车...\n");
    printf("  group add 省略 --coach 时自动入栈；D 键出栈\n");
    printf("\n全局选项:\n");
    printf("  --date YYYY-MM-DD\t指定运行日期，缺省为今天\n");
    printf("  --help\t显示本帮助\n");
    printf("  --version\t显示版本号\n");
    printf("\n交互界面:\n");
    printf("  railsys tui\t进入全屏终端界面\n");
    printf("  Tab/q/Esc\t\t下一页/上一页/退出\n");
    printf("  [ / ]\t\t前一天/后一天\n");
    printf("  Y / H\t\t输入日期/回到今天\n");
    printf("\nTUI 页面:\n");
    printf("  启动\t\t先选择购票系统或管理员系统\n");
    printf("  Tab\t\t在 车次/列车/编组 之间切换\n");
    printf("  q\t\t返回上一页（与 Tab 相反）\n");
    printf("  车次页\t选择、修改、删除；F 分项筛选（空项跳过）\n");
    printf("  列车页\tEnter 按每日计划创建；A 按每日计划路线调度开行\n");
    printf("  P\t\t打开/关闭站点页（不作为顶层页签）\n");
    printf("  乘客页\t↑↓ 查看；A 添加空记录；q 返回座席\n");
    printf("  编组页\tEnter 座席；F 筛选车次；X 清空座席\n");

    printf("\n车次站点规则:\n");
    printf("  起点和终点必须在 data/stations.csv 中\n");
    printf("  当前站必须等于起点；train add 缺省时自动取起点\n");

    printf("\nTUI 时间系统:\n");
    printf("  T\t\t调整时间，输入 +1h、-30m、+10s\n");
    printf("  R\t\t在调整提示中输入 R，读取本机现实时间\n");
    printf("  日期后始终显示 HH:MM:SS，并每秒刷新\n");

    printf("\nTUI 座席子页:\n");
    printf("  方向键\t选择座席（按当前列数移动）\n");
    printf("  A\t\t分配当前选中的空闲座席\n");
    printf("  M\t\t从空闲链表按顺序批量分配\n");
    printf("  F\t\t释放当前选中的已占用座席\n");
    printf("  q\t\t返回上一级；车次页 q 回到系统选择；Esc 退出\n");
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