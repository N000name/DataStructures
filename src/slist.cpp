// src/slist.cpp - 使用单链表管理列车编组，并读写编组与座席快照

#include "railsys.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <dirent.h>
#include <unistd.h>

static const char kGroupStatePath[] = "data/state/groups/groups.csv";
static const char kSeatDateDir[] = "data/state/seats";

// 构造某日期座席文件路径，成功返回 0。
static int build_seat_path(char *out, size_t size, const char *date)
{
    int written = snprintf(out, size, "%s/%s.csv", kSeatDateDir, date);

    return (written > 0 && (size_t)written < size) ? 0 : -1;
}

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

// 按编号生成车厢名："1号车"、"2号车"。
void group_format_coach_id(int number, char *out, size_t size)
{
    if (number < 1) {
        number = 1;
    }
    snprintf(out, size, "%d号车", number);
}

// 从车厢名读取开头数字，无法解析时返回 0。
static int coach_number_from_id(const char *coach_id)
{
    int value = 0;

    while (*coach_id >= '0' && *coach_id <= '9') {
        value = value * 10 + (*coach_id - '0');
        if (value > 1000) {
            return 0;
        }
        ++coach_id;
    }
    return value;
}

// 计算编组下一个可用车厢编号（栈顶编号 + 1）。
int group_next_coach_number(const Group *group)
{
    const Coach *coach;
    int maximum = 0;

    if (group == nullptr) {
        return 1;
    }
    for (coach = group->head; coach != nullptr; coach = coach->next) {
        int value = coach_number_from_id(coach->id);

        if (value > maximum) {
            maximum = value;
        }
    }
    return maximum + 1;
}

// 新建一节带独立座席池的车厢节点。
static Coach *make_coach(const char *coach_id, const CoachType *type)
{
    Coach *coach = new Coach;

    copy_id(coach->id, sizeof(coach->id), coach_id);
    copy_id(coach->type_id, sizeof(coach->type_id), type->id);
    coach->columns = type->columns;
    coach->rows = type->rows;
    coach->next = nullptr;
    seat_init_layout(&coach->seats, type->columns, type->rows,
                     type->capacity);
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
                       const char *type_id,
                       const CoachTypeList *types)
{
    Group *group;
    Coach *coach;
    const CoachType *type = coach_type_find(types, type_id);

    if (type == nullptr || group_find(groups, *n, train_id) != nullptr ||
        *n >= MAX_GROUPS) {
        return -1;
    }
    {
        char coach_id[16];
        group_format_coach_id(1, coach_id, sizeof(coach_id));
        coach = make_coach(coach_id, type);
    }
    group = &groups[*n];
    copy_id(group->train_id, sizeof(group->train_id), train_id);
    group->head = coach;
    group->tail = coach;
    ++(*n);
    return 0;
}

int group_add_coach(Group *groups, int *n, const char *train_id,
                    const char *coach_id, const char *type_id,
                    const CoachTypeList *types)
{
    Group *group = group_find(groups, *n, train_id);
    const CoachType *type = coach_type_find(types, type_id);
    Coach *coach;

    if (group == nullptr || type == nullptr ||
        group_find_coach(group, coach_id) != nullptr) {
        return -1;
    }
    coach = make_coach(coach_id, type);
    group->tail->next = coach;
    group->tail = coach;
    return 0;
}

