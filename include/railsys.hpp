// include/railsys.hpp - railsys 公共类型、顺序表、单链表与静态链表接口

#ifndef RAILSYS_HPP
#define RAILSYS_HPP

#define MAX_TRAINS 100
#define MAX_GROUPS 50
#define SEAT_TOTAL 60

// 一个车次的基础信息，字段长度用于容纳 CSV 中的文本。
typedef struct {
    char id[16];
    char from[32];
    char to[32];
    char depart[8];
    char arrive[8];
    int seats;
} Train;

// 管理车次的定长顺序表。
typedef struct {
    Train data[MAX_TRAINS];
    int length;
} SeqList;

// 单链表中的一个车厢节点。
typedef struct Coach {
    char id[16];
    struct Coach *next;
} Coach;

// 一个车次的编组头，车厢由 head 开始通过 next 串联。
typedef struct {
    char train_id[16];
    Coach *head;
    Coach *tail;
} Group;

// 当前进程共享的编组存储，由 main 初始化并在返回前释放。
extern Group g_groups[MAX_GROUPS];
extern int g_group_count;

// 静态链表中的一个座席槽位。
typedef struct {
    char id[8];
    int next;
    int used;
} Seat;

// 用数组下标维护空闲链表和已占用链表的座席池。
typedef struct {
    Seat slots[SEAT_TOTAL];
    int free_head;
    int used_head;
} SeatPool;

// 子命令处理函数类型：argc/argv 为命令后剩余的参数。
typedef int (*Handler)(int argc, char **argv);

// 一条子命令的注册项，由 main.cpp 的命令表使用。
typedef struct {
    const char *noun;
    const char *action;
    Handler fn;
    const char *desc;
} Cmd;

// 从 CSV 文件按表头装载车次，成功返回 0。
int load_trains(const char *path, Train *out, int max, int *count);

// 优先从运行时状态、否则从初始 CSV 装载车次顺序表。
int train_state_load(SeqList *list);

// 将车次顺序表保存到运行时状态文件。
int train_state_save(const SeqList *list);

// 从运行时状态文件恢复座席池，文件不存在时全空闲。
int seat_state_load(SeatPool *pool);

// 将座席池的已占用状态保存到运行时状态文件。
int seat_state_save(const SeatPool *pool);

// 初始化顺序表为空表。
void seqlist_init(SeqList *list);

// 在顺序表尾部插入车次，成功返回 0，表满返回 -1。
int seqlist_add(SeqList *list, const Train *train);

// 按车次编号删除并前移后续元素，成功返回 0，找不到返回 -1。
int seqlist_del_by_id(SeqList *list, const char *id);

// 按车次编号查找，找到返回元素地址，否则返回 nullptr。
Train *seqlist_find_by_id(SeqList *list, const char *id);

// 初始化所有编组并清零编组数量。
void group_init_all(Group *groups, int *n);

// 查找指定车次的编组，找不到返回 nullptr。
Group *group_find(Group *groups, int n, const char *train_id);

// 向指定车次追加车厢，成功返回 0，编组已满返回 -1。
int group_append(Group *groups, int n, const char *train_id,
                 const char *coach_id);

// 按顺序打印指定车次的全部车厢编号。
void group_print(Group *groups, int n, const char *train_id);

// 释放全部编组中的车厢节点。
void group_destroy_all(Group *groups, int n);

// 从 data/state/groups.csv 装载编组，文件不存在时按空表处理。
int group_load_state(Group *groups, int *n);

// 将全部编组重写到 data/state/groups.csv。
int group_save_state(Group *groups, int n);

// 初始化座席池，把所有座席串成空闲链表。
void seat_init(SeatPool *pool);

// 从空闲链表头分配一个座席，成功返回 0，无空闲返回 -1。
int seat_alloc(SeatPool *pool, char *out_id);

// 按座席编号释放并挂回空闲链表，成功返回 0，找不到返回 -1。
int seat_free(SeatPool *pool, const char *id);

// 按已占用链表顺序打印全部已占用座席编号。
void seat_print(const SeatPool *pool);

// 处理 train list 子命令。
int cmd_train_list(int argc, char **argv);

// 处理 train add 子命令。
int cmd_train_add(int argc, char **argv);

// 处理 train update 子命令。
int cmd_train_update(int argc, char **argv);

// 处理 train del 子命令。
int cmd_train_del(int argc, char **argv);

// 处理 group list 子命令。
int cmd_group_list(int argc, char **argv);

// 处理 group add 子命令。
int cmd_group_add(int argc, char **argv);

// 处理 seat alloc 子命令。
int cmd_seat_alloc(int argc, char **argv);

// 处理 seat free 子命令。
int cmd_seat_free(int argc, char **argv);

// 处理 seat list 子命令。
int cmd_seat_list(int argc, char **argv);

// 运行交互式终端界面，正常退出返回 0。
int run_tui(void);

// 初始化数据加载模块；本阶段为空实现。
void loader_init(void);

#endif