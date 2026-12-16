// include/railsys.hpp - railsys 公共类型、核心状态、持久化与业务服务接口

#ifndef RAILSYS_HPP
#define RAILSYS_HPP

#include <cstddef>

#define MAX_TRAINS 100
#define MAX_GROUPS 50
#define SEAT_TOTAL 100
#define MAX_COACH_TYPES 12
#define MAX_FORMATION_TEMPLATES 8
#define MAX_PASSENGERS 512
#define MAX_TEMPLATE_COACHES 20
#define MAX_STATIONS 100
#define RAILSYS_VERSION "2.0"
#define RAILSYS_ERROR_SIZE 192
#define DATE_TEXT 11

// 一个车次的基础信息，字段长度用于容纳 CSV 中的文本。
typedef struct {
    char id[16];
    char from[32];
    char to[32];
    char depart[8];
    char arrive[8];
    char current_station[32];
} Train;

// 管理车次的定长顺序表。
typedef struct {
    Train data[MAX_TRAINS];
    int length;
} SeqList;

// 一个真实站点及其所属城市。
typedef struct {
    char city[32];
    char station[32];
} Station;

// 站点总表。
typedef struct {
    Station data[MAX_STATIONS];
    int length;
} StationList;

// 一节车厢内的一个座席槽位。
typedef struct {
    char id[8];
    int next;
    int used;
} Seat;

// 一节车厢的座席池，用数组下标维护空闲/占用链表。
typedef struct {
    Seat slots[SEAT_TOTAL];
    int capacity;
    int columns;
    int rows;
    int free_head;
    int used_head;
} SeatPool;

// 单链表中的一节车厢，拥有独立的座席池。
typedef struct Coach {
    char id[16];
    char type_id[24];
    int columns;
    int rows;
    SeatPool seats;
    struct Coach *next;
} Coach;

// 一种车厢类型的容量和座席布局。
typedef struct {
    char id[24];
    char name[32];
    int columns;
    int rows;
    int min_per_row;
    int max_per_row;
    int capacity;
    int aisle_after;
    int row_separator;
    int is_sleeper;
    int is_dining;
} CoachType;

typedef struct {
    CoachType data[MAX_COACH_TYPES];
    int length;
} CoachTypeList;

// 一名乘客及其占用的座席。
typedef struct {
    char train_id[16];
    char coach_id[16];
    char seat_id[8];
    char name[32];
    char id_number[24];
    char contact[64];
} Passenger;

typedef struct {
    Passenger data[MAX_PASSENGERS];
    int length;
} PassengerList;

// 一套预定义的编组模板。
typedef struct {
    char id[24];
    char name[32];
    char type_ids[MAX_TEMPLATE_COACHES][24];
    int coach_count;
} FormationTemplate;

typedef struct {
    FormationTemplate data[MAX_FORMATION_TEMPLATES];
    int length;
} FormationTemplateList;

// 一个车次的编组头，车厢由 head 开始通过 next 串联。
typedef struct {
    char train_id[16];
    Coach *head;
    Coach *tail;
} Group;

// 核心运行时状态，由 main 或测试初始化，前端只通过服务层修改。
typedef struct {
    SeqList trains;
    SeqList templates;
    StationList stations;
    CoachTypeList coach_types;
    FormationTemplateList formation_templates;
    PassengerList passengers;
    Group groups[MAX_GROUPS];
    int group_count;
    char current_date[DATE_TEXT];
    char today[DATE_TEXT];
} RailsysState;

// 统一错误文本；服务返回非 0 时由前端负责展示。
typedef struct {
    char message[RAILSYS_ERROR_SIZE];
} RailsysError;

// 当前日期下车次的座席统计。
typedef struct {
    int total;
    int occupied;
    int free;
} TrainSeatStats;

// 子命令处理函数类型：state 为共享核心状态，argc/argv 为命令剩余参数。
typedef int (*Handler)(RailsysState *state, int argc, char **argv);

// 一条子命令的注册项，由 main.cpp 的命令表使用。
typedef struct {
    const char *noun;
    const char *action;
    Handler fn;
    const char *desc;
} Cmd;

// 清空错误文本。
void railsys_error_clear(RailsysError *error);

// 按 printf 风格写入错误文本。
void railsys_error_set(RailsysError *error, const char *format, ...);

// 初始化核心状态为空车次表和空编组表。
void railsys_state_init(RailsysState *state);

// 装载指定日期的车次、共享编组和该日期座席状态，成功返回 0。
int railsys_state_load_date(RailsysState *state, const char *date,
                            RailsysError *error);

// 在已装载编组的基础上切换到另一个日期，成功返回 0。
int railsys_state_switch_date(RailsysState *state, const char *date,
                              RailsysError *error);