// 弹出栈顶车厢（最后添加的一节）；删空时删除整个编组。
int group_pop_coach(Group *groups, int *n, const char *train_id,
                    char *popped_id, size_t popped_size)
{
    Group *group = group_find(groups, *n, train_id);
    Coach *coach;
    Coach *previous = nullptr;
    Coach *target;

    if (group == nullptr || group->head == nullptr) {
        return -1;
    }
    target = group->tail;
    for (coach = group->head; coach != nullptr; coach = coach->next) {
        if (coach->next == target) {
            previous = coach;
            break;
        }
    }
    if (popped_id != nullptr && popped_size > 0) {
        snprintf(popped_id, popped_size, "%s", target->id);
    }
    if (previous == nullptr) {
        group->head = nullptr;
        group->tail = nullptr;
    } else {
        previous->next = nullptr;
        group->tail = previous;
    }
    delete target;
    if (group->head == nullptr) {
        *group = groups[*n - 1];
        --(*n);
    }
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

// 兼容旧接口：追加一节默认 80 座车厢，成功返回 0。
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

    {
        CoachType fallback;
        memset(&fallback, 0, sizeof(fallback));
        copy_id(fallback.id, sizeof(fallback.id), "second_seat");
        copy_id(fallback.name, sizeof(fallback.name), "二等座车");
        fallback.columns = 5;
        fallback.rows = 12;
        fallback.capacity = 60;
        coach = make_coach(coach_id, &fallback);
    }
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

// 重置所有车厢的座席池为空闲状态，保留原容量。
void group_reset_seats(Group *groups, int n)
{
    int i;

    for (i = 0; i < n; ++i) {
        Coach *coach;

        for (coach = groups[i].head; coach != nullptr;
             coach = coach->next) {
            int capacity = coach->seats.capacity;

            seat_init_count(&coach->seats, capacity);
        }
    }
}

// 从 data/state/groups/groups.csv 装载编组，文件不存在时按空表处理。
int group_load_state(Group *groups, int *n,
                     const CoachTypeList *types, RailsysError *error)
{
    FILE *file;
    char line[160];
    int line_no = 0;

    file = fopen(kGroupStatePath, "r");
    if (file == nullptr) {
        if (errno == ENOENT) {
            return 0;
        }
        railsys_error_set(error, "cannot open state file: %s",
                          kGroupStatePath);
        return -1;
    }

    while (fgets(line, sizeof(line), file) != nullptr) {
        char *train_id;
        char *coach_id;
        char *type_text;
        char *extra;
        const CoachType *type;
        Group *group;
        Coach *coach;

        ++line_no;
        train_id = strtok(line, ",\r\n");
        coach_id = strtok(nullptr, ",\r\n");
        type_text = strtok(nullptr, ",\r\n");
        extra = strtok(nullptr, ",\r\n");
        if (train_id == nullptr || coach_id == nullptr ||
            type_text == nullptr || extra != nullptr) {
            fclose(file);
            railsys_error_set(error,
                              "bad group state in %s at line %d",
                              kGroupStatePath, line_no);
            return -1;
        }
        type = coach_type_find(types, type_text);
        if (type == nullptr) {
            fclose(file);
            railsys_error_set(error,
                              "unknown coach type in %s at line %d",
                              kGroupStatePath, line_no);
            return -1;
        }

        group = group_find(groups, *n, train_id);
        if (group == nullptr) {
            if (*n >= MAX_GROUPS) {
                fclose(file);
                railsys_error_set(error, "group storage is full");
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
            railsys_error_set(error,
                              "bad group state in %s at line %d",
                              kGroupStatePath, line_no);
            return -1;
        }

        coach = make_coach(coach_id, type);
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
        railsys_error_set(error, "cannot read state file: %s",
                          kGroupStatePath);
        return -1;
    }
    fclose(file);
    return 0;
}

// 将全部编组重写到 data/state/groups/groups.csv。
int group_save_state(Group *groups, int n, RailsysError *error)
{
    FILE *file;
    int i;

    file = fopen(kGroupStatePath, "w");
    if (file == nullptr) {
        railsys_error_set(error, "cannot write state file: %s",
                          kGroupStatePath);
        return -1;
    }

    for (i = 0; i < n; ++i) {
        Coach *coach;

        for (coach = groups[i].head; coach != nullptr;
             coach = coach->next) {
            if (fprintf(file, "%s,%s,%s\n", groups[i].train_id,
                        coach->id, coach->type_id) < 0) {
                fclose(file);
                railsys_error_set(error,
                                  "cannot write state file: %s",
                                  kGroupStatePath);
                return -1;
            }
        }
    }

    if (fclose(file) != 0) {
        railsys_error_set(error, "cannot write state file: %s",
                          kGroupStatePath);
        return -1;
    }
    return 0;
}

// 从 data/state/seats/seats.csv 恢复每节车厢的座席占用状态。
int seat_state_load(Group *groups, int n, const char *date,
                    RailsysError *error)
{
    FILE *file;
    char path[512];
    char line[160];
    int line_no = 0;

    if (build_seat_path(path, sizeof(path), date) != 0) {
        railsys_error_set(error, "seat date path is too long");
        return -1;
    }
    file = fopen(path, "r");
    if (file == nullptr) {
        if (errno == ENOENT) {
            return 0;
        }
        railsys_error_set(error, "cannot open state file: %s", path);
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
            railsys_error_set(error,
                              "bad seat state in %s at line %d",
                              path, line_no);
            return -1;
        }

        group = group_find(groups, n, train_id);
        coach = group_find_coach(group, coach_id);
        if (coach == nullptr || seat_mark_used(&coach->seats, seat_id) != 0) {
            fclose(file);
            railsys_error_set(error,
                              "bad seat state in %s at line %d",
                              path, line_no);
            return -1;
        }
    }

    if (ferror(file)) {
        fclose(file);
        railsys_error_set(error, "cannot read state file: %s", path);
        return -1;
    }
    fclose(file);
    return 0;
}

// 将每节车厢的座席占用状态写入指定日期的座席文件。
int seat_state_save(const Group *groups, int n, const char *date,
                    RailsysError *error)
{
    FILE *file;
    char path[512];
    int i;

    if (build_seat_path(path, sizeof(path), date) != 0) {
        railsys_error_set(error, "seat date path is too long");
        return -1;
    }
    file = fopen(path, "w");
    if (file == nullptr) {
        railsys_error_set(error, "cannot write state file: %s", path);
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
                        railsys_error_set(
                            error, "cannot write state file: %s", path);
                        return -1;
                    }
                }
            }
        }
    }

    if (fclose(file) != 0) {
        railsys_error_set(error, "cannot write state file: %s", path);
        return -1;
    }
    return 0;
}

