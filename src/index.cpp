// src/index.cpp - 当前日期车次的 BST / 哈希 / B 树统一内存索引封装

#include "railsys.hpp"

#include <cstdio>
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
            rc = hash_table_insert_value(&index->hash, id, i);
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

// 通过索引确认命中后，利用哈希表中的车次位置直接取出完整记录。
const Train *train_index_query(const RailsysState *state,
                               const TrainIndex *index, int type,
                               const char *id)
{
    int pos;

    if (state == nullptr || index == nullptr || id == nullptr ||
        train_index_find(index, type, id) == nullptr) {
        return nullptr;
    }
    pos = hash_table_find_value(&index->hash, id);
    if (pos >= 0 && pos < state->trains.length &&
        strcmp(state->trains.data[pos].id, id) == 0) {
        return &state->trains.data[pos];
    }
    return nullptr;
}

// 重建状态内嵌的三种车次索引（装载、删除、更换车次后调用）。
void train_index_rebuild(RailsysState *state)
{
    if (state == nullptr) {
        return;
    }
    train_index_destroy(&state->train_index);
    train_index_init(&state->train_index);
    (void)train_index_build(&state->train_index, state);
}

// 新增车次时增量同步三种索引，pos 为该车次在 state->trains 中的下标。
int train_index_add_id(RailsysState *state, const char *id, int pos)
{
    int rc;

    if (state == nullptr || id == nullptr || pos < 0) {
        return -1;
    }
    rc = bst_insert(&state->train_index.bst, id);
    if (rc < 0) {
        return -1;
    }
    rc = hash_table_insert_value(&state->train_index.hash, id, pos);
    if (rc < 0) {
        return -1;
    }
    rc = btree_insert(&state->train_index.btree, id);
    if (rc < 0) {
        return -1;
    }
    return 0;
}

// 通过哈希索引定位车次在 trains 顺序表中的下标，未命中返回 -1。
int train_index_lookup_pos(const RailsysState *state, const char *id)
{
    int pos;

    if (state == nullptr || id == nullptr || id[0] == '\0') {
        return -1;
    }
    pos = hash_table_find_value(&state->train_index.hash, id);
    if (pos < 0 || pos >= state->trains.length) {
        return -1;
    }
    if (strcmp(state->trains.data[pos].id, id) != 0) {
        return -1;
    }
    return pos;
}

// 通过索引按编号查找只读车次，未命中返回 nullptr。
const Train *train_index_lookup(const RailsysState *state,
                                const char *id)
{
    int pos = train_index_lookup_pos(state, id);

    return pos < 0 ? nullptr : &state->trains.data[pos];
}

// 通过索引按编号查找可修改车次，未命中返回 nullptr。
Train *train_index_lookup_mut(RailsysState *state, const char *id)
{
    int pos = train_index_lookup_pos(state, id);

    return pos < 0 ? nullptr : &state->trains.data[pos];
}


// 将站点序号（0 基）格式化为站点编号 S001、S002...
void station_id_format(int index, char out[8])
{
    int n;

    if (out == nullptr) {
        return;
    }
    n = index + 1;
    if (n < 0) {
        n = 0;
    }
    if (n > 999) {
        n = 999;
    }
    out[0] = 'S';
    out[1] = (char)('0' + (n / 100) % 10);
    out[2] = (char)('0' + (n / 10) % 10);
    out[3] = (char)('0' + n % 10);
    out[4] = '\0';
}

// 构建站点精确哈希索引：站名与 S001 形式站点编号都映射到站点下标。
void station_index_build(RailsysState *state)
{
    int i;

    if (state == nullptr) {
        return;
    }
    hash_table_init(&state->station_index);
    for (i = 0; i < state->stations.length; ++i) {
        const Station *st = &state->stations.data[i];
        char id[8];

        if (hash_table_insert_value(&state->station_index,
                                    st->station, i) < 0) {
            /* 站名超过 15 字节或表满时忽略冲突项，站名查找保持可用 */
        }
        station_id_format(i, id);
        (void)hash_table_insert_value(&state->station_index, id, i);
    }
}

// 按站名精确哈希查找，未命中返回 nullptr。
const Station *station_hash_find(const RailsysState *state,
                                 const char *station_name)
{
    int pos;

    if (state == nullptr || station_name == nullptr) {
        return nullptr;
    }
    pos = hash_table_find_value(&state->station_index, station_name);
    if (pos < 0 || pos >= state->stations.length) {
        return nullptr;
    }
    if (strcmp(state->stations.data[pos].station, station_name) != 0) {
        return nullptr;
    }
    return &state->stations.data[pos];
}

// 按站点编号（S001...）精确哈希查找，未命中返回 nullptr。
const Station *station_hash_find_by_id(const RailsysState *state,
                                       const char *station_id)
{
    int pos;
    char expected[8];

    if (state == nullptr || station_id == nullptr) {
        return nullptr;
    }
    pos = hash_table_find_value(&state->station_index, station_id);
    if (pos < 0 || pos >= state->stations.length) {
        return nullptr;
    }
    station_id_format(pos, expected);
    if (strcmp(expected, station_id) != 0) {
        return nullptr;
    }
    return &state->stations.data[pos];
}

// 持久化 B 树索引路径（运行时目录，不进入静态种子数据）。
const char *train_index_persistent_path(void)
{
    return "data/state/btree_index.idx";
}

// 将路线编号与当前日期车次编号写入持久化 B 树索引文件。
int train_index_persist_btree(const RailsysState *state,
                              RailsysError *error)
{
    BTree tree;
    int rc = 0;
    int i;

    if (error != nullptr) {
        railsys_error_clear(error);
    }
    if (state == nullptr) {
        if (error != nullptr) {
            railsys_error_set(error, "state is null for btree index");
        }
        return -1;
    }
    btree_init(&tree);
    for (i = 0; i < state->routes.length; ++i) {
        rc = btree_insert(&tree, state->routes.data[i].id);
        if (rc < 0) {
            break;
        }
    }
    if (rc >= 0) {
        for (i = 0; i < state->trains.length; ++i) {
            rc = btree_insert(&tree, state->trains.data[i].id);
            if (rc < 0) {
                break;
            }
        }
    }
    if (rc < 0) {
        btree_destroy(&tree);
        if (error != nullptr) {
            railsys_error_set(error, "cannot build persistent btree index");
        }
        return -1;
    }
    rc = btree_save(&tree, train_index_persistent_path(), error);
    btree_destroy(&tree);
    return rc;
}

// 装载持久化 B 树索引文件（包含路线编号与车次编号）。
int train_index_load_persistent_btree(BTree *tree, RailsysError *error)
{
    if (tree == nullptr) {
        if (error != nullptr) {
            railsys_error_set(error, "btree output is null");
        }
        return -1;
    }
    btree_init(tree);
    return btree_load(tree, train_index_persistent_path(), error);
}
