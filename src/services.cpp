// src/services.cpp - 车次、编组、车厢与座席的业务服务层

#include "railsys.hpp"

#include <cstring>

// 判断当前日期是否允许修改，不允许时写入错误文本。
static int require_editable(const RailsysState *state, RailsysError *error)
{
    if (!date_can_edit(state->current_date, state->today)) {
        railsys_error_set(error, "date is read-only: %s",
                          state->current_date);
        return -1;
    }
    return 0;
}

// 同时保存编组定义和当前日期的座席占用状态。
static int save_group_and_seats(RailsysState *state, RailsysError *error)
{
    if (group_save_state(state->groups, state->group_count, error) != 0) {
        return -1;
    }
    return seat_state_save(state->groups, state->group_count,
                           state->current_date, error);
}

// 统计当前日期下车次所有车厢的总座席、已占和空余数。
void service_train_seat_stats(const RailsysState *state,
                              const char *train_id,
                              TrainSeatStats *stats)
{
    int i;

    if (stats == nullptr) {
        return;
    }
    stats->total = 0;
    stats->occupied = 0;
    stats->free = 0;
    for (i = 0; i < state->group_count; ++i) {
        const Group *group = &state->groups[i];
        const Coach *coach;

        if (strcmp(group->train_id, train_id) != 0) {
            continue;
        }
        for (coach = group->head; coach != nullptr;
             coach = coach->next) {
            int j;

            stats->total += coach->seats.capacity;
            for (j = 0; j < coach->seats.capacity; ++j) {
                if (coach->seats.slots[j].used != 0) {
                    ++stats->occupied;
                }
            }
        }
        break;
    }
    stats->free = stats->total - stats->occupied;
}

// 新增车次并保存状态，成功返回 0。
int service_train_add(RailsysState *state, const Train *train,
                      RailsysError *error)
{
    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    if (seqlist_add(&state->trains, train) != 0) {
        railsys_error_set(error, "train storage is full");
        return -1;
    }
    return train_state_save(state, error);
}

// 修改指定车次并保存状态，成功返回 0。
int service_train_update(RailsysState *state, const char *id,
                         const Train *updated, RailsysError *error)
{
    Train *target;

    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    target = seqlist_find_by_id(&state->trains, id);
    if (target == nullptr) {
        railsys_error_set(error, "train not found: %s", id);
        return -1;
    }
    *target = *updated;
    return train_state_save(state, error);
}

// 删除指定车次并保存状态，成功返回 0。
int service_train_del(RailsysState *state, const char *id,
                      RailsysError *error)
{
    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    if (seqlist_del_by_id(&state->trains, id) != 0) {
        railsys_error_set(error, "train not found: %s", id);
        return -1;
    }
    return train_state_save(state, error);
}

// 新建编组（自动 C1）并保存编组/座席状态，成功返回 0。
int service_group_create(RailsysState *state, const char *train_id,
                         int seat_count, RailsysError *error)
{
    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    if (seat_count < 1 || seat_count > SEAT_TOTAL) {
        railsys_error_set(error, "seat count must be 1-%d", SEAT_TOTAL);
        return -1;
    }
    if (group_find(state->groups, state->group_count, train_id) != nullptr) {
        railsys_error_set(error, "group already exists: %s", train_id);
        return -1;
    }
    if (group_create_train(state->groups, &state->group_count, train_id,
                           seat_count) != 0) {
        railsys_error_set(error, "group storage is full");
        return -1;
    }
    return save_group_and_seats(state, error);
}

// 向已有编组追加车厢并保存状态，成功返回 0。
int service_group_add_coach(RailsysState *state, const char *train_id,
                            const char *coach_id, int seat_count,
                            RailsysError *error)
{
    Group *group;

    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    if (seat_count < 1 || seat_count > SEAT_TOTAL) {
        railsys_error_set(error, "seat count must be 1-%d", SEAT_TOTAL);
        return -1;
    }
    group = group_find(state->groups, state->group_count, train_id);
    if (group == nullptr) {
        railsys_error_set(error, "group not found: %s", train_id);
        return -1;
    }
    if (group_find_coach(group, coach_id) != nullptr) {
        railsys_error_set(error, "coach already exists: %s", coach_id);
        return -1;
    }
    if (group_add_coach(state->groups, &state->group_count, train_id,
                        coach_id, seat_count) != 0) {
        railsys_error_set(error, "cannot add coach: %s", coach_id);
        return -1;
    }
    return save_group_and_seats(state, error);
}

// 删除车厢并保存状态，成功返回 0。
int service_group_del_coach(RailsysState *state, const char *train_id,
                            const char *coach_id, RailsysError *error)
{
    Group *group;

    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    group = group_find(state->groups, state->group_count, train_id);
    if (group == nullptr) {
        railsys_error_set(error, "group not found: %s", train_id);
        return -1;
    }
    if (group_find_coach(group, coach_id) == nullptr) {
        railsys_error_set(error, "coach not found: %s", coach_id);
        return -1;
    }
    if (group_del_coach(state->groups, &state->group_count, train_id,
                        coach_id) != 0) {
        railsys_error_set(error, "cannot delete coach: %s", coach_id);
        return -1;
    }
    if (seat_state_purge_coach(train_id, coach_id, error) != 0) {
        return -1;
    }
    return save_group_and_seats(state, error);
}

// 从指定车厢分配 up to count 个座席，并保存座席状态。
int service_seat_alloc(RailsysState *state, const char *train_id,
                       const char *coach_id, int count, char ids[][8],
                       int max_ids, int *allocated, RailsysError *error)
{
    Group *group;
    Coach *coach;
    int limit;
    int i;

    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    if (count <= 0 || ids == nullptr || allocated == nullptr ||
        max_ids <= 0) {
        railsys_error_set(error, "invalid seat allocation request");
        return -1;
    }
    *allocated = 0;

    group = group_find(state->groups, state->group_count, train_id);
    if (group == nullptr) {
        railsys_error_set(error, "group not found: %s", train_id);
        return -1;
    }
    coach = group_find_coach(group, coach_id);
    if (coach == nullptr) {
        railsys_error_set(error, "coach not found: %s", coach_id);
        return -1;
    }

    limit = count;
    if (limit > max_ids) {
        limit = max_ids;
    }
    if (limit > coach->seats.capacity) {
        limit = coach->seats.capacity;
    }
    for (i = 0; i < limit; ++i) {
        if (seat_alloc(&coach->seats, ids[*allocated]) != 0) {
            break;
        }
        ++(*allocated);
    }

    return seat_state_save(state->groups, state->group_count,
                           state->current_date, error);
}

// 释放指定车厢中的座席并保存状态，成功返回 0。
int service_seat_free(RailsysState *state, const char *train_id,
                      const char *coach_id, const char *seat_id,
                      RailsysError *error)
{
    Group *group;
    Coach *coach;

    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    group = group_find(state->groups, state->group_count, train_id);
    if (group == nullptr) {
        railsys_error_set(error, "group not found: %s", train_id);
        return -1;
    }
    coach = group_find_coach(group, coach_id);
    if (coach == nullptr) {
        railsys_error_set(error, "coach not found: %s", coach_id);
        return -1;
    }
    if (seat_free(&coach->seats, seat_id) != 0) {
        railsys_error_set(error, "seat not found: %s", seat_id);
        return -1;
    }
    return seat_state_save(state->groups, state->group_count,
                           state->current_date, error);
}