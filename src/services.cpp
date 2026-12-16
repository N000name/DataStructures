// src/services.cpp - 车次、编组、车厢与座席的业务服务层

#include "railsys.hpp"

#include <cstdio>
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

// 判断当前日期是否已创建指定车次。
static int require_train_created(const RailsysState *state,
                                 const char *train_id,
                                 RailsysError *error)
{
    int i;

    for (i = 0; i < state->trains.length; ++i) {
        if (strcmp(state->trains.data[i].id, train_id) == 0) {
            return 0;
        }
    }
    railsys_error_set(error, "train not created on this date: %s",
                      train_id);
    return -1;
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

// 校验车次站点和当前站规则。
static int validate_train_stations(const RailsysState *state,
                                   const Train *train,
                                   RailsysError *error)
{
    if (station_find(&state->stations, train->from) == nullptr) {
        railsys_error_set(error, "unknown origin station: %s",
                          train->from);
        return -1;
    }
    if (station_find(&state->stations, train->to) == nullptr) {
        railsys_error_set(error, "unknown destination station: %s",
                          train->to);
        return -1;
    }
    if (station_find(&state->stations, train->current_station) == nullptr) {
        railsys_error_set(error, "unknown current station: %s",
                          train->current_station);
        return -1;
    }
    if (strcmp(train->from, train->to) == 0) {
        railsys_error_set(error,
                          "destination must differ from origin: %s",
                          train->from);
        return -1;
    }
    if (strcmp(train->from, train->current_station) != 0) {
        railsys_error_set(error,
                          "current station must equal origin: %s != %s",
                          train->current_station, train->from);
        return -1;
    }
    return 0;
}

// 新增车次并保存状态，成功返回 0。
int service_train_add(RailsysState *state, const Train *train,
                      RailsysError *error)
{
    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    if (validate_train_stations(state, train, error) != 0) {
        return -1;
    }
    if (seqlist_find_by_id(&state->trains, train->id) != nullptr) {
        railsys_error_set(error, "train already exists: %s", train->id);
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

// 新建编组（自动 C1，固定 60 座）并保存状态，成功返回 0。
int service_group_create(RailsysState *state, const char *train_id,
                         const char *type_id, RailsysError *error)
{
    railsys_error_clear(error);
    if (coach_type_find(&state->coach_types, type_id) == nullptr) {
        railsys_error_set(error, "unknown coach type: %s", type_id);
        return -1;
    }
    if (require_editable(state, error) != 0) {
        return -1;
    }
    if (require_train_created(state, train_id, error) != 0) {
        return -1;
    }
    if (group_find(state->groups, state->group_count, train_id) != nullptr) {
        railsys_error_set(error, "group already exists: %s", train_id);
        return -1;
    }
    if (group_create_train(state->groups, &state->group_count,
                           train_id, type_id,
                           &state->coach_types) != 0) {
        railsys_error_set(error, "group storage is full");
        return -1;
    }
    return save_group_and_seats(state, error);
}

// 向已有编组追加固定 60 座车厢并保存状态，成功返回 0。
int service_group_add_coach(RailsysState *state, const char *train_id,
                            const char *coach_id, const char *type_id,
                            RailsysError *error)
{
    Group *group;

    railsys_error_clear(error);
    if (coach_type_find(&state->coach_types, type_id) == nullptr) {
        railsys_error_set(error, "unknown coach type: %s", type_id);
        return -1;
    }
    if (require_editable(state, error) != 0) {
        return -1;
    }
    if (require_train_created(state, train_id, error) != 0) {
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
                        coach_id, type_id,
                        &state->coach_types) != 0) {
        railsys_error_set(error, "cannot add coach: %s", coach_id);
        return -1;
    }
    return save_group_and_seats(state, error);
}

// 修改已有车厢类型，并清空该车厢在各日期的座席。
int service_group_update_coach_type(RailsysState *state,
                                    const char *train_id,
                                    const char *coach_id,
                                    const char *type_id,
                                    RailsysError *error)
{
    Group *group;
    Coach *coach;
    const CoachType *type;

    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    if (require_train_created(state, train_id, error) != 0) {
        return -1;
    }
    type = coach_type_find(&state->coach_types, type_id);
    if (type == nullptr) {
        railsys_error_set(error, "unknown coach type: %s", type_id);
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
    snprintf(coach->type_id, sizeof(coach->type_id), "%s", type->id);
    coach->columns = type->columns;
    coach->rows = type->rows;
    seat_init_layout(&coach->seats, type->columns, type->rows,
                     type->capacity);
    if (seat_state_purge_coach(train_id, coach_id, error) != 0) {
        return -1;
    }
    return save_group_and_seats(state, error);
}

// 弹出栈顶车厢并保存状态。
int service_group_pop_coach(RailsysState *state, const char *train_id,
                            char *popped_id, size_t popped_size,
                            RailsysError *error)
{
    RailsysError purge_error;
    Group *group;

    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    if (require_train_created(state, train_id, error) != 0) {
        return -1;
    }
    group = group_find(state->groups, state->group_count, train_id);
    if (group == nullptr || group->tail == nullptr) {
        railsys_error_set(error, "group not found: %s", train_id);
        return -1;
    }
    if (popped_id != nullptr && popped_size > 0) {
        snprintf(popped_id, popped_size, "%s", group->tail->id);
    }
    if (group_pop_coach(state->groups, &state->group_count, train_id,
                        nullptr, 0) != 0) {
        railsys_error_set(error, "cannot pop coach");
        return -1;
    }
    if (popped_id != nullptr && popped_id[0] != '\0') {
        if (seat_state_purge_coach(train_id, popped_id,
                                   &purge_error) != 0) {
            *error = purge_error;
            return -1;
        }
    }
    return save_group_and_seats(state, error);
}

// 为当前编组追加一名测试乘客并保存。
int service_passenger_add_test(RailsysState *state,
                               const char *train_id,
                               const char *coach_id,
                               RailsysError *error)
{
    Group *group;
    Passenger *passenger;
    int number;

    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    if (require_train_created(state, train_id, error) != 0) {
        return -1;
    }
    group = group_find(state->groups, state->group_count, train_id);
    if (group == nullptr) {
        railsys_error_set(error, "group not found: %s", train_id);
        return -1;
    }
    if (state->passengers.length >= MAX_PASSENGERS) {
        railsys_error_set(error, "passenger storage is full");
        return -1;
    }
    if (coach_id == nullptr || coach_id[0] == '\0') {
        if (group->head == nullptr) {
            railsys_error_set(error, "group has no coach: %s", train_id);
            return -1;
        }
        coach_id = group->head->id;
    } else if (group_find_coach(group, coach_id) == nullptr) {
        railsys_error_set(error, "coach not found: %s", coach_id);
        return -1;
    }

    number = state->passengers.length + 1;
    passenger = &state->passengers.data[state->passengers.length];
    memset(passenger, 0, sizeof(*passenger));
    snprintf(passenger->train_id, sizeof(passenger->train_id), "%s",
             train_id);
    snprintf(passenger->coach_id, sizeof(passenger->coach_id), "%s",
             coach_id);
    snprintf(passenger->seat_id, sizeof(passenger->seat_id), "%s", "1A");
    passenger->name[0] = '\0';
    passenger->id_number[0] = '\0';
    passenger->contact[0] = '\0';
    (void)number;
    ++state->passengers.length;
    return passenger_state_save(&state->passengers,
                                state->current_date, error);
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
    if (require_train_created(state, train_id, error) != 0) {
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
    if (require_train_created(state, train_id, error) != 0) {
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

// 分配指定车厢中的指定座席，成功返回 0。
int service_seat_alloc_selected(RailsysState *state, const char *train_id,
                                const char *coach_id, const char *seat_id,
                                RailsysError *error)
{
    Group *group;
    Coach *coach;

    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    if (require_train_created(state, train_id, error) != 0) {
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
    if (seat_mark_used(&coach->seats, seat_id) != 0) {
        railsys_error_set(error,
                          "seat not found or already occupied: %s",
                          seat_id);
        return -1;
    }
    return seat_state_save(state->groups, state->group_count,
                           state->current_date, error);
}

// 清空指定车厢在当前日期的全部座席占用。
int service_seat_clear_coach(RailsysState *state, const char *train_id,
                             const char *coach_id, int *cleared,
                             RailsysError *error)
{
    Group *group;
    Coach *coach;
    int i;
    int released = 0;

    railsys_error_clear(error);
    if (cleared != nullptr) {
        *cleared = 0;
    }
    if (require_editable(state, error) != 0) {
        return -1;
    }
    if (require_train_created(state, train_id, error) != 0) {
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
    for (i = 0; i < coach->seats.capacity; ++i) {
        if (coach->seats.slots[i].used != 0) {
            (void)seat_free(&coach->seats, coach->seats.slots[i].id);
            ++released;
        }
    }
    if (save_group_and_seats(state, error) != 0) {
        return -1;
    }
    if (cleared != nullptr) {
        *cleared = released;
    }
    return 0;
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
    if (require_train_created(state, train_id, error) != 0) {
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