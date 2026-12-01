// src/slist.cpp - 使用单链表管理列车编组，并读写编组与座席快照

#include "railsys.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static const char kGroupStatePath[] = "data/state/groups/groups.csv";
static const char kSeatStatePath[] = "data/state/seats/seats.csv";

// 将车厢或车次编号安全复制到定长字段。
static void copy_id(char *dest, size_t size, const char *src)
{
    size_t len = strlen(src);

    if (len >= size) {
        len = size - 1;
    }
    memcpy(dest, src, len);
    dest[len] = '\0';
}

// 新建一节带独立座席池的车厢节点。
static Coach *make_coach(const char *coach_id, int seat_count)
{
    Coach *coach = new Coach;

    copy_id(coach->id, sizeof(coach->id), coach_id);
    seat_init_count(&coach->seats, seat_count);
    coach->next = nullptr;
    return coach;
}

// 统计一节车厢中已占用的座席数量。
static int coach_used_count(const Coach *coach)
{
    int count = 0;
    int i;

    for (i = 0; i < coach->seats.capacity; ++i) {
        if (coach->seats.slots[i].used != 0) {
            ++count;
        }
    }
    return count;
}

// 初始化所有编组并清零编组数量。
void group_init_all(Group *groups, int *n)
{
    int i;

    for (i = 0; i < MAX_GROUPS; ++i) {
        groups[i].train_id[0] = '\0';
        groups[i].head = nullptr;
        groups[i].tail = nullptr;
    }
    *n = 0;
}

// 查找指定车次的编组，找不到返回 nullptr。
Group *group_find(Group *groups, int n, const char *train_id)
{
    int i;

    for (i = 0; i < n; ++i) {
        if (strcmp(groups[i].train_id, train_id) == 0) {
            return &groups[i];
        }
    }

    return nullptr;
}

// 在指定编组内查找车厢，找不到返回 nullptr。
Coach *group_find_coach(Group *group, const char *coach_id)
{
    Coach *coach;

    if (group == nullptr) {
        return nullptr;
    }
    for (coach = group->head; coach != nullptr; coach = coach->next) {
        if (strcmp(coach->id, coach_id) == 0) {
            return coach;
        }
    }

    return nullptr;
}

// 新建车次编组并自动生成默认车厢 C1，成功返回 0。
int group_create_train(Group *groups, int *n, const char *train_id,
                       int seat_count)
{
    Group *group;
    Coach *coach;

    if (seat_count < 1 || seat_count > SEAT_TOTAL) {
        return -1;
    }
    if (group_find(groups, *n, train_id) != nullptr) {
        return -1;
    }
    if (*n >= MAX_GROUPS) {
        return -1;
    }

    coach = make_coach("C1", seat_count);
    group = &groups[*n];
    copy_id(group->train_id, sizeof(group->train_id), train_id);
    group->head = coach;
    group->tail = coach;
    ++(*n);
    return 0;
}

// 向已有编组追加车厢，成功返回 0，失败返回 -1。
int group_add_coach(Group *groups, int *n, const char *train_id,
                    const char *coach_id, int seat_count)
{
    Group *group;
    Coach *coach;

    if (seat_count < 1 || seat_count > SEAT_TOTAL) {
        return -1;
    }
    group = group_find(groups, *n, train_id);
    if (group == nullptr || group_find_coach(group, coach_id) != nullptr) {
        return -1;
    }

    coach = make_coach(coach_id, seat_count);
    group->tail->next = coach;
    group->tail = coach;
    return 0;
}

// 删除车厢；删掉最后一节时同时删除该编组，成功返回 0。
int group_del_coach(Group *groups, int *n, const char *train_id,
                    const char *coach_id)
{
    int group_index;
    int i;
    Group *group;
    Coach *previous = nullptr;
    Coach *coach;

    for (group_index = 0; group_index < *n; ++group_index) {
        if (strcmp(groups[group_index].train_id, train_id) == 0) {
            break;
        }
    }
    if (group_index >= *n) {
        return -1;
    }

    group = &groups[group_index];
    for (coach = group->head; coach != nullptr; coach = coach->next) {
        if (strcmp(coach->id, coach_id) == 0) {
            break;
        }
        previous = coach;
    }
    if (coach == nullptr) {
        return -1;
    }

    if (previous == nullptr) {
        group->head = coach->next;
    } else {
        previous->next = coach->next;
    }
    if (group->tail == coach) {
        group->tail = previous;
    }
    delete coach;

    if (group->head == nullptr) {
        for (i = group_index; i < *n - 1; ++i) {
            groups[i] = groups[i + 1];
        }
        --(*n);
        groups[*n].train_id[0] = '\0';
        groups[*n].head = nullptr;
        groups[*n].tail = nullptr;
    }

    return 0;
}

