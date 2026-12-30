// include/railsys.hpp - railsys 公共类型、核心状态、持久化与业务服务接口

#ifndef RAILSYS_HPP
#define RAILSYS_HPP

#include <cstddef>

#define MAX_TRAINS 352
#define MAX_GROUPS 384
#define SEAT_TOTAL 100
#define MAX_COACH_TYPES 12
#define MAX_FORMATION_TEMPLATES 8
#define MAX_PASSENGERS 512
#define MAX_BOOKINGS 2048
#define MAX_RAIL_LINES 64
#define MAX_LINE_STOPS 48
#define MAX_ROUTE_STOPS 40
#define MAX_STATION_ROUTE_POOLS 64
#define MAX_ROUTES 256
#define MAX_ROUTE_POOL 32
#define MAX_TEMPLATE_COACHES 20
#define MAX_STATIONS 256
#define RAILSYS_VERSION "2.0"
#define RAILSYS_ERROR_SIZE 192
#define DATE_TEXT 11
#define HASH_TABLE_CAPACITY 1024
#define BTREE_ORDER 4
#define BTREE_MAX_KEYS (BTREE_ORDER - 1)

// 一个车次的基础信息，字段长度用于容纳 CSV 中的文本。
typedef struct {
    char id[16];
    char from[32];
    char to[32];
    char depart[8];
    char arrive[8];
    char current_station[32];
    int stop_count;
    char stop_station[MAX_ROUTE_STOPS][32];
    char stop_arrive[MAX_ROUTE_STOPS][8];
    char stop_depart[MAX_ROUTE_STOPS][8];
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
    char grade[16];
} Station;

// 站点总表。
typedef struct {
    Station data[MAX_STATIONS];
    int length;
} StationList;

// 站点编号：按 stations.csv 顺序从 1 开始格式化为 S001、S002...
void station_id_format(int index, char out[8]);

// KMP 字符串匹配：返回 pattern 在 text 中首次出现的字节下标，未找到返回 -1。
// text 或 pattern 为 nullptr 返回 -1；空 pattern 返回 0；支持 UTF-8 中文关键词。
int kmp_search(const char *text, const char *pattern);

// 普通二叉搜索树，按车次编号排序；插入返回 1 成功、0 重复、-1 非法。
typedef struct BstNode BstNode;
typedef struct {
    BstNode *root;
} BstTree;

void bst_init(BstTree *tree);
int bst_insert(BstTree *tree, const char *id);
const char *bst_find(const BstTree *tree, const char *id);
void bst_destroy(BstTree *tree);
// 收集 [low, high] 闭区间内的编号（按字典序升序）；low/high 为 NULL 或空串表示无界；
// 最多写入 max_out 个编号，返回实际写入个数。
int bst_range_collect(const BstTree *tree, const char *low,
                      const char *high, char out[][16], int max_out);

// 开放寻址哈希表（线性探测、FNV-1a 自写哈希），按车次编号索引。
typedef struct {
    char keys[HASH_TABLE_CAPACITY][16];
    unsigned char used[HASH_TABLE_CAPACITY];
    int values[HASH_TABLE_CAPACITY];
    int count;
} HashTable;

void hash_table_init(HashTable *table);
int hash_table_insert(HashTable *table, const char *id);
int hash_table_insert_value(HashTable *table, const char *id,
                            int value);
const char *hash_table_find(const HashTable *table, const char *id);
int hash_table_find_value(const HashTable *table, const char *id);
void hash_table_destroy(HashTable *table);

// 固定 4 阶 B 树（每个节点最多 3 个关键字），按车次编号索引。
typedef struct BTreeNode BTreeNode;
typedef struct {
    BTreeNode *root;
} BTree;

void btree_init(BTree *tree);
int btree_insert(BTree *tree, const char *id);
const char *btree_find(const BTree *tree, const char *id);
void btree_destroy(BTree *tree);
int btree_count_keys(const BTree *tree);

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
    char phone[16];
    char email[64];
    char board[32];
    char alight[32];
} Passenger;

// 一条按区间占用的座席记录。
typedef struct {
    char train_id[16];
    char coach_id[16];
    char seat_id[8];
    char board[32];
    char alight[32];
} SeatBooking;

typedef struct {
    SeatBooking data[MAX_BOOKINGS];
    int length;
} BookingList;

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

// 一条铁路线路及其沿途车站、累计里程。
typedef struct {
    char station[32];
    double km;
} LineStop;

typedef struct {
    char id[16];
    char name[32];
    LineStop stops[MAX_LINE_STOPS];
    int stop_count;
} RailLine;

