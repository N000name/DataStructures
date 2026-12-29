// src/index.cpp - 当前日期车次的 BST / 哈希 / B 树统一内存索引封装

#include "railsys.hpp"

#include <cstring>

// 初始化三种索引容器。
void train_index_init(TrainIndex *index)
{
    if (index == nullptr) {
        return;
    }
    bst_init(&index->bst);
    hash_table_init(&index->hash);
    btree_init(&index->btree);
}

// 销毁三种索引容器，可重复调用。
void train_index_destroy(TrainIndex *index)
{
    if (index == nullptr) {
        return;
    }
    bst_destroy(&index->bst);
    hash_table_destroy(&index->hash);
    btree_destroy(&index->btree);
}

// 解析索引类型名称，非法返回 -1。
int index_type_parse(const char *name)
{
    if (name == nullptr) {
        return -1;
    }
    if (strcmp(name, "bst") == 0) {
        return INDEX_TYPE_BST;
    }
    if (strcmp(name, "hash") == 0) {
        return INDEX_TYPE_HASH;
    }
    if (strcmp(name, "btree") == 0) {
        return INDEX_TYPE_BTREE;
    }
    return -1;
}

// 返回索引类型名称。
const char *index_type_name(int type)
{
    if (type == INDEX_TYPE_BST) {
        return "bst";
    }
    if (type == INDEX_TYPE_HASH) {
        return "hash";
    }
    if (type == INDEX_TYPE_BTREE) {
        return "btree";
    }
    return "unknown";
}

// 将当前日期状态中的车次列表插入指定类型索引。
int train_index_build_type(TrainIndex *index, const RailsysState *state,
                           int type)
{
    int i;

    if (index == nullptr || state == nullptr) {
        return -1;
    }
    for (i = 0; i < state->trains.length; ++i) {
        const char *id = state->trains.data[i].id;
        int rc;

        if (type == INDEX_TYPE_BST) {
            rc = bst_insert(&index->bst, id);
        } else if (type == INDEX_TYPE_HASH) {
            rc = hash_table_insert(&index->hash, id);
        } else if (type == INDEX_TYPE_BTREE) {
            rc = btree_insert(&index->btree, id);
        } else {
            return -1;
        }
        if (rc < 0) {
            return -1;
        }
    }
    return 0;
}

// 同时用当前日期车次构建三种索引。
int train_index_build(TrainIndex *index, const RailsysState *state)
{
    if (train_index_build_type(index, state, INDEX_TYPE_BST) != 0 ||
        train_index_build_type(index, state, INDEX_TYPE_HASH) != 0 ||
        train_index_build_type(index, state, INDEX_TYPE_BTREE) != 0) {
        train_index_destroy(index);
        return -1;
    }
    return 0;
}

// 在指定类型索引中查找编号，命中返回存储的编号指针。
const char *train_index_find(const TrainIndex *index, int type,
                             const char *id)
{
    if (index == nullptr) {
        return nullptr;
    }
    if (type == INDEX_TYPE_BST) {
        return bst_find(&index->bst, id);
    }
    if (type == INDEX_TYPE_HASH) {
        return hash_table_find(&index->hash, id);
    }
    if (type == INDEX_TYPE_BTREE) {
        return btree_find(&index->btree, id);
    }
    return nullptr;
}

// 通过索引确认命中后，从当前日期车次列表中取出完整车次记录。
const Train *train_index_query(const RailsysState *state,
                               const TrainIndex *index, int type,
                               const char *id)
{
    int i;

    if (state == nullptr || id == nullptr ||
        train_index_find(index, type, id) == nullptr) {
        return nullptr;
    }
    for (i = 0; i < state->trains.length; ++i) {
        if (strcmp(state->trains.data[i].id, id) == 0) {
            return &state->trains.data[i];
        }
    }
    return nullptr;
}