// 兼容旧接口：追加一节默认 60 座车厢，成功返回 0。
int group_append(Group *groups, int n, const char *train_id,
                 const char *coach_id)
{
    Group *group = group_find(groups, n, train_id);
    Coach *coach;

    if (group == nullptr) {
        if (n >= MAX_GROUPS) {
            return -1;
        }
        group = &groups[n];
        copy_id(group->train_id, sizeof(group->train_id), train_id);
        group->head = nullptr;
        group->tail = nullptr;
    } else if (group_find_coach(group, coach_id) != nullptr) {
        return -1;
    }

    coach = make_coach(coach_id, SEAT_TOTAL);
    if (group->head == nullptr) {
        group->head = coach;
        group->tail = coach;
    } else {
        group->tail->next = coach;
        group->tail = coach;
    }
    return 0;
}

// 打印指定编组中的车厢、座位数和占用数。
void group_print(Group *groups, int n, const char *train_id)
{
    Group *group = group_find(groups, n, train_id);
    Coach *coach;

    if (group == nullptr) {
        return;
    }

    for (coach = group->head; coach != nullptr; coach = coach->next) {
        printf("%s\t%d\t%d\n", coach->id, coach->seats.capacity,
               coach_used_count(coach));
    }
}

// 释放全部编组中的车厢节点。
void group_destroy_all(Group *groups, int n)
{
    int i;

    for (i = 0; i < n; ++i) {
        Coach *coach = groups[i].head;

        while (coach != nullptr) {
            Coach *next = coach->next;
            delete coach;
            coach = next;
        }
        groups[i].head = nullptr;
        groups[i].tail = nullptr;
    }
}

// 从 data/state/groups/groups.csv 装载编组，文件不存在时按空表处理。
int group_load_state(Group *groups, int *n)
{
    FILE *file;
    char line[160];
    int line_no = 0;

    file = fopen(kGroupStatePath, "r");
    if (file == nullptr) {
        if (errno == ENOENT) {
            return 0;
        }
        fprintf(stderr, "error: cannot open state file: %s\n",
                kGroupStatePath);
        return -1;
    }

    while (fgets(line, sizeof(line), file) != nullptr) {
        char *train_id;
        char *coach_id;
        char *seats_text;
        char *extra;
        char *end = nullptr;
        long seats_value = SEAT_TOTAL;
        Group *group;
        Coach *coach;

        ++line_no;
        train_id = strtok(line, ",\r\n");
        coach_id = strtok(nullptr, ",\r\n");
        seats_text = strtok(nullptr, ",\r\n");
        extra = strtok(nullptr, ",\r\n");
        if (train_id == nullptr || coach_id == nullptr || extra != nullptr) {
            fclose(file);
            fprintf(stderr, "error: bad group state in %s at line %d\n",
                    kGroupStatePath, line_no);
            return -1;
        }
        if (seats_text != nullptr) {
            seats_value = strtol(seats_text, &end, 10);
            if (end == seats_text || *end != '\0' ||
                seats_value < 1 || seats_value > SEAT_TOTAL) {
                fclose(file);
                fprintf(stderr, "error: bad group state in %s at line %d\n",
                        kGroupStatePath, line_no);
                return -1;
            }
        }

        group = group_find(groups, *n, train_id);
        if (group == nullptr) {
            if (*n >= MAX_GROUPS) {
                fclose(file);
                fprintf(stderr, "error: group storage is full\n");
                return -1;
            }
            group = &groups[*n];
            copy_id(group->train_id, sizeof(group->train_id), train_id);
            group->head = nullptr;
            group->tail = nullptr;
            ++(*n);
        }
        if (group_find_coach(group, coach_id) != nullptr) {
            fclose(file);
            fprintf(stderr, "error: bad group state in %s at line %d\n",
                    kGroupStatePath, line_no);
            return -1;
        }

        coach = make_coach(coach_id, (int)seats_value);
        if (group->head == nullptr) {
            group->head = coach;
            group->tail = coach;
        } else {
            group->tail->next = coach;
            group->tail = coach;
        }
    }

    if (ferror(file)) {
        fclose(file);
        fprintf(stderr, "error: cannot read state file: %s\n",
                kGroupStatePath);
        return -1;
    }
    fclose(file);
    return 0;
}