typedef struct {
    RailLine data[MAX_RAIL_LINES];
    int length;
} RailLineList;

// 某站点某字头列车的路线池（按顺序轮换终点）。
typedef struct {
    char station[32];
    char prefix;
    char destinations[MAX_ROUTE_POOL][32];
    int count;
    int next_index;
} StationRoutePool;

typedef struct {
    StationRoutePool data[MAX_STATION_ROUTE_POOLS];
    int length;
} StationRoutePoolList;

// 一条每日固定开行的列车计划：区间与经停站。
typedef struct {
    char id[16];
    char from[32];
    char to[32];
    char depart[8];
    int stop_count;
    char stops[MAX_ROUTE_STOPS][32];
} DailyPlanService;

typedef struct {
    DailyPlanService data[MAX_TRAINS];
    int length;
} DailyPlanList;

// 路线库条目：路线与列车分离管理。
typedef struct {
    char id[16];
    char name[48];
    int is_daily;
    char from[32];
    char to[32];
    char depart[8];
    int stop_count;
    char stops[MAX_ROUTE_STOPS][32];
} RouteDef;

typedef struct {
    RouteDef data[MAX_ROUTES];
    int length;
} RouteLibrary;

// 中转方案：两程列车 + 中转站 + 时间与排序指标。
#define MAX_TRANSFER_PLANS 64
typedef struct {
    char train1[16];
    char train2[16];
    char from[32];
    char transfer[32];
    char to[32];
    char dep1[8];
    char arr1[8];
    char dep2[8];
    char arr2[8];
    int dep1_abs;
    int arr1_abs;
    int dep2_abs;
    int arr2_abs;
    int wait_minutes;
    int duration_minutes;
    int detour_km;
    int free_seats1;
    int free_seats2;
} TransferPlan;

typedef struct RailsysState RailsysState;

// 当前日期车次的三种内存索引（数据源为 RailsysState.trains，不写持久化文件）。
#define INDEX_TYPE_BST 0
#define INDEX_TYPE_HASH 1
#define INDEX_TYPE_BTREE 2

typedef struct {
    BstTree bst;
    HashTable hash;
    BTree btree;
} TrainIndex;

void train_index_init(TrainIndex *index);
void train_index_destroy(TrainIndex *index);
int train_index_build(TrainIndex *index, const RailsysState *state);
int train_index_build_type(TrainIndex *index, const RailsysState *state,
                           int type);
const char *train_index_find(const TrainIndex *index, int type,
                             const char *id);
const Train *train_index_query(const RailsysState *state,
                               const TrainIndex *index, int type,
                               const char *id);
int index_type_parse(const char *name);
const char *index_type_name(int type);
void train_index_rebuild(RailsysState *state);
int train_index_add_id(RailsysState *state, const char *id, int pos);
int train_index_lookup_pos(const RailsysState *state, const char *id);
const Train *train_index_lookup(const RailsysState *state,
                                const char *id);
Train *train_index_lookup_mut(RailsysState *state, const char *id);

// 核心运行时状态，由 main 或测试初始化，前端只通过服务层修改。
typedef struct RailsysState {
    SeqList trains;
    TrainIndex train_index;
    SeqList templates;
    StationList stations;
    HashTable station_index;
    CoachTypeList coach_types;
    FormationTemplateList formation_templates;
    RailLineList rail_lines;
    StationRoutePoolList station_routes;
    DailyPlanList daily_plan;
    RouteLibrary routes;
    PassengerList passengers;
    BookingList bookings;
    Group groups[MAX_GROUPS];
    int group_count;
    char current_date[DATE_TEXT];
    char today[DATE_TEXT];
} RailsysState;

// 统一错误文本；服务返回非 0 时由前端负责展示。
typedef struct {
    char message[RAILSYS_ERROR_SIZE];
} RailsysError;

// B 树索引持久化：保存/装载带表头的 4 阶 B 树文件。
int btree_save(const BTree *tree, const char *path, RailsysError *error);
int btree_load(BTree *tree, const char *path, RailsysError *error);

// 当前日期车次 + 路线库的持久化 B 树索引（data/state/btree_index.idx）。
const char *train_index_persistent_path(void);
int train_index_persist_btree(const RailsysState *state,
                              RailsysError *error);
int train_index_load_persistent_btree(BTree *tree, RailsysError *error);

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

// 日常计划 A/B 日：0=A 日（默认方向），1=B 日（同区间两列列车交换方向），
// 非法日期返回 -1。以 2026-12-30 为 A 日，相邻日期交替。
int date_plan_day(const char *date);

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