// 释放全部编组车厢节点。
void railsys_state_destroy(RailsysState *state);

// 校验 YYYY-MM-DD 日期是否合法。
int date_is_valid(const char *date);

// 取得本地今天日期，成功返回 0。
int date_today(char out[DATE_TEXT]);

// 日期加减天数，成功返回 0。
int date_add_days(const char *date, int days, char out[DATE_TEXT]);

// 按字典顺序比较两个合法日期。
int date_compare(const char *left, const char *right);

// 判断日期是否在可查看窗口 today-7 .. today+15。
int date_can_view(const char *date, const char *today);

// 判断日期是否在可编辑窗口 today .. today+15。
int date_can_edit(const char *date, const char *today);

// 从 CSV 文件按表头装载车次，成功返回 0。
int load_trains(const char *path, Train *out, int max, int *count,
                RailsysError *error);

// 装载只有编号和当前站的车次模板。
int load_train_templates(const char *path, Train *out, int max,
                         int *count, RailsysError *error);

// 从 CSV 文件装载站点总表，成功返回 0。
int load_stations(const char *path, StationList *out, RailsysError *error);

// 按站点名称查找，找不到返回 nullptr。
const Station *station_find(const StationList *stations,
                            const char *station_name);

// 从 data/coach_types.csv 装载车厢类型。
int coach_types_load(CoachTypeList *types, RailsysError *error);

// 按类型编号查找，找不到返回 nullptr。
const CoachType *coach_type_find(const CoachTypeList *types,
                                 const char *type_id);

// 装载指定日期的乘客名单；文件不存在时为空。
int passenger_state_load(PassengerList *passengers, const char *date,
                         RailsysError *error);

// 将乘客名单写回指定日期文件。
int passenger_state_save(const PassengerList *passengers,
                         const char *date, RailsysError *error);

// 从 data/formation_templates.csv 装载模板编组。
int formation_templates_load(FormationTemplateList *templates,
                             const CoachTypeList *types,
                             RailsysError *error);

// 从 data/trains.csv 装载 50 条模板（编号 + 当前站）。
int train_catalog_load(RailsysState *state, RailsysError *error);

// 装载当前日期的车次文件，不存在时创建只有表头的空文件。
int train_state_load(RailsysState *state, RailsysError *error);

// 将车次顺序表保存到运行时状态文件。
int train_state_save(const RailsysState *state, RailsysError *error);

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

// 在指定编组内查找车厢，找不到返回 nullptr。
Coach *group_find_coach(Group *group, const char *coach_id);

// 按编号生成车厢名："1号车"、"2号车"。
void group_format_coach_id(int number, char *out, size_t size);

// 计算编组下一个可用车厢编号（栈顶编号 + 1）。
int group_next_coach_number(const Group *group);

// 新建车次编组并生成 1号车，指定车厢类型。
int group_create_train(Group *groups, int *n, const char *train_id,
                       const char *type_id,
                       const CoachTypeList *types);

// 向已有编组追加指定类型的车厢。
int group_add_coach(Group *groups, int *n, const char *train_id,
                    const char *coach_id, const char *type_id,
                    const CoachTypeList *types);

// 弹出栈顶车厢（最后添加的一节）；删空时删除整个编组。
int group_pop_coach(Group *groups, int *n, const char *train_id,
                    char *popped_id, size_t popped_size);

// 删除车厢；删掉最后一节时同时删除该编组，成功返回 0。
int group_del_coach(Group *groups, int *n, const char *train_id,
                    const char *coach_id);

// 兼容旧接口：追加一节默认 60 座车厢，成功返回 0。
int group_append(Group *groups, int n, const char *train_id,
                 const char *coach_id);

// 打印指定编组中的车厢、座位数和占用数。
void group_print(Group *groups, int n, const char *train_id);

// 释放全部编组中的车厢节点。
void group_destroy_all(Group *groups, int n);

// 重置所有车厢的座席池为空闲状态，保留原容量。
void group_reset_seats(Group *groups, int n);

// 清除所有日期文件中指定车次/车厢的座席记录。
int seat_state_purge_coach(const char *train_id, const char *coach_id,
                           RailsysError *error);

// 从 data/state/groups/groups.csv 装载编组，文件不存在时按空表处理。
int group_load_state(Group *groups, int *n,
                     const CoachTypeList *types, RailsysError *error);

// 将全部编组重写到 data/state/groups/groups.csv。
int group_save_state(Group *groups, int n, RailsysError *error);

// 从指定日期的座席文件恢复每节车厢的占用状态。
int seat_state_load(Group *groups, int n, const char *date,
                    RailsysError *error);

// 将每节车厢的座席占用状态写入指定日期的座席文件。
int seat_state_save(const Group *groups, int n, const char *date,
                    RailsysError *error);

