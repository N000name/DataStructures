// src/hash.cpp - 自写 FNV-1a 哈希与开放寻址（线性探测）哈希表

#include "railsys.hpp"

#include <cstdio>
#include <cstring>

// 自写哈希函数：FNV-1a 32 位。
static unsigned int hash_key(const char *key)
{
    unsigned int h = 2166136261u;

    while (*key != '\0') {
        h ^= (unsigned char)*key;
        h *= 16777619u;
        ++key;
    }
    return h;
}

// 清空哈希表。
void hash_table_init(HashTable *table)
{
    if (table == nullptr) {
        return;
    }
    memset(table, 0, sizeof(*table));
}

// 按编号插入并保存整数值：1 成功，0 重复，-1 参数错误或表满。
int hash_table_insert_value(HashTable *table, const char *id, int value)
{
    size_t start;
    size_t idx;
    size_t probe;

    if (table == nullptr || id == nullptr || id[0] == '\0' ||
        strlen(id) >= sizeof(table->keys[0])) {
        return -1;
    }
    if (table->count >= HASH_TABLE_CAPACITY) {
        return -1;
    }
    start = (size_t)(hash_key(id) % HASH_TABLE_CAPACITY);
    idx = start;
    for (probe = 0; probe < HASH_TABLE_CAPACITY; ++probe) {
        if (table->used[idx] == 0) {
            snprintf(table->keys[idx], sizeof(table->keys[idx]), "%s",
                     id);
            table->used[idx] = 1;
            table->values[idx] = value;
            ++table->count;
            return 1;
        }
        if (strcmp(table->keys[idx], id) == 0) {
            return 0;
        }
        idx = (idx + 1) % HASH_TABLE_CAPACITY;
    }
    return -1;
}

// 按编号插入：1 成功，0 重复，-1 参数错误或表满。
int hash_table_insert(HashTable *table, const char *id)
{
    return hash_table_insert_value(table, id, 0);
}

// 查找编号，命中返回存储编号指针，未命中返回 nullptr。
const char *hash_table_find(const HashTable *table, const char *id)
{
    size_t start;
    size_t idx;
    size_t probe;

    if (table == nullptr || id == nullptr || id[0] == '\0' ||
        strlen(id) >= sizeof(table->keys[0])) {
        return nullptr;
    }
    start = (size_t)(hash_key(id) % HASH_TABLE_CAPACITY);
    idx = start;
    for (probe = 0; probe < HASH_TABLE_CAPACITY; ++probe) {
        if (table->used[idx] == 0) {
            return nullptr;
        }
        if (strcmp(table->keys[idx], id) == 0) {
            return table->keys[idx];
        }
        idx = (idx + 1) % HASH_TABLE_CAPACITY;
    }
    return nullptr;
}

// 查找编号对应的整数值，未命中返回 -1。
int hash_table_find_value(const HashTable *table, const char *id)
{
    size_t start;
    size_t idx;
    size_t probe;

    if (table == nullptr || id == nullptr || id[0] == '\0' ||
        strlen(id) >= sizeof(table->keys[0])) {
        return -1;
    }
    start = (size_t)(hash_key(id) % HASH_TABLE_CAPACITY);
    idx = start;
    for (probe = 0; probe < HASH_TABLE_CAPACITY; ++probe) {
        if (table->used[idx] == 0) {
            return -1;
        }
        if (strcmp(table->keys[idx], id) == 0) {
            return table->values[idx];
        }
        idx = (idx + 1) % HASH_TABLE_CAPACITY;
    }
    return -1;
}

// 清空哈希表（不释放固定数组），可重复调用。
void hash_table_destroy(HashTable *table)
{
    if (table == nullptr) {
        return;
    }
    memset(table, 0, sizeof(*table));
}
