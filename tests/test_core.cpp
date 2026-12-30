// tests/test_core.cpp - 核心数据结构、服务层与状态持久化测试

#include "railsys.hpp"

#include <cerrno>
#include <climits>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <limits.h>
#include <sys/stat.h>
#include <unistd.h>

#ifndef PATH_MAX
#define PATH_MAX 4096
#endif

static int g_checks = 0;
static int g_failures = 0;

// 记录一条测试断言结果。
static void check_impl(int condition, const char *expression,
                       const char *file, int line)
{
    ++g_checks;
    if (condition == 0) {
        ++g_failures;
        fprintf(stderr, "FAIL %s:%d: %s\n", file, line, expression);
    }
}

#define CHECK(condition) \
    check_impl((condition) != 0, #condition, __FILE__, __LINE__)

// 创建目录，已存在视为成功。
static int ensure_dir(const char *path)
{
    if (mkdir(path, 0755) == 0 || errno == EEXIST) {
        return 0;
    }
    fprintf(stderr, "cannot create directory: %s\n", path);
    return -1;
}

// 写入测试用的最小车次种子文件。
static int write_seed_file(void)
{
    FILE *file = fopen("data/trains.csv", "w");

    if (file == nullptr) {
        fprintf(stderr, "cannot write test seed\n");
        return -1;
    }
    if (fprintf(file,
                "id,current_station\n"
                "G1,杭州西\n") < 0) {
        fclose(file);
        return -1;
    }
    return fclose(file) == 0 ? 0 : -1;
}

// 写入测试用的最小站点文件。
static int write_station_file(void)
{
    FILE *file = fopen("data/stations.csv", "w");

    if (file == nullptr) {
        fprintf(stderr, "cannot write test stations\n");
        return -1;
    }
    if (fprintf(file,
                "city,station\n"
                "杭州,杭州西\n"
                "湖州,湖州南浔\n"
                "天津,天津\n"
                "北京,北京\n") < 0) {
        fclose(file);
        return -1;
    }
    return fclose(file) == 0 ? 0 : -1;
}

// 写入测试用的最小车厢类型文件。
static int write_coach_type_file(void)
{
    FILE *file = fopen("data/coach_types.csv", "w");

    if (file == nullptr) {
        fprintf(stderr, "cannot write test coach types\n");
        return -1;
    }
    if (fprintf(file,
                "type_id,type_name,class,sleeper,"
                "seats_per_row_min,seats_per_row_max,rows,"
                "row_parity,capacity,aisle_after,row_separator\n"
                "second_seat,二等座车,second,0,5,5,12,all,60,3,0\n") < 0) {
        fclose(file);
        return -1;
    }
    return fclose(file) == 0 ? 0 : -1;
}

// 写入测试用的编组模板文件。
static int write_formation_template_file(void)
{
    FILE *file = fopen("data/formation_templates.csv", "w");

    if (file == nullptr) {
        fprintf(stderr, "cannot write test templates\n");
        return -1;
    }
    if (fprintf(file,
                "template_id,template_name,types\n"
                "tiny,测试短编组,second_seat|second_seat\n") < 0) {
        fclose(file);
        return -1;
    }
    return fclose(file) == 0 ? 0 : -1;
}

// 统计座席池中的已占用数量。
static int count_used_seats(const SeatPool *pool)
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

// 测试日期校验、加减和运行窗口。
static void test_date_utils(void)
{
    char today[DATE_TEXT];
    char other[DATE_TEXT];
    char first[DATE_TEXT];
    char last[DATE_TEXT];

    CHECK(date_is_valid("2024-02-29"));
    CHECK(!date_is_valid("2023-02-29"));
    CHECK(!date_is_valid("2026-04-31"));
    CHECK(!date_is_valid("2026-13-01"));
    CHECK(!date_is_valid("2026-2-01"));
    CHECK(!date_is_valid("2026-02-1"));
    CHECK(!date_is_valid(nullptr));
    CHECK(date_add_days("2024-02-28", 1, other) == 0);
    CHECK(strcmp(other, "2024-02-29") == 0);
    CHECK(date_add_days("2024-02-29", 1, other) == 0);
    CHECK(strcmp(other, "2024-03-01") == 0);
    CHECK(date_add_days("2024-12-31", 1, other) == 0);
    CHECK(strcmp(other, "2025-01-01") == 0);
    CHECK(date_add_days("2024-03-01", -1, other) == 0);
    CHECK(strcmp(other, "2024-02-29") == 0);
    CHECK(date_today(today) == 0);
    CHECK(date_is_valid(today));
    CHECK(date_add_days(today, -7, first) == 0);
    CHECK(date_add_days(today, 15, last) == 0);
    CHECK(date_can_view(today, today));
    CHECK(date_can_view(first, today));
    CHECK(date_can_view(last, today));
    CHECK(date_can_edit(today, today));
    CHECK(date_add_days(today, -1, other) == 0);
    CHECK(!date_can_edit(other, today));
    CHECK(date_can_edit(last, today));
    CHECK(date_add_days(today, -8, other) == 0);
    CHECK(!date_can_view(other, today));
    CHECK(date_add_days(today, 16, other) == 0);
    CHECK(!date_can_view(other, today));
}

// 测试顺序表基本操作。
static void test_seqlist(void)
{
    SeqList list;
    Train train;
    int i;

    seqlist_init(&list);
    CHECK(list.length == 0);
    memset(&train, 0, sizeof(train));
    strcpy(train.id, "A");
    CHECK(seqlist_add(&list, &train) == 0);
    strcpy(train.id, "B");
    CHECK(seqlist_add(&list, &train) == 0);
    strcpy(train.id, "C");
    CHECK(seqlist_add(&list, &train) == 0);
    CHECK(list.length == 3);
    CHECK(seqlist_find_by_id(&list, "B") == &list.data[1]);
    CHECK(seqlist_del_by_id(&list, "B") == 0);
    CHECK(list.length == 2);
    CHECK(strcmp(list.data[1].id, "C") == 0);
    CHECK(seqlist_find_by_id(&list, "B") == nullptr);
    CHECK(seqlist_del_by_id(&list, "Z") == -1);

    for (i = 0; i < MAX_TRAINS; ++i) {
        snprintf(train.id, sizeof(train.id), "T%d", i);
        seqlist_add(&list, &train);
    }
    CHECK(list.length == MAX_TRAINS);
}

// 测试 KMP：中文关键词、重叠匹配、空串与空指针边界。
static void test_kmp(void)
{
    CHECK(kmp_search("北京南站", "北京") == 0);
    CHECK(kmp_search("上海虹桥北京南", "北京") ==
          (int)strlen("上海虹桥"));
    CHECK(kmp_search("上海虹桥北京南", "虹桥") ==
          (int)strlen("上海"));
    CHECK(kmp_search("上海虹桥北京南", "南") ==
          (int)strlen("上海虹桥北京"));
    CHECK(kmp_search("abcabcabd", "abcabd") == 3);
    CHECK(kmp_search("aaaaab", "aaab") == 2);
    CHECK(kmp_search("abc", "abc") == 0);
    CHECK(kmp_search("abc", "bc") == 1);
    CHECK(kmp_search("abc", "c") == 2);
    CHECK(kmp_search("abc", "abcd") == -1);
    CHECK(kmp_search("abc", "d") == -1);
    CHECK(kmp_search("", "a") == -1);
    CHECK(kmp_search("abc", "") == 0);
    CHECK(kmp_search("", "") == 0);
    CHECK(kmp_search("北京", "上海") == -1);
    CHECK(kmp_search(nullptr, "a") == -1);
    CHECK(kmp_search("a", nullptr) == -1);
}

// 测试普通 BST：命中、未命中、重复、非法参数与销毁。
static void test_bst(void)
{
    BstTree tree;
    char id[16];
    int i;
    int ok = 1;

    bst_init(&tree);
    CHECK(tree.root == nullptr);
    CHECK(bst_find(&tree, "G1001") == nullptr);
    CHECK(bst_insert(nullptr, "G1") == -1);
    CHECK(bst_insert(&tree, nullptr) == -1);
    CHECK(bst_insert(&tree, "") == -1);
    CHECK(bst_insert(&tree, "1234567890123456") == -1);
    CHECK(bst_insert(&tree, "G1001") == 1);
    CHECK(bst_insert(&tree, "G0500") == 1);
    CHECK(bst_insert(&tree, "G2000") == 1);
    CHECK(bst_insert(&tree, "G1500") == 1);
    CHECK(bst_insert(&tree, "G1001") == 0);
    CHECK(bst_find(&tree, "G1001") != nullptr &&
          strcmp(bst_find(&tree, "G1001"), "G1001") == 0);
    CHECK(bst_find(&tree, "G1500") != nullptr);
    CHECK(bst_find(&tree, "G9999") == nullptr);
    CHECK(bst_find(&tree, nullptr) == nullptr);
    for (i = 0; i < 50; ++i) {
        snprintf(id, sizeof(id), "K%04d", i);
        if (bst_insert(&tree, id) != 1) {
            ok = 0;
        }
    }
    CHECK(ok == 1);
    ok = 1;
    for (i = 0; i < 50; ++i) {
        const char *found;

        snprintf(id, sizeof(id), "K%04d", i);
        found = bst_find(&tree, id);
        if (found == nullptr || strcmp(found, id) != 0) {
            ok = 0;
        }
    }
    CHECK(ok == 1);
    CHECK(bst_find(&tree, "K9999") == nullptr);
    {
        char range_out[64][16];
        int n;

        n = bst_range_collect(&tree, "K0010", "K0020", range_out, 64);
        CHECK(n == 11);
        CHECK(strcmp(range_out[0], "K0010") == 0);
        CHECK(strcmp(range_out[10], "K0020") == 0);
        n = bst_range_collect(&tree, "K0045", nullptr, range_out, 64);
        CHECK(n == 5);
        CHECK(strcmp(range_out[4], "K0049") == 0);
        n = bst_range_collect(&tree, nullptr, "G1001", range_out, 64);
        CHECK(n == 2);
        CHECK(strcmp(range_out[0], "G0500") == 0);
        CHECK(strcmp(range_out[1], "G1001") == 0);
        n = bst_range_collect(&tree, nullptr, nullptr, range_out, 3);
        CHECK(n == 3);
        CHECK(strcmp(range_out[0], "G0500") == 0);
        CHECK(bst_range_collect(&tree, "K9999", "K0000", range_out,
                                64) == 0);
        CHECK(bst_range_collect(&tree, "K0010", "K0010", range_out,
                                64) == 1);
        CHECK(bst_range_collect(nullptr, "A", "Z", range_out, 64) == 0);
        CHECK(bst_range_collect(&tree, "A", "Z", nullptr, 64) == 0);
        CHECK(bst_range_collect(&tree, "A", "Z", range_out, 0) == 0);
    }
    bst_destroy(&tree);
    CHECK(tree.root == nullptr);
    CHECK(bst_find(&tree, "G1001") == nullptr);
    bst_destroy(&tree);
}

// 测试哈希表：自写哈希冲突处理、命中、未命中、重复、表满与销毁。
static void test_hash(void)
{
    HashTable table;
    char id[16];
    int i;
    int ok = 1;

    hash_table_init(&table);
    CHECK(hash_table_find(&table, "G0009") == nullptr);
    CHECK(hash_table_insert(nullptr, "G1") == -1);
    CHECK(hash_table_insert(&table, nullptr) == -1);
    CHECK(hash_table_insert(&table, "") == -1);
    CHECK(hash_table_insert(&table, "1234567890123456") == -1);
    CHECK(hash_table_find(&table, nullptr) == nullptr);
    CHECK(hash_table_find(nullptr, "G0009") == nullptr);

    /* G0009 与 G0100 在 FNV-1a mod 1024 下哈希到同一桶（49），验证冲突探测。 */
    CHECK(hash_table_insert(&table, "G0009") == 1);
    CHECK(hash_table_insert(&table, "G0100") == 1);
    CHECK(hash_table_insert(&table, "G0009") == 0);
    CHECK(hash_table_insert(&table, "G0100") == 0);
    CHECK(hash_table_find(&table, "G0009") != nullptr &&
          strcmp(hash_table_find(&table, "G0009"), "G0009") == 0);
    CHECK(hash_table_find(&table, "G0100") != nullptr &&
          strcmp(hash_table_find(&table, "G0100"), "G0100") == 0);
    CHECK(hash_table_find(&table, "G9999") == nullptr);
    CHECK(hash_table_insert_value(&table, "V0001", 42) == 1);
    CHECK(hash_table_find_value(&table, "V0001") == 42);
    CHECK(hash_table_insert_value(&table, "V0001", 7) == 0);
    CHECK(hash_table_find_value(&table, "V0001") == 42);
    CHECK(hash_table_insert_value(&table, "V0002", 0) == 1);
    CHECK(hash_table_find_value(&table, "V0002") == 0);
    CHECK(hash_table_find_value(&table, "V9999") == -1);
    CHECK(hash_table_find_value(nullptr, "V0001") == -1);
    CHECK(hash_table_insert_value(nullptr, "V0001", 1) == -1);

    for (i = 0; i < 300; ++i) {
        snprintf(id, sizeof(id), "H%04d", i);
        if (hash_table_insert(&table, id) != 1) {
            ok = 0;
        }
    }
    CHECK(ok == 1);
    ok = 1;
    for (i = 0; i < 300; ++i) {
        const char *found;

        snprintf(id, sizeof(id), "H%04d", i);
        found = hash_table_find(&table, id);
        if (found == nullptr || strcmp(found, id) != 0) {
            ok = 0;
        }
    }
    CHECK(ok == 1);
    CHECK(hash_table_find(&table, "H9999") == nullptr);
    hash_table_destroy(&table);
    CHECK(hash_table_find(&table, "G0009") == nullptr);

    /* 表满边界：插入 1024 个元素成功，第 1025 个返回 -1。 */
    hash_table_init(&table);
    ok = 1;
    for (i = 0; i < HASH_TABLE_CAPACITY; ++i) {
        snprintf(id, sizeof(id), "A%04d", i);
        if (hash_table_insert(&table, id) != 1) {
            ok = 0;
        }
    }
    CHECK(ok == 1);
    CHECK(table.count == HASH_TABLE_CAPACITY);
    CHECK(hash_table_insert(&table, "B0000") == -1);
    CHECK(hash_table_find(&table, "A0000") != nullptr);
    CHECK(hash_table_find(&table, "A1023") != nullptr);
    CHECK(hash_table_find(&table, "A1024") == nullptr);
    hash_table_destroy(&table);
    hash_table_destroy(&table);
    CHECK(table.count == 0);
}

// 测试 4 阶 B 树：插入分裂、多层查找命中、未命中、重复、边界与销毁。
static void test_btree(void)
{
    BTree tree;
    char id[16];
    int i;
    int ok = 1;

    btree_init(&tree);
    CHECK(tree.root == nullptr);
    CHECK(btree_find(&tree, "G1001") == nullptr);
    CHECK(btree_insert(nullptr, "G1") == -1);
    CHECK(btree_insert(&tree, nullptr) == -1);
    CHECK(btree_insert(&tree, "") == -1);
    CHECK(btree_insert(&tree, "1234567890123456") == -1);
    CHECK(btree_insert(&tree, "G1001") == 1);
    CHECK(btree_insert(&tree, "G1001") == 0);
    CHECK(btree_find(&tree, "G1001") != nullptr &&
          strcmp(btree_find(&tree, "G1001"), "G1001") == 0);
    CHECK(btree_find(&tree, "G9999") == nullptr);
    CHECK(btree_find(&tree, nullptr) == nullptr);

    /* 降序插入 60 个编号，触发多次节点分裂与树高增长。 */
    for (i = 0; i < 60; ++i) {
        snprintf(id, sizeof(id), "K%04d", 59 - i);
        if (btree_insert(&tree, id) != 1) {
            ok = 0;
        }
    }
    CHECK(ok == 1);
    ok = 1;
    for (i = 0; i < 60; ++i) {
        const char *found;

        snprintf(id, sizeof(id), "K%04d", i);
        found = btree_find(&tree, id);
        if (found == nullptr || strcmp(found, id) != 0) {
            ok = 0;
        }
    }
    CHECK(ok == 1);
    CHECK(btree_insert(&tree, "K0030") == 0);
    CHECK(btree_find(&tree, "K9999") == nullptr);
    CHECK(btree_insert(&tree, "123456789012345") == 1);
    CHECK(btree_find(&tree, "123456789012345") != nullptr);
    btree_destroy(&tree);
    CHECK(tree.root == nullptr);
    CHECK(btree_find(&tree, "K0000") == nullptr);
    btree_destroy(&tree);
}

// 测试 B 树持久化保存/装载与边界。
static void test_btree_persistence(void)
{
    BTree tree;
    BTree loaded;
    RailsysError error;
    char id[16];
    int i;

    btree_init(&tree);
    for (i = 0; i < 40; ++i) {
        snprintf(id, sizeof(id), "G%04d", 1200 - i * 3);
        CHECK(btree_insert(&tree, id) == 1);
    }
    CHECK(btree_count_keys(&tree) == 40);
    CHECK(btree_save(&tree, "btree_test.idx", &error) == 0);
    btree_init(&loaded);
    CHECK(btree_load(&loaded, "btree_test.idx", &error) == 0);
    CHECK(btree_count_keys(&loaded) == 40);
    CHECK(btree_find(&loaded, "G1200") != nullptr);
    CHECK(btree_find(&loaded, "G1200") != nullptr &&
          strcmp(btree_find(&loaded, "G1200"), "G1200") == 0);
    CHECK(btree_find(&loaded, "G1083") != nullptr);
    CHECK(btree_find(&loaded, "G9999") == nullptr);
    btree_destroy(&tree);
    btree_destroy(&loaded);

    btree_init(&tree);
    CHECK(btree_count_keys(&tree) == 0);
    CHECK(btree_save(&tree, "btree_empty.idx", &error) == 0);
    CHECK(btree_load(&loaded, "btree_empty.idx", &error) == 0);
    CHECK(loaded.root == nullptr);
    btree_destroy(&tree);
    btree_destroy(&loaded);

    btree_init(&tree);
    CHECK(btree_save(nullptr, "btree_bad.idx", &error) == -1);
    CHECK(btree_load(&tree, "no_such_btree.idx", &error) == -1);
    CHECK(error.message[0] != '\0');
    btree_destroy(&tree);
}

// 测试日常计划 A/B 日交替：两列列车交换区间双向路线与有效当前站。
static void test_daily_plan_helpers(void)
{
    RailsysState state;
    Train t;
    DailyPlanService plan;
    char out_id[16];
    char out_station[32];

    railsys_state_init(&state);

    memset(&t, 0, sizeof(t));
    snprintf(t.id, sizeof(t.id), "%s", "G1001");
    snprintf(t.current_station, sizeof(t.current_station), "%s", "北京南");
    CHECK(seqlist_add(&state.templates, &t) == 0);
    memset(&t, 0, sizeof(t));
    snprintf(t.id, sizeof(t.id), "%s", "G1002");
    snprintf(t.current_station, sizeof(t.current_station), "%s", "上海虹桥");
    CHECK(seqlist_add(&state.templates, &t) == 0);
    memset(&t, 0, sizeof(t));
    snprintf(t.id, sizeof(t.id), "%s", "G9501");
    snprintf(t.current_station, sizeof(t.current_station), "%s", "北京南");
    CHECK(seqlist_add(&state.templates, &t) == 0);

    memset(&plan, 0, sizeof(plan));
    snprintf(plan.id, sizeof(plan.id), "%s", "G1001");
    snprintf(plan.from, sizeof(plan.from), "%s", "北京南");
    snprintf(plan.to, sizeof(plan.to), "%s", "上海虹桥");
    snprintf(plan.depart, sizeof(plan.depart), "%s", "06:00");
    plan.stop_count = 2;
    snprintf(plan.stops[0], sizeof(plan.stops[0]), "%s", "北京南");
    snprintf(plan.stops[1], sizeof(plan.stops[1]), "%s", "上海虹桥");
    state.daily_plan.data[0] = plan;
    memset(&plan, 0, sizeof(plan));
    snprintf(plan.id, sizeof(plan.id), "%s", "G1002");
    snprintf(plan.from, sizeof(plan.from), "%s", "上海虹桥");
    snprintf(plan.to, sizeof(plan.to), "%s", "北京南");
    snprintf(plan.depart, sizeof(plan.depart), "%s", "06:17");
    plan.stop_count = 2;
    snprintf(plan.stops[0], sizeof(plan.stops[0]), "%s", "上海虹桥");
    snprintf(plan.stops[1], sizeof(plan.stops[1]), "%s", "北京南");
    state.daily_plan.data[1] = plan;
    state.daily_plan.length = 2;

    /* A 日：默认方向 */
    CHECK(daily_plan_expected_train(&state, 0, "2026-12-30", out_id) == 0);
    CHECK(strcmp(out_id, "G1001") == 0);
    CHECK(daily_plan_expected_train(&state, 1, "2026-12-30", out_id) == 0);
    CHECK(strcmp(out_id, "G1002") == 0);
    CHECK(daily_template_station(&state, "G1001", "2026-12-30",
                                 out_station) == 0);
    CHECK(strcmp(out_station, "北京南") == 0);
    CHECK(daily_template_station(&state, "G1002", "2026-12-30",
                                 out_station) == 0);
    CHECK(strcmp(out_station, "上海虹桥") == 0);

    /* B 日：两列列车交换方向，当前站也交换 */
    CHECK(daily_plan_expected_train(&state, 0, "2026-12-31", out_id) == 0);
    CHECK(strcmp(out_id, "G1002") == 0);
    CHECK(daily_plan_expected_train(&state, 1, "2026-12-31", out_id) == 0);
    CHECK(strcmp(out_id, "G1001") == 0);
    CHECK(daily_template_station(&state, "G1001", "2026-12-31",
                                 out_station) == 0);
    CHECK(strcmp(out_station, "上海虹桥") == 0);
    CHECK(daily_template_station(&state, "G1002", "2026-12-31",
                                 out_station) == 0);
    CHECK(strcmp(out_station, "北京南") == 0);

    /* 非日常计划模板保持自身当前站 */
    CHECK(daily_template_station(&state, "G9501", "2026-12-31",
                                 out_station) == 0);
    CHECK(strcmp(out_station, "北京南") == 0);
    CHECK(daily_plan_expected_train(&state, 9, "2026-12-31",
                                    out_id) == -1);
    CHECK(daily_template_station(&state, "NOPE", "2026-12-31",
                                 out_station) == -1);

    railsys_state_destroy(&state);
}

// 测试统一索引封装的类型解析与基础容器初始化/销毁。
static void test_index_wrapper(void)
{
    TrainIndex index;
    HashTable table;

    CHECK(index_type_parse("bst") == INDEX_TYPE_BST);
    CHECK(index_type_parse("hash") == INDEX_TYPE_HASH);
    CHECK(index_type_parse("btree") == INDEX_TYPE_BTREE);
    CHECK(index_type_parse("unknown") == -1);
    CHECK(index_type_parse(nullptr) == -1);
    CHECK(strcmp(index_type_name(INDEX_TYPE_BST), "bst") == 0);
    CHECK(strcmp(index_type_name(INDEX_TYPE_HASH), "hash") == 0);
    CHECK(strcmp(index_type_name(INDEX_TYPE_BTREE), "btree") == 0);
    {
        char sid[8];

        station_id_format(0, sid);
        CHECK(strcmp(sid, "S001") == 0);
        station_id_format(202, sid);
        CHECK(strcmp(sid, "S203") == 0);
    }
    train_index_init(&index);
    CHECK(index.bst.root == nullptr);
    CHECK(index.btree.root == nullptr);
    hash_table_init(&table);
    table.count = 0;
    train_index_destroy(&index);
    CHECK(index.bst.root == nullptr);
    CHECK(index.btree.root == nullptr);
    train_index_destroy(&index);
    hash_table_destroy(&table);
}

// 测试编组单链表和每节车厢的座席池。
static void test_groups_and_seats(void)
{
    RailsysState state;
    Group *group;
    Coach *coach;
    char id[8];
    int i;

    railsys_state_init(&state);
    CHECK(state.group_count == 0);
    {
        CoachTypeList types;
        CoachType type;

        memset(&types, 0, sizeof(types));
        memset(&type, 0, sizeof(type));
        strcpy(type.id, "second_seat");
        strcpy(type.name, "二等座车");
        type.columns = 5;
        type.rows = 12;
        type.capacity = 60;
        types.data[0] = type;
        types.length = 1;
        CHECK(group_create_train(state.groups, &state.group_count,
                                 "G1", "second_seat", &types) == 0);
        CHECK(state.group_count == 1);
        group = group_find(state.groups, state.group_count, "G1");
        CHECK(group != nullptr);
        CHECK(group != nullptr && strcmp(group->head->id, "1号车") == 0);
        CHECK(group != nullptr && group->head->seats.capacity == 60);
        CHECK(group_add_coach(state.groups, &state.group_count,
                              "G1", "2号车", "second_seat",
                              &types) == 0);
    }
    coach = group_find_coach(group, "2号车");
    CHECK(coach != nullptr);
    CHECK(coach != nullptr && coach->seats.capacity == 60);

    for (i = 0; i < 60; ++i) {
        CHECK(seat_alloc(&group->head->seats, id) == 0);
    }
    CHECK(seat_alloc(&group->head->seats, id) == -1);
    CHECK(count_used_seats(&group->head->seats) == 60);
    CHECK(seat_free(&group->head->seats, "1E") == 0);
    CHECK(count_used_seats(&group->head->seats) == 59);
    CHECK(seat_alloc(&group->head->seats, id) == 0);
    CHECK(strcmp(id, "1E") == 0);

    CHECK(seat_alloc(&coach->seats, id) == 0);
    CHECK(strcmp(id, "1A") == 0);

    {
        SeatPool full;

        seat_init_count(&full, 60);
        CHECK(full.capacity == 60);
        CHECK(strcmp(full.slots[0].id, "1A") == 0);
        CHECK(strcmp(full.slots[4].id, "1E") == 0);
        CHECK(strcmp(full.slots[5].id, "2A") == 0);
        CHECK(strcmp(full.slots[59].id, "12E") == 0);
    }
    {
        SeatPool business;

        seat_init_layout(&business, 3, 2, 5);
        CHECK(business.capacity == 5);
        CHECK(business.columns == 3);
        CHECK(business.rows == 2);
        CHECK(strcmp(business.slots[0].id, "1A") == 0);
        CHECK(strcmp(business.slots[2].id, "1C") == 0);
        CHECK(strcmp(business.slots[3].id, "2A") == 0);
        CHECK(strcmp(business.slots[4].id, "2B") == 0);
    }
    {
        SeatPool first;

        seat_init_layout(&first, 4, 13, 52);
        CHECK(first.slots[0].id[0] == '1' && first.slots[0].id[1] == 'A');
        CHECK(strcmp(first.slots[3].id, "1D") == 0);
        CHECK(strcmp(first.slots[4].id, "2A") == 0);
        CHECK(strcmp(first.slots[51].id, "13D") == 0);
    }
    {
        SeatPool second_sleeper;

        seat_init_layout(&second_sleeper, 3, 22, 66);
        CHECK(strcmp(second_sleeper.slots[2].id, "1C") == 0);
        CHECK(strcmp(second_sleeper.slots[3].id, "2A") == 0);
        CHECK(strcmp(second_sleeper.slots[65].id, "22C") == 0);
    }
    {
        SeatPool first_sleeper;

        seat_init_layout(&first_sleeper, 2, 16, 32);
        CHECK(strcmp(first_sleeper.slots[1].id, "1B") == 0);
        CHECK(strcmp(first_sleeper.slots[2].id, "2A") == 0);
        CHECK(strcmp(first_sleeper.slots[31].id, "16B") == 0);
    }

    CHECK(group_del_coach(state.groups, &state.group_count,
                          "G1", "1号车") == 0);
    CHECK(state.group_count == 1);
    CHECK(strcmp(state.groups[0].head->id, "2号车") == 0);
    CHECK(group_del_coach(state.groups, &state.group_count,
                          "G1", "2号车") == 0);
    CHECK(state.group_count == 0);
    CHECK(group_find(state.groups, state.group_count, "G1") == nullptr);
    railsys_state_destroy(&state);
}

// 在临时工作目录中测试服务层、日期隔离与跨进程状态保存。
static void test_services_and_persistence(void)
{
    RailsysState first;
    RailsysState second;
    RailsysError error;
    Train train;
    Group *group;
    TrainSeatStats stats;
    char ids[SEAT_TOTAL][8];
    char today[DATE_TEXT];
    char tomorrow[DATE_TEXT];
    char yesterday[DATE_TEXT];
    char old_date[DATE_TEXT];
    char edge_date[DATE_TEXT];
    char path[512];
    int allocated = 0;
    FILE *file;

    CHECK(date_today(today) == 0);
    CHECK(date_add_days(today, 1, tomorrow) == 0);
    CHECK(date_add_days(today, -1, yesterday) == 0);
    CHECK(date_add_days(today, -8, old_date) == 0);
    CHECK(date_add_days(today, -7, edge_date) == 0);
    CHECK(date_plan_day("2026-12-30") == 0);
    CHECK(date_plan_day("2026-12-31") == 1);
    CHECK(date_plan_day("2026-12-29") == 1);
    CHECK(date_plan_day("2027-01-01") == 0);
    CHECK(date_plan_day("2026-02-30") == -1);
    CHECK(date_plan_day(nullptr) == -1);

    railsys_state_init(&first);
    CHECK(railsys_state_load_date(&first, today, &error) == 0);
    CHECK(first.templates.length == 1);
    CHECK(first.formation_templates.length == 1);
    CHECK(strcmp(first.formation_templates.data[0].id, "tiny") == 0);
    CHECK(first.formation_templates.data[0].coach_count == 2);
    CHECK(first.stations.length == 4);
    CHECK(station_find(&first.stations, "杭州西") != nullptr);
    CHECK(station_find(&first.stations, "不存在") == nullptr);
    CHECK(station_hash_find(&first, "杭州西") != nullptr);
    CHECK(station_hash_find(&first, "不存在") == nullptr);
    CHECK(station_hash_find_by_id(&first, "S001") != nullptr);
    CHECK(station_hash_find_by_id(&first, "S001") != nullptr &&
          strcmp(station_hash_find_by_id(&first, "S001")->station,
                 "杭州西") == 0);
    CHECK(station_hash_find_by_id(&first, "S999") == nullptr);
    CHECK(access("data/state/btree_index.idx", F_OK) == 0);
    CHECK(strcmp(first.templates.data[0].current_station, "杭州西") == 0);
    CHECK(first.templates.data[0].from[0] == '\0');
    CHECK(first.trains.length == 0);
    CHECK(train_index_lookup(&first, "G1") == nullptr);
    CHECK(train_index_lookup_pos(&first, "G1") == -1);
    service_train_seat_stats(&first, "G1", &stats);
    CHECK(stats.total == 0);
    CHECK(stats.occupied == 0);
    CHECK(stats.free == 0);

    memset(&train, 0, sizeof(train));
    strcpy(train.id, first.templates.data[0].id);
    strcpy(train.current_station,
           first.templates.data[0].current_station);
    strcpy(train.from, "杭州西");
    strcpy(train.to, "湖州南浔");
    strcpy(train.depart, "09:00");
    strcpy(train.arrive, "09:00");
    CHECK(service_train_add(&first, &train, &error) == 0);
    CHECK(first.trains.length == 1);
    CHECK(train_index_lookup(&first, "G1") != nullptr);
    CHECK(strcmp(train_index_lookup(&first, "G1")->id, "G1") == 0);
    CHECK(train_index_lookup_mut(&first, "G1") ==
          train_index_lookup(&first, "G1"));
    CHECK(train_index_lookup_pos(&first, "G1") == 0);
    CHECK(train_index_lookup(&first, "NOPE") == nullptr);
    CHECK(service_train_add(&first, &train, &error) == -1);
    CHECK(strstr(error.message, "already exists") != nullptr);

    memset(&train, 0, sizeof(train));
    strcpy(train.id, "G9");
    strcpy(train.from, "天津");
    strcpy(train.to, "北京");
    strcpy(train.depart, "09:00");
    strcpy(train.arrive, "10:00");
    strcpy(train.current_station, "北京");
    CHECK(service_train_add(&first, &train, &error) == -1);
    CHECK(strstr(error.message, "must equal") != nullptr);
    strcpy(train.current_station, "天津");
    CHECK(service_train_add(&first, &train, &error) == 0);
    CHECK(first.trains.length == 2);
    CHECK(train_index_lookup(&first, "G9") != nullptr);
    CHECK(train_index_lookup_pos(&first, "G9") == 1);
    CHECK(train_index_lookup(&first, "G08") == nullptr);

    CHECK(service_group_create(&first, "G1", "second_seat", &error) == 0);
    CHECK(service_group_add_coach(&first, "G1", "2号车", "second_seat", &error) == 0);
    CHECK(service_seat_alloc(&first, "G1", "1号车", 3, ids, SEAT_TOTAL,
                             &allocated, &error) == 0);
    CHECK(allocated == 3);
    CHECK(service_seat_free(&first, "G1", "1号车", "1B", &error) == 0);
    service_train_seat_stats(&first, "G1", &stats);
    CHECK(stats.total == 120);
    CHECK(stats.occupied == 2);
    CHECK(stats.free == 118);

    railsys_state_init(&second);
    CHECK(railsys_state_load_date(&second, today, &error) == 0);
    CHECK(second.templates.length == 1);
    CHECK(second.trains.length == 2);
    CHECK(second.group_count == 1);
    group = group_find(second.groups, second.group_count, "G1");
    CHECK(group != nullptr);
    CHECK(group != nullptr && group_find_coach(group, "1号车") != nullptr);
    CHECK(group != nullptr && group_find_coach(group, "2号车") != nullptr);
    CHECK(group != nullptr &&
          group_find_coach(group, "1号车")->seats.capacity == 60);
    CHECK(group != nullptr &&
          group_find_coach(group, "2号车")->seats.capacity == 60);
    CHECK(group != nullptr &&
          count_used_seats(&group_find_coach(group, "1号车")->seats) == 2);
    service_train_seat_stats(&second, "G1", &stats);
    CHECK(stats.total == 120);
    CHECK(stats.occupied == 2);
    CHECK(stats.free == 118);

    CHECK(service_seat_alloc_selected(&second, "G1", "1号车", "2A",
                                      &error) == 0);
    CHECK(count_used_seats(&group_find_coach(group, "1号车")->seats) == 3);
    CHECK(service_seat_alloc_selected(&second, "G1", "1号车", "2A",
                                      &error) == -1);
    CHECK(service_seat_alloc_selected(&second, "G1", "1号车", "13A",
                                      &error) == -1);
    CHECK(service_seat_free(&second, "G1", "1号车", "2A", &error) == 0);
    CHECK(count_used_seats(&group_find_coach(group, "1号车")->seats) == 2);

    {
        int pax_before = second.passengers.length;
        char coach_out[16];
        char seat_out[8];

        CHECK(service_seat_available_for_segment(
                  &second, seqlist_find_by_id(&second.trains, "G1"),
                  group_find_coach(group, "2号车"), "1B", "杭州西",
                  "湖州南浔") == 1);
        CHECK(service_passenger_purchase_seat(
                  &second, "G1", "second_seat", "杭州西", "湖州南浔",
                  "测试乘客", "330100199001011234", "13800001234",
                  nullptr, "2号车", "1B", coach_out, sizeof(coach_out),
                  seat_out, sizeof(seat_out), &error) == 0);
        CHECK(strcmp(coach_out, "2号车") == 0);
        CHECK(strcmp(seat_out, "1B") == 0);
        CHECK(second.passengers.length == pax_before + 1);
        CHECK(service_passenger_purchase_seat(
                  &second, "G1", "second_seat", "杭州西", "湖州南浔",
                  "测试乘客2", "330100199001011235", "13800001235",
                  nullptr, "2号车", "1B", coach_out, sizeof(coach_out),
                  seat_out, sizeof(seat_out), &error) == -1);
        CHECK(strstr(error.message, "unavailable") != nullptr);
        CHECK(service_seat_available_for_segment(
                  &second, seqlist_find_by_id(&second.trains, "G1"),
                  group_find_coach(group, "2号车"), "1B", "杭州西",
                  "湖州南浔") == 0);
    }

    CHECK(railsys_state_switch_date(&second, tomorrow, &error) == 0);
    CHECK(second.templates.length == 1);
    CHECK(second.trains.length == 0);
    CHECK(train_index_lookup(&second, "G1") == nullptr);
    CHECK(second.group_count == 1);
    group = group_find(second.groups, second.group_count, "G1");
    CHECK(group != nullptr &&
          count_used_seats(&group_find_coach(group, "1号车")->seats) == 0);
    CHECK(service_seat_alloc(&second, "G1", "1号车", 2, ids, SEAT_TOTAL,
                             &allocated, &error) == -1);
    CHECK(strstr(error.message, "not created") != nullptr);
    memset(&train, 0, sizeof(train));
    strcpy(train.id, second.templates.data[0].id);
    strcpy(train.current_station,
           second.templates.data[0].current_station);
    strcpy(train.from, "杭州西");
    strcpy(train.to, "湖州南浔");
    strcpy(train.depart, "09:00");
    strcpy(train.arrive, "09:00");
    CHECK(service_train_add(&second, &train, &error) == 0);
    CHECK(train_index_lookup(&second, "G1") != nullptr);
    CHECK(service_seat_alloc(&second, "G1", "1号车", 2, ids, SEAT_TOTAL,
                             &allocated, &error) == 0);
    CHECK(allocated == 2);
    service_train_seat_stats(&second, "G1", &stats);
    CHECK(stats.total == 120);
    CHECK(stats.occupied == 2);
    CHECK(stats.free == 118);

    CHECK(railsys_state_switch_date(&second, yesterday, &error) == 0);
    CHECK(service_train_add(&second, &train, &error) == -1);
    CHECK(strstr(error.message, "read-only") != nullptr);
    CHECK(service_seat_alloc(&second, "G1", "1号车", 1, ids, SEAT_TOTAL,
                             &allocated, &error) == -1);
    CHECK(strstr(error.message, "read-only") != nullptr);
    CHECK(service_seat_alloc_selected(&second, "G1", "1号车", "1A",
                                      &error) == -1);
    CHECK(strstr(error.message, "read-only") != nullptr);

    CHECK(railsys_state_switch_date(&second, today, &error) == 0);
    CHECK(second.trains.length == 2);
    CHECK(train_index_lookup(&second, "G1") != nullptr);
    CHECK(train_index_lookup(&second, "G9") != nullptr);
    group = group_find(second.groups, second.group_count, "G1");
    CHECK(group != nullptr &&
          count_used_seats(&group_find_coach(group, "1号车")->seats) == 2);

    snprintf(path, sizeof(path), "data/state/trains/%s.csv", old_date);
    file = fopen(path, "w");
    CHECK(file != nullptr);
    if (file != nullptr) {
        fputs("id,from,to,depart,arrive\n", file);
        fclose(file);
    }
    snprintf(path, sizeof(path), "data/state/trains/%s.csv", edge_date);
    file = fopen(path, "w");
    CHECK(file != nullptr);
    if (file != nullptr) {
        fputs("id,from,to,depart,arrive\n", file);
        fclose(file);
    }
    CHECK(railsys_state_switch_date(&second, today, &error) == 0);
    snprintf(path, sizeof(path), "data/state/trains/%s.csv", old_date);
    CHECK(access(path, F_OK) != 0);
    snprintf(path, sizeof(path), "data/state/trains/%s.csv", edge_date);
    CHECK(access(path, F_OK) == 0);

    CHECK(service_group_create(&second, "G1", "second_seat", &error) == -1);
    CHECK(error.message[0] != '\0');
    CHECK(service_group_create(&second, "NO", "second_seat", &error) == 0);
    CHECK(service_group_del_coach(&second, "NO", "1号车", &error) == 0);
    CHECK(group_find(second.groups, second.group_count, "NO") == nullptr);
    CHECK(service_seat_alloc(&second, "NO", "1号车", 1, ids, SEAT_TOTAL,
                             &allocated, &error) == -1);
    CHECK(error.message[0] != '\0');
    CHECK(service_group_del_coach(&second, "G1", "2号车", &error) == 0);
    CHECK(second.group_count == 1);
    CHECK(service_group_del_coach(&second, "G1", "1号车", &error) == 0);
    CHECK(second.group_count == 0);
    service_train_seat_stats(&second, "G1", &stats);
    CHECK(stats.total == 0);
    CHECK(stats.occupied == 0);
    CHECK(stats.free == 0);
    CHECK(service_train_del(&second, "G9", &error) == 0);
    CHECK(second.trains.length == 1);
    CHECK(train_index_lookup(&second, "G9") == nullptr);
    CHECK(train_index_lookup(&second, "G1") != nullptr);
    CHECK(access("data/state/btree_index.idx", F_OK) == 0);
    {
        BTree persisted;
        RailsysError pindex_error;

        btree_init(&persisted);
        CHECK(train_index_load_persistent_btree(&persisted,
                                               &pindex_error) == 0);
        CHECK(btree_find(&persisted, "G1") != nullptr);
        CHECK(btree_find(&persisted, "NOPE") == nullptr);
        CHECK(btree_count_keys(&persisted) == 1);
        btree_destroy(&persisted);
    }

    railsys_state_destroy(&first);
    railsys_state_destroy(&second);
}

// 删除指定目录下的所有普通文件。
static void remove_files_in(const char *dir)
{
    DIR *directory = opendir(dir);
    struct dirent *entry;

    if (directory == nullptr) {
        return;
    }
    while ((entry = readdir(directory)) != nullptr) {
        char path[PATH_MAX];

        if (entry->d_name[0] == '.') {
            continue;
        }
        snprintf(path, sizeof(path), "%s/%s", dir, entry->d_name);
        remove(path);
    }
    closedir(directory);
}

// 清理临时目录中的测试数据。
static void cleanup_temp(const char *original_cwd, const char *root)
{
    remove_files_in("data/state/trains");
    remove_files_in("data/state/seats");
    remove_files_in("data/state/groups");
    remove("data/state/groups/groups.csv");
    remove("data/state/btree_index.idx");
    remove("btree_test.idx");
    remove("btree_empty.idx");
    remove("data/trains.state.csv");
    remove("data/trains.csv");
    rmdir("data/state/trains");
    rmdir("data/state/groups");
    rmdir("data/state/seats");
    rmdir("data/state");
    rmdir("data");
    if (chdir(original_cwd) == 0) {
        rmdir(root);
    }
}

int main(void)
{
    char original_cwd[PATH_MAX];
    char template_path[PATH_MAX];
    const char *suffix = "/tests/.tmpXXXXXX";
    size_t cwd_len;
    size_t suffix_len;

    if (getcwd(original_cwd, sizeof(original_cwd)) == nullptr) {
        fprintf(stderr, "cannot get working directory\n");
        return 1;
    }
    cwd_len = strlen(original_cwd);
    suffix_len = strlen(suffix);
    if (cwd_len + suffix_len + 1 > sizeof(template_path)) {
        fprintf(stderr, "working directory path is too long\n");
        return 1;
    }
    memcpy(template_path, original_cwd, cwd_len);
    memcpy(template_path + cwd_len, suffix, suffix_len + 1);
    if (mkdtemp(template_path) == nullptr) {
        fprintf(stderr, "cannot create test temp directory\n");
        return 1;
    }
    if (chdir(template_path) != 0) {
        fprintf(stderr, "cannot enter test temp directory\n");
        return 1;
    }
    if (ensure_dir("data") != 0 ||
        ensure_dir("data/state") != 0 ||
        ensure_dir("data/state/groups") != 0 ||
        ensure_dir("data/state/seats") != 0 ||
        write_seed_file() != 0 || write_station_file() != 0 ||
        write_coach_type_file() != 0 ||
        write_formation_template_file() != 0) {
        cleanup_temp(original_cwd, template_path);
        return 1;
    }

    test_date_utils();
    test_seqlist();
    test_kmp();
    test_bst();
    test_hash();
    test_btree();
    test_btree_persistence();
    test_daily_plan_helpers();
    test_index_wrapper();
    test_groups_and_seats();
    test_services_and_persistence();

    cleanup_temp(original_cwd, template_path);

    printf("checks: %d, failures: %d\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}