// 将全部编组重写到 data/state/groups/groups.csv。
int group_save_state(Group *groups, int n)
{
    FILE *file;
    int i;

    file = fopen(kGroupStatePath, "w");
    if (file == nullptr) {
        fprintf(stderr, "error: cannot write state file: %s\n",
                kGroupStatePath);
        return -1;
    }

    for (i = 0; i < n; ++i) {
        Coach *coach;

        for (coach = groups[i].head; coach != nullptr;
             coach = coach->next) {
            if (fprintf(file, "%s,%s,%d\n", groups[i].train_id,
                        coach->id, coach->seats.capacity) < 0) {
                fclose(file);
                fprintf(stderr, "error: cannot write state file: %s\n",
                        kGroupStatePath);
                return -1;
            }
        }
    }

    if (fclose(file) != 0) {
        fprintf(stderr, "error: cannot write state file: %s\n",
                kGroupStatePath);
        return -1;
    }
    return 0;
}

// 从 data/state/seats/seats.csv 恢复每节车厢的座席占用状态。
int seat_state_load(Group *groups, int n)
{
    FILE *file;
    char line[160];
    int line_no = 0;

    file = fopen(kSeatStatePath, "r");
    if (file == nullptr) {
        if (errno == ENOENT) {
            return 0;
        }
        fprintf(stderr, "error: cannot open state file: %s\n",
                kSeatStatePath);
        return -1;
    }

    while (fgets(line, sizeof(line), file) != nullptr) {
        char *train_id;
        char *coach_id;
        char *seat_id;
        char *extra;
        Group *group;
        Coach *coach;

        ++line_no;
        train_id = strtok(line, ",\r\n");
        coach_id = strtok(nullptr, ",\r\n");
        seat_id = strtok(nullptr, ",\r\n");
        extra = strtok(nullptr, ",\r\n");
        if (train_id == nullptr || coach_id == nullptr ||
            seat_id == nullptr || extra != nullptr) {
            fclose(file);
            fprintf(stderr, "error: bad seat state in %s at line %d\n",
                    kSeatStatePath, line_no);
            return -1;
        }

        group = group_find(groups, n, train_id);
        coach = group_find_coach(group, coach_id);
        if (coach == nullptr || seat_mark_used(&coach->seats, seat_id) != 0) {
            fclose(file);
            fprintf(stderr, "error: bad seat state in %s at line %d\n",
                    kSeatStatePath, line_no);
            return -1;
        }
    }

    if (ferror(file)) {
        fclose(file);
        fprintf(stderr, "error: cannot read state file: %s\n",
                kSeatStatePath);
        return -1;
    }
    fclose(file);
    return 0;
}

// 将每节车厢的座席占用状态重写到 data/state/seats/seats.csv。
int seat_state_save(const Group *groups, int n)
{
    FILE *file;
    int i;

    file = fopen(kSeatStatePath, "w");
    if (file == nullptr) {
        fprintf(stderr, "error: cannot write state file: %s\n",
                kSeatStatePath);
        return -1;
    }

    for (i = 0; i < n; ++i) {
        const Coach *coach;

        for (coach = groups[i].head; coach != nullptr;
             coach = coach->next) {
            int j;

            for (j = 0; j < coach->seats.capacity; ++j) {
                if (coach->seats.slots[j].used != 0) {
                    if (fprintf(file, "%s,%s,%s\n", groups[i].train_id,
                                coach->id,
                                coach->seats.slots[j].id) < 0) {
                        fclose(file);
                        fprintf(stderr,
                                "error: cannot write state file: %s\n",
                                kSeatStatePath);
                        return -1;
                    }
                }
            }
        }
    }

    if (fclose(file) != 0) {
        fprintf(stderr, "error: cannot write state file: %s\n",
                kSeatStatePath);
        return -1;
    }
    return 0;
}