// 清除所有日期文件中指定车次/车厢的座席记录。
int seat_state_purge_coach(const char *train_id, const char *coach_id,
                           RailsysError *error)
{
    DIR *directory;
    struct dirent *entry;

    directory = opendir(kSeatDateDir);
    if (directory == nullptr) {
        if (errno == ENOENT) {
            return 0;
        }
        railsys_error_set(error, "cannot open state directory: %s",
                          kSeatDateDir);
        return -1;
    }
    while ((entry = readdir(directory)) != nullptr) {
        char source_path[512];
        char temp_path[520];
        char line[160];
        FILE *source;
        FILE *target;
        size_t name_length;

        if (entry->d_name[0] == '.') {
            continue;
        }
        name_length = strlen(entry->d_name);
        if (name_length != 14 ||
            strcmp(entry->d_name + 10, ".csv") != 0) {
            continue;
        }
        if (snprintf(source_path, sizeof(source_path), "%s/%s",
                     kSeatDateDir, entry->d_name) >=
            (int)sizeof(source_path) ||
            snprintf(temp_path, sizeof(temp_path), "%s.tmp",
                     source_path) >= (int)sizeof(temp_path)) {
            closedir(directory);
            railsys_error_set(error, "seat state path is too long");
            return -1;
        }
        source = fopen(source_path, "r");
        if (source == nullptr) {
            closedir(directory);
            railsys_error_set(error, "cannot open state file: %s",
                              source_path);
            return -1;
        }
        target = fopen(temp_path, "w");
        if (target == nullptr) {
            fclose(source);
            closedir(directory);
            railsys_error_set(error, "cannot write state file: %s",
                              temp_path);
            return -1;
        }

        while (fgets(line, sizeof(line), source) != nullptr) {
            char copy[160];
            char *entry_train;
            char *entry_coach;

            snprintf(copy, sizeof(copy), "%s", line);
            entry_train = strtok(line, ",\r\n");
            entry_coach = strtok(nullptr, ",\r\n");
            if (entry_train != nullptr && entry_coach != nullptr &&
                strcmp(entry_train, train_id) == 0 &&
                strcmp(entry_coach, coach_id) == 0) {
                continue;
            }
            if (fputs(copy, target) == EOF) {
                fclose(source);
                fclose(target);
                unlink(temp_path);
                closedir(directory);
                railsys_error_set(error, "cannot write state file: %s",
                                  temp_path);
                return -1;
            }
        }
        fclose(source);
        if (fclose(target) != 0 || rename(temp_path, source_path) != 0) {
            unlink(temp_path);
            closedir(directory);
            railsys_error_set(error, "cannot replace state file: %s",
                              source_path);
            return -1;
        }
    }
    closedir(directory);
    return 0;
}
