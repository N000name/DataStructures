// src/slist.cpp - 使用单链表管理列车编组，并读写编组快照

#include "railsys.hpp"

#include <cerrno>
#include <cstddef>
#include <cstdio>
#include <cstring>

static const char kGroupStatePath[] = "data/state/groups.csv";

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

// 向指定车次追加车厢，成功返回 0，编组已满返回 -1。
int group_append(Group *groups, int n, const char *train_id,
                 const char *coach_id)
{
    Group *group = group_find(groups, n, train_id);
    Coach *coach;

    if (group == nullptr && n >= MAX_GROUPS) {
        return -1;
    }

    coach = new Coach;
    copy_id(coach->id, sizeof(coach->id), coach_id);
    coach->next = nullptr;

    if (group == nullptr) {
        group = &groups[n];
        copy_id(group->train_id, sizeof(group->train_id), train_id);
        group->head = coach;
        group->tail = coach;
    } else {
        group->tail->next = coach;
        group->tail = coach;
    }

    return 0;
}

// 按顺序打印指定车次的全部车厢编号。
void group_print(Group *groups, int n, const char *train_id)
{
    Group *group = group_find(groups, n, train_id);
    Coach *coach;

    if (group == nullptr) {
        return;
    }

    for (coach = group->head; coach != nullptr; coach = coach->next) {
        printf("%s\n", coach->id);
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

// 从 data/state/groups.csv 装载编组，文件不存在时按空表处理。
int group_load_state(Group *groups, int *n)
{
    FILE *file;
    char line[128];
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
        char *extra;
        int new_group;

        ++line_no;
        train_id = strtok(line, ",\r\n");
        coach_id = strtok(nullptr, ",\r\n");
        extra = strtok(nullptr, ",\r\n");
        if (train_id == nullptr || coach_id == nullptr || extra != nullptr) {
            fclose(file);
            fprintf(stderr, "error: bad group state in %s at line %d\n",
                    kGroupStatePath, line_no);
            return -1;
        }

        new_group = group_find(groups, *n, train_id) == nullptr;
        if (group_append(groups, *n, train_id, coach_id) != 0) {
            fclose(file);
            fprintf(stderr, "error: group storage is full\n");
            return -1;
        }
        if (new_group) {
            ++(*n);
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

// 将全部编组重写到 data/state/groups.csv。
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
            if (fprintf(file, "%s,%s\n", groups[i].train_id, coach->id) < 0) {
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