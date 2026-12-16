// src/static_list.cpp - 用数组模拟指针的静态链表座席池

#include "railsys.hpp"

#include <cstdio>
#include <cstring>

// 按指定容量初始化座席池，并把座席串成空闲链表。
void seat_init_layout(SeatPool *pool, int columns, int rows, int capacity)
{
    int i;
    int row;
    int column;
    int index = 0;

    if (columns < 0) {
        columns = 0;
    }
    if (rows < 0) {
        rows = 0;
    }
    if (capacity < 0) {
        capacity = 0;
    }
    if (capacity > SEAT_TOTAL) {
        capacity = SEAT_TOTAL;
    }

    for (i = 0; i < SEAT_TOTAL; ++i) {
        pool->slots[i].id[0] = '\0';
        pool->slots[i].used = 0;
        pool->slots[i].next = -1;
    }
    for (row = 1; row <= rows && index < capacity; ++row) {
        for (column = 0; column < columns && index < capacity;
             ++column) {
            {
                char text[16];
                size_t len;

                snprintf(text, sizeof(text), "%d%c",
                         row, (char)('A' + column));
                len = strlen(text);
                if (len >= sizeof(pool->slots[index].id)) {
                    len = sizeof(pool->slots[index].id) - 1;
                }
                memcpy(pool->slots[index].id, text, len);
                pool->slots[index].id[len] = '\0';
            }
            pool->slots[index].next =
                (index + 1 < capacity) ? index + 1 : -1;
            ++index;
        }
    }

    pool->capacity = capacity;
    pool->columns = columns;
    pool->rows = rows;
    pool->free_head = (capacity > 0) ? 0 : -1;
    pool->used_head = -1;
}

void seat_init_count(SeatPool *pool, int capacity)
{
    int columns = 5;
    int rows = (capacity + columns - 1) / columns;

    seat_init_layout(pool, columns, rows, capacity);
}

// 初始化座席池，默认使用 5 列 × 12 排、60 座布局。
void seat_init(SeatPool *pool)
{
    seat_init_layout(pool, 5, 12, 60);
}

// 将指定座席从空闲链表摘除并挂到已占用链表，成功返回 0。
int seat_mark_used(SeatPool *pool, const char *id)
{
    int index = -1;
    int previous = -1;
    int current;
    int i;

    for (i = 0; i < pool->capacity; ++i) {
        if (strcmp(pool->slots[i].id, id) == 0) {
            index = i;
            break;
        }
    }
    if (index == -1 || pool->slots[index].used != 0) {
        return -1;
    }

    current = pool->free_head;
    while (current != -1 && current != index) {
        previous = current;
        current = pool->slots[current].next;
    }
    if (current == -1) {
        return -1;
    }

    if (previous == -1) {
        pool->free_head = pool->slots[index].next;
    } else {
        pool->slots[previous].next = pool->slots[index].next;
    }

    pool->slots[index].used = 1;
    pool->slots[index].next = pool->used_head;
    pool->used_head = index;
    return 0;
}

// 从空闲链表头分配一个座席，成功返回 0，无空闲返回 -1。
int seat_alloc(SeatPool *pool, char *out_id)
{
    int index;
    Seat *seat;

    if (pool->free_head == -1) {
        return -1;
    }

    index = pool->free_head;
    seat = &pool->slots[index];
    pool->free_head = seat->next;
    seat->used = 1;
    seat->next = pool->used_head;
    pool->used_head = index;
    strcpy(out_id, seat->id);
    return 0;
}

// 按座席编号释放并挂回空闲链表，成功返回 0，找不到返回 -1。
int seat_free(SeatPool *pool, const char *id)
{
    int previous = -1;
    int index = pool->used_head;

    while (index != -1) {
        if (strcmp(pool->slots[index].id, id) == 0) {
            if (previous == -1) {
                pool->used_head = pool->slots[index].next;
            } else {
                pool->slots[previous].next = pool->slots[index].next;
            }
            pool->slots[index].used = 0;
            pool->slots[index].next = pool->free_head;
            pool->free_head = index;
            return 0;
        }
        previous = index;
        index = pool->slots[index].next;
    }

    return -1;
}

// 按已占用链表顺序打印全部已占用座席编号。
void seat_print(const SeatPool *pool)
{
    int index = pool->used_head;

    while (index != -1) {
        printf("%s\n", pool->slots[index].id);
        index = pool->slots[index].next;
    }
}