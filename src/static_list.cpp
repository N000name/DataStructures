// src/static_list.cpp - 用数组模拟指针的静态链表座席池

#include "railsys.hpp"

#include <cstdio>
#include <cstring>

// 初始化座席池，把所有座席串成空闲链表。
void seat_init(SeatPool *pool)
{
    int i;

    for (i = 0; i < SEAT_TOTAL; ++i) {
        snprintf(pool->slots[i].id, sizeof(pool->slots[i].id),
                 "S%02d", i + 1);
        pool->slots[i].next = i + 1;
        pool->slots[i].used = 0;
    }
    pool->slots[SEAT_TOTAL - 1].next = -1;
    pool->free_head = 0;
    pool->used_head = -1;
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