// 站点精确哈希索引：按站名或站点编号（S001...）查找；返回 state 内站点指针。
void station_index_build(RailsysState *state);
const Station *station_hash_find(const RailsysState *state,
                                 const char *station_name);
const Station *station_hash_find_by_id(const RailsysState *state,
                                       const char *station_id);

// 从 data/coach_types.csv 装载车厢类型。
int coach_types_load(CoachTypeList *types, RailsysError *error);

// 按类型编号查找，找不到返回 nullptr。
const CoachType *coach_type_find(const CoachTypeList *types,
                                 const char *type_id);

// 装载铁路线路表；文件不存在时为空。
int load_rail_lines(const char *path, RailLineList *out, RailsysError *error);

// 判断站点能否作为车次始发/终到站（特等、一等或线路末端站）。
int rail_station_allowed_terminal(const RailsysState *state,
                                  const char *station);

// 装载站点+字头路线池文件。
int load_station_routes(const char *path, StationRoutePoolList *out,
                        RailsysError *error);

// 取该站点该字头的下一个轮换终点，并推进轮换计数。
int station_route_take(StationRoutePoolList *pools, const char *station,
                       char prefix, char *out, size_t size);

// 保存/装载轮换计数。
int rotation_save(const StationRoutePoolList *pools, RailsysError *error);
int rotation_load(StationRoutePoolList *pools, RailsysError *error);

// 装载路线库 data/routes.csv。
int load_routes(const char *path, RouteLibrary *out, RailsysError *error);

// 保存路线库到 data/routes.csv。
int routes_save(const RailsysState *state, RailsysError *error);

// 装载每日列车计划。
int load_daily_plan(const char *path, DailyPlanList *out,
                    RailsysError *error);

// 按给定经停站序列为车次生成到发时刻，成功返回 0。
int route_plan_explicit(const RailsysState *state, Train *train,
                        const char *const *stops, int stop_count,
                        RailsysError *error);

// 当日期尚无车次时，按每日计划自动开行并生成编组。
int service_ensure_daily_trains(RailsysState *state, RailsysError *error);

// 按最短路为车次生成经停站与到发时刻，成功返回 0。
int route_plan_train(const RailsysState *state, Train *train,
                     RailsysError *error);

// 保存/装载指定日期的车次经停路线。
int route_state_save(const RailsysState *state, RailsysError *error);
int route_state_load(RailsysState *state, const char *date,
                     RailsysError *error);

// 装载/保存指定日期的区间座席占用记录。
int booking_state_load(BookingList *bookings, const char *date,
                       RailsysError *error);
int booking_state_save(const BookingList *bookings, const char *date,
                       RailsysError *error);

// 移除某座席的全部区间占用记录。
void booking_release_seat(BookingList *bookings, const char *train_id,
                          const char *coach_id, const char *seat_id);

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

// 计算列车当前站与运行状态：0 未发车，1 运行中，2 已到达。
// 运行时当前站为上一个经过站，到达后为终点站。
int service_train_live_status(const RailsysState *state,
                              const Train *train, char out_station[32]);

// 保存列车模板库到 data/trains.csv。
int train_templates_save(const RailsysState *state, RailsysError *error);

// 新增/删除列车模板（列车页“创建列车”）。
int service_template_add(RailsysState *state, const char *id,
                         const char *current_station, RailsysError *error);
int service_template_del(RailsysState *state, const char *id,
                         RailsysError *error);

// 日常计划 A/B 日调度辅助：
// 查询模板在某日期的实际当前站（A 日为模板当前站，B 日为反向行程出发站；
// 非每日计划模板保持模板当前站），成功返回 0。
int daily_template_station(const RailsysState *state, const char *train_id,
                           const char *date, char out_station[32]);
// 查询某条每日计划路线（下标 plan_index）在指定日期应由哪列基础列车执行，
// A 日为 plan.id，B 日为同区间对向计划路线的列车编号；成功返回 0。
int daily_plan_expected_train(const RailsysState *state, int plan_index,
                              const char *date, char out_id[16]);

// 选择一条每日路线，由指定列车运行并在当天创建车次。
int service_create_train_on_route(RailsysState *state,
                                  const char *train_id, int route_index,
                                  const char *depart, RailsysError *error);

// 选择路线库中的路线（每日或自定义），由指定列车运行并创建当天车次。
int service_create_train_on_route_def(RailsysState *state,
                                      const char *train_id,
                                      const char *route_id,
                                      const char *depart,
                                      RailsysError *error);

