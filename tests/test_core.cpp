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
                "id,from,to,depart,arrive,seats\n"
                "G1,杭州西,湖州南浔,09:00,09:31,900\n") < 0) {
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
    CHECK(group_create_train(state.groups, &state.group_count,
                             "G1", 10) == 0);
    CHECK(state.group_count == 1);
    group = group_find(state.groups, state.group_count, "G1");
    CHECK(group != nullptr);
    CHECK(group != nullptr && strcmp(group->head->id, "C1") == 0);
    CHECK(group != nullptr && group->head->seats.capacity == 10);
    CHECK(group_add_coach(state.groups, &state.group_count,
                          "G1", "C2", 20) == 0);
    coach = group_find_coach(group, "C2");
    CHECK(coach != nullptr);
    CHECK(coach != nullptr && coach->seats.capacity == 20);

    for (i = 0; i < 10; ++i) {
        CHECK(seat_alloc(&group->head->seats, id) == 0);
    }
    CHECK(seat_alloc(&group->head->seats, id) == -1);
    CHECK(count_used_seats(&group->head->seats) == 10);
    CHECK(seat_free(&group->head->seats, "S05") == 0);
    CHECK(count_used_seats(&group->head->seats) == 9);
    CHECK(seat_alloc(&group->head->seats, id) == 0);
    CHECK(strcmp(id, "S05") == 0);

    CHECK(seat_alloc(&coach->seats, id) == 0);
    CHECK(strcmp(id, "S01") == 0);

    CHECK(group_del_coach(state.groups, &state.group_count,
                          "G1", "C1") == 0);
    CHECK(state.group_count == 1);
    CHECK(strcmp(state.groups[0].head->id, "C2") == 0);
    CHECK(group_del_coach(state.groups, &state.group_count,
                          "G1", "C2") == 0);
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

    railsys_state_init(&first);
    CHECK(railsys_state_load_date(&first, today, &error) == 0);
    CHECK(first.trains.length == 1);
    service_train_seat_stats(&first, "G1", &stats);
    CHECK(stats.total == 0);
    CHECK(stats.occupied == 0);
    CHECK(stats.free == 0);

    memset(&train, 0, sizeof(train));
    strcpy(train.id, "G9");
    strcpy(train.from, "天津");
    strcpy(train.to, "北京");
    strcpy(train.depart, "09:00");
    strcpy(train.arrive, "10:00");
    train.seats = 800;
    CHECK(service_train_add(&first, &train, &error) == 0);
    CHECK(first.trains.length == 2);

    CHECK(service_group_create(&first, "G1", 10, &error) == 0);
    CHECK(service_group_add_coach(&first, "G1", "C2", 20,
                                  &error) == 0);
    CHECK(service_seat_alloc(&first, "G1", "C1", 3, ids, SEAT_TOTAL,
                             &allocated, &error) == 0);
    CHECK(allocated == 3);
    CHECK(service_seat_free(&first, "G1", "C1", "S02", &error) == 0);
    service_train_seat_stats(&first, "G1", &stats);
    CHECK(stats.total == 30);
    CHECK(stats.occupied == 2);
    CHECK(stats.free == 28);

    railsys_state_init(&second);
    CHECK(railsys_state_load_date(&second, today, &error) == 0);
    CHECK(second.trains.length == 2);
    CHECK(second.group_count == 1);
    group = group_find(second.groups, second.group_count, "G1");
    CHECK(group != nullptr);
    CHECK(group != nullptr && group_find_coach(group, "C1") != nullptr);
    CHECK(group != nullptr && group_find_coach(group, "C2") != nullptr);
    CHECK(group != nullptr &&
          group_find_coach(group, "C1")->seats.capacity == 10);
    CHECK(group != nullptr &&
          group_find_coach(group, "C2")->seats.capacity == 20);
    CHECK(group != nullptr &&
          count_used_seats(&group_find_coach(group, "C1")->seats) == 2);
    service_train_seat_stats(&second, "G1", &stats);
    CHECK(stats.total == 30);
    CHECK(stats.occupied == 2);
    CHECK(stats.free == 28);

    CHECK(railsys_state_switch_date(&second, tomorrow, &error) == 0);
    CHECK(second.trains.length == 1);
    CHECK(second.group_count == 1);
    group = group_find(second.groups, second.group_count, "G1");
    CHECK(group != nullptr &&
          count_used_seats(&group_find_coach(group, "C1")->seats) == 0);
    CHECK(service_seat_alloc(&second, "G1", "C1", 2, ids, SEAT_TOTAL,
                             &allocated, &error) == 0);
    CHECK(allocated == 2);
    service_train_seat_stats(&second, "G1", &stats);
    CHECK(stats.total == 30);
    CHECK(stats.occupied == 2);
    CHECK(stats.free == 28);

    CHECK(railsys_state_switch_date(&second, yesterday, &error) == 0);
    CHECK(service_train_add(&second, &train, &error) == -1);
    CHECK(strstr(error.message, "read-only") != nullptr);
    CHECK(service_seat_alloc(&second, "G1", "C1", 1, ids, SEAT_TOTAL,
                             &allocated, &error) == -1);
    CHECK(strstr(error.message, "read-only") != nullptr);

    CHECK(railsys_state_switch_date(&second, today, &error) == 0);
    CHECK(second.trains.length == 2);
    group = group_find(second.groups, second.group_count, "G1");
    CHECK(group != nullptr &&
          count_used_seats(&group_find_coach(group, "C1")->seats) == 2);

    snprintf(path, sizeof(path), "data/state/trains/%s.csv", old_date);
    file = fopen(path, "w");
    CHECK(file != nullptr);
    if (file != nullptr) {
        fputs("id,from,to,depart,arrive,seats\n", file);
        fclose(file);
    }
    snprintf(path, sizeof(path), "data/state/trains/%s.csv", edge_date);
    file = fopen(path, "w");
    CHECK(file != nullptr);
    if (file != nullptr) {
        fputs("id,from,to,depart,arrive,seats\n", file);
        fclose(file);
    }
    CHECK(railsys_state_switch_date(&second, today, &error) == 0);
    snprintf(path, sizeof(path), "data/state/trains/%s.csv", old_date);
    CHECK(access(path, F_OK) != 0);
    snprintf(path, sizeof(path), "data/state/trains/%s.csv", edge_date);
    CHECK(access(path, F_OK) == 0);

    CHECK(service_group_create(&second, "G1", 61, &error) == -1);
    CHECK(error.message[0] != '\0');
    CHECK(service_seat_alloc(&second, "NO", "C1", 1, ids, SEAT_TOTAL,
                             &allocated, &error) == -1);
    CHECK(error.message[0] != '\0');
    CHECK(service_group_del_coach(&second, "G1", "C2", &error) == 0);
    CHECK(second.group_count == 1);
    CHECK(service_group_del_coach(&second, "G1", "C1", &error) == 0);
    CHECK(second.group_count == 0);
    service_train_seat_stats(&second, "G1", &stats);
    CHECK(stats.total == 0);
    CHECK(stats.occupied == 0);
    CHECK(stats.free == 0);
    CHECK(service_train_del(&second, "G9", &error) == 0);
    CHECK(second.trains.length == 1);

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
        write_seed_file() != 0) {
        cleanup_temp(original_cwd, template_path);
        return 1;
    }

    test_date_utils();
    test_seqlist();
    test_groups_and_seats();
    test_services_and_persistence();

    cleanup_temp(original_cwd, template_path);

    printf("checks: %d, failures: %d\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}