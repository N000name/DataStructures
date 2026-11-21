// src/seqlist.cpp - 使用定长顺序表管理车次

#include "railsys.hpp"

#include <cstring>

// 初始化顺序表为空表。
void seqlist_init(SeqList *list)
{
    list->length = 0;
}

// 在顺序表尾部插入车次，成功返回 0，表满返回 -1。
int seqlist_add(SeqList *list, const Train *train)
{
    if (list->length >= MAX_TRAINS) {
        return -1;
    }

    list->data[list->length] = *train;
    ++list->length;
    return 0;
}

// 按车次编号查找，找到返回元素地址，否则返回 nullptr。
Train *seqlist_find_by_id(SeqList *list, const char *id)
{
    int i;

    for (i = 0; i < list->length; ++i) {
        if (strcmp(list->data[i].id, id) == 0) {
            return &list->data[i];
        }
    }

    return nullptr;
}

// 按车次编号删除并前移后续元素，成功返回 0，找不到返回 -1。
int seqlist_del_by_id(SeqList *list, const char *id)
{
    int i;
    int j;

    for (i = 0; i < list->length; ++i) {
        if (strcmp(list->data[i].id, id) == 0) {
            for (j = i; j < list->length - 1; ++j) {
                list->data[j] = list->data[j + 1];
            }
            --list->length;
            return 0;
        }
    }

    return -1;
}