// 初始化座席池，默认把所有 80 个座席串成空闲链表。
void seat_init(SeatPool *pool);

// 按指定容量初始化座席池；统一布局为 12 排 × 5 列。
void seat_init_count(SeatPool *pool, int capacity);

// 按列数、排数和容量初始化独立座席布局。
void seat_init_layout(SeatPool *pool, int columns, int rows, int capacity);

// 将指定座席从空闲链表摘除并挂到已占用链表，成功返回 0。
int seat_mark_used(SeatPool *pool, const char *id);

// 从空闲链表头分配一个座席，成功返回 0，无空闲返回 -1。
int seat_alloc(SeatPool *pool, char *out_id);

// 按座席编号释放并挂回空闲链表，成功返回 0，找不到返回 -1。
int seat_free(SeatPool *pool, const char *id);

// 按已占用链表顺序打印全部已占用座席编号。
void seat_print(const SeatPool *pool);

// 统计当前日期下车次所有车厢的总座席、已占和空余数。
void service_train_seat_stats(const RailsysState *state,
                              const char *train_id,
                              TrainSeatStats *stats);

// 新增车次并保存状态，成功返回 0。
int service_train_add(RailsysState *state, const Train *train,
                      RailsysError *error);

// 修改指定车次并保存状态，成功返回 0。
int service_train_update(RailsysState *state, const char *id,
                         const Train *updated, RailsysError *error);

// 删除指定车次并保存状态，成功返回 0。
int service_train_del(RailsysState *state, const char *id,
                      RailsysError *error);

// 新建编组（自动 C1）并保存状态，指定车厢类型。
int service_group_create(RailsysState *state, const char *train_id,
                         const char *type_id, RailsysError *error);

// 向已有编组追加指定类型车厢并保存状态。
int service_group_add_coach(RailsysState *state, const char *train_id,
                            const char *coach_id, const char *type_id,
                            RailsysError *error);

// 修改已有车厢类型；换型后清空该车厢所有日期的座席。
int service_group_update_coach_type(RailsysState *state,
                                    const char *train_id,
                                    const char *coach_id,
                                    const char *type_id,
                                    RailsysError *error);

// 弹出栈顶车厢并保存状态，成功返回 0。
int service_group_pop_coach(RailsysState *state, const char *train_id,
                            char *popped_id, size_t popped_size,
                            RailsysError *error);

// 为当前编组追加一名测试乘客并保存。
int service_passenger_add_test(RailsysState *state,
                               const char *train_id,
                               const char *coach_id,
                               RailsysError *error);

// 删除车厢并保存状态，成功返回 0。
int service_group_del_coach(RailsysState *state, const char *train_id,
                            const char *coach_id, RailsysError *error);

// 从指定车厢分配 up to count 个座席，并保存座席状态。
int service_seat_alloc(RailsysState *state, const char *train_id,
                       const char *coach_id, int count, char ids[][8],
                       int max_ids, int *allocated, RailsysError *error);

// 分配指定车厢中的指定座席，成功返回 0。
int service_seat_alloc_selected(RailsysState *state, const char *train_id,
                                const char *coach_id, const char *seat_id,
                                RailsysError *error);

// 清空指定车厢在当前日期的全部座席占用。
int service_seat_clear_coach(RailsysState *state, const char *train_id,
                             const char *coach_id, int *cleared,
                             RailsysError *error);

// 释放指定车厢中的座席并保存状态，成功返回 0。
int service_seat_free(RailsysState *state, const char *train_id,
                      const char *coach_id, const char *seat_id,
                      RailsysError *error);

// 处理 train list 子命令。
int cmd_train_list(RailsysState *state, int argc, char **argv);

// 处理 train add 子命令。
int cmd_train_add(RailsysState *state, int argc, char **argv);

// 处理 train update 子命令。
int cmd_train_update(RailsysState *state, int argc, char **argv);

// 处理 train del 子命令。
int cmd_train_del(RailsysState *state, int argc, char **argv);

// 处理 group list 子命令。
int cmd_group_list(RailsysState *state, int argc, char **argv);

// 处理 group add 子命令。
int cmd_group_add(RailsysState *state, int argc, char **argv);

// 修改已有车厢类型。
int cmd_group_update(RailsysState *state, int argc, char **argv);

// 处理 group del 子命令。
int cmd_group_del(RailsysState *state, int argc, char **argv);

// 处理 seat alloc 子命令。
int cmd_seat_alloc(RailsysState *state, int argc, char **argv);

// 处理 seat free 子命令。
int cmd_seat_free(RailsysState *state, int argc, char **argv);

// 处理 seat list 子命令。
int cmd_seat_list(RailsysState *state, int argc, char **argv);

// 运行交互式终端界面，正常退出返回 0。
int run_tui(RailsysState *state);

#endif