// 新建自定义路线（非每日计划，初始为空路线，未添加列车）。
int service_route_add(RailsysState *state, const char *name,
                      const char *from, const char *to,
                      const char *depart, RailsysError *error);

// 删除自定义路线（每日计划路线不可删除）。
int service_route_delete(RailsysState *state, const char *route_id,
                         RailsysError *error);

// 一键开行每日计划路线：逐条路线选择位于出发站的可用列车，
// 优先匹配路线默认编号列车，其次同字头 / 任意空闲列车；
// 已开行路线计入 skipped，缺少可用列车的路线计入 missing。
int service_create_all_trains(RailsysState *state, int *created,
                              int *skipped, int *missing,
                              RailsysError *error);

// 修改某天某趟行程：使用现有列车替换执行列车、可更换路线与出发时间。
int service_train_trip_update(RailsysState *state, const char *old_id,
                              const char *new_train_id,
                              const char *route_id_or_empty,
                              const char *depart, RailsysError *error);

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

// 校验身份证号码格式，错误时写入 error。
int passenger_validate_id(const char *id_number, RailsysError *error);

// 校验手机号码格式，错误时写入 error。
int passenger_validate_phone(const char *phone, RailsysError *error);

// 校验电子邮箱格式，错误时写入 error。
int passenger_validate_email(const char *email, RailsysError *error);

// 购票：为乘客分配一个空座并记录乘客信息。
int service_passenger_purchase(RailsysState *state, const char *train_id,
                               const char *type_id, const char *from,
                               const char *to, const char *name,
                               const char *id_number, const char *phone,
                               const char *email, char *out_coach,
                               size_t coach_size, char *out_seat,
                               size_t seat_size, RailsysError *error);

// 查询指定座席在指定区间是否可售（空闲或已有不重叠区间记录）。
int service_seat_available_for_segment(const RailsysState *state,
                                       const Train *train,
                                       const Coach *coach,
                                       const char *seat_id,
                                       const char *from, const char *to);

// 购票：按区间为乘客分配指定车厢与座位并出票。
int service_passenger_purchase_seat(
    RailsysState *state, const char *train_id, const char *type_id,
    const char *from, const char *to, const char *name,
    const char *id_number, const char *phone, const char *email,
    const char *coach_id, const char *seat_id, char *out_coach,
    size_t coach_size, char *out_seat, size_t seat_size,
    RailsysError *error);

// 清空指定车厢在当前日期的全部座席占用。
int service_seat_clear_coach(RailsysState *state, const char *train_id,
                             const char *coach_id, int *cleared,
                             RailsysError *error);

// 释放指定车厢中的座席并保存状态，成功返回 0。
int service_seat_free(RailsysState *state, const char *train_id,
                      const char *coach_id, const char *seat_id,
                      RailsysError *error);

// 处理 train reassign 子命令。
int cmd_train_reassign(RailsysState *state, int argc, char **argv);

// 处理 train seed 与 train route 子命令。
int cmd_train_seed(RailsysState *state, int argc, char **argv);
int cmd_train_route(RailsysState *state, int argc, char **argv);

// 查询直达/中转方案：sort_mode 0 到达最早 1 总历时最短 2 等待最短 3 出发最早。
int service_find_transfer_plans(const RailsysState *state,
                                const char *from, const char *to,
                                int sort_mode, TransferPlan *out,
                                int max_out, int *count,
                                RailsysError *error);

// 处理 ticket transfer 子命令。
int cmd_ticket_transfer(RailsysState *state, int argc, char **argv);

// 处理 ticket buy 子命令。
int cmd_ticket_buy(RailsysState *state, int argc, char **argv);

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

// 处理 search station 子命令：用 KMP 在站名中搜索关键词。
int cmd_search_station(RailsysState *state, int argc, char **argv);

// 处理 search train 子命令：用 KMP 搜索车次关键词。
int cmd_search_train(RailsysState *state, int argc, char **argv);

// 处理 station query 子命令：用哈希表按站点编号/站名精确查找。
int cmd_station_query(RailsysState *state, int argc, char **argv);

// 处理 index query 子命令：按 bst/hash/btree 查询当前日期车次。
int cmd_index_query(RailsysState *state, int argc, char **argv);

// 处理 index range 子命令：用 BST 范围查询车次编号。
int cmd_index_range(RailsysState *state, int argc, char **argv);

// 处理 index bench 子命令：对同一批车次测试三种索引构建与查询。
int cmd_index_bench(RailsysState *state, int argc, char **argv);

// 运行交互式终端界面，正常退出返回 0。
int run_tui(RailsysState *state);

#endif