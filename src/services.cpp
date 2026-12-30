// src/services.cpp - 车次、编组、车厢与座席的业务服务层

#include "railsys.hpp"

#include <cstdio>
#include <ctime>
#include <cstring>

// 为指定车次按首字母套用模板编组（若不存在则创建）。
static int ensure_group_for_train(RailsysState *state,
                                  const char *train_id,
                                  RailsysError *error);

// 判断列车是否已完成编组（存在编组且至少一节车厢）。
static int train_has_formation(const RailsysState *state,
                               const char *train_id)
{
    Group *g = group_find((Group *)state->groups, state->group_count,
                          train_id);

    return g != nullptr && g->head != nullptr;
}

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

// 解析 HH:MM 为分钟，失败返回 -1。
static int parse_hhmm(const char *text)
{
    int hour;
    int minute;

    if (text == nullptr || strlen(text) < 5 || text[2] != ':') {
        return -1;
    }
    hour = (text[0] - '0') * 10 + (text[1] - '0');
    minute = (text[3] - '0') * 10 + (text[4] - '0');
    if (hour < 0 || hour > 23 || minute < 0 || minute > 59) {
        return -1;
    }
    return hour * 60 + minute;
}

// 判断车次当前是否正在运行。
static int train_is_running(const RailsysState *state,
                            const Train *train)
{
    time_t now = time(nullptr);
    struct tm tm_value;
    int now_min;
    int depart;
    int arrive;

    if (strcmp(state->current_date, state->today) != 0) {
        return 0;
    }
    if (localtime_r(&now, &tm_value) == nullptr) {
        return 0;
    }
    now_min = tm_value.tm_hour * 60 + tm_value.tm_min;
    depart = parse_hhmm(train->depart);
    arrive = parse_hhmm(train->arrive);
    if (depart < 0 || arrive < 0) {
        return 0;
    }
    if (strcmp(train->depart, train->arrive) > 0) {
        arrive += 24 * 60;
    }
    return now_min >= depart && now_min < arrive;
}

// 编组可随时修改，仅当车次正在运行时拒绝。
static int require_group_editable(const RailsysState *state,
                                  const char *train_id,
                                  RailsysError *error)
{
    int i;

    for (i = 0; i < state->trains.length; ++i) {
        if (strcmp(state->trains.data[i].id, train_id) == 0) {
            if (train_is_running(state, &state->trains.data[i])) {
                railsys_error_set(error,
                                  "train is running, formation locked: %s",
                                  train_id);
                return -1;
            }
            return 0;
        }
    }
    return 0;
}

// 判断当前日期是否已创建指定车次。
static int require_train_created(const RailsysState *state,
                                 const char *train_id,
                                 RailsysError *error)
{
    if (train_index_lookup(state, train_id) != nullptr) {
        return 0;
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
    if (station_hash_find(state, train->from) == nullptr) {
        railsys_error_set(error, "unknown origin station: %s",
                          train->from);
        return -1;
    }
    if (station_hash_find(state, train->to) == nullptr) {
        railsys_error_set(error, "unknown destination station: %s",
                          train->to);
        return -1;
    }
    if (station_hash_find(state, train->current_station) == nullptr) {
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

// 校验起终点能否作为始发终到站，并规划路线。
static int prepare_train_route(const RailsysState *state, Train *train,
                               RailsysError *error)
{
    if (state->rail_lines.length == 0) {
        return 0;
    }
    if (!rail_station_allowed_terminal(state, train->from)) {
        railsys_error_set(error,
                          "origin station not allowed: %s", train->from);
        return -1;
    }
    if (!rail_station_allowed_terminal(state, train->to)) {
        railsys_error_set(error,
                          "destination station not allowed: %s",
                          train->to);
        return -1;
    }
    return route_plan_train(state, train, error);
}

// 新增车次并保存状态，成功返回 0。
int service_train_add(RailsysState *state, const Train *train,
                      RailsysError *error)
{
    Train actual = *train;
    int picked = 0;
    const DailyPlanService *plan = nullptr;
    int i;

    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    for (i = 0; i < state->daily_plan.length; ++i) {
        if (strcmp(state->daily_plan.data[i].id, actual.id) == 0) {
            plan = &state->daily_plan.data[i];
            break;
        }
    }
    if (state->rail_lines.length > 0 && actual.to[0] == '\0') {
        if (plan != nullptr) {
            snprintf(actual.to, sizeof(actual.to), "%s", plan->to);
        } else if (station_route_take(&state->station_routes,
                                      actual.from, actual.id[0],
                                      actual.to,
                                      sizeof(actual.to)) != 0) {
            railsys_error_set(error,
                              "no route pool for %s/%c", actual.from,
                              actual.id[0]);
            return -1;
        }
        picked = 1;
    }
    if (validate_train_stations(state, &actual, error) != 0) {
        return -1;
    }
    if (plan != nullptr && plan->stop_count > 0) {
        const char *stops[MAX_ROUTE_STOPS];
        int k;

        for (k = 0; k < plan->stop_count; ++k) {
            stops[k] = plan->stops[k];
        }
        if (route_plan_explicit(state, &actual, stops,
                                plan->stop_count, error) != 0) {
            return -1;
        }
    } else if (prepare_train_route(state, &actual, error) != 0) {
        return -1;
    }
    if (train_index_lookup(state, actual.id) != nullptr) {
        railsys_error_set(error, "train already exists: %s", actual.id);
        return -1;
    }
    if (seqlist_add(&state->trains, &actual) != 0) {
        railsys_error_set(error, "train storage is full");
        return -1;
    }
    if (train_index_add_id(state, actual.id,
                           state->trains.length - 1) != 0) {
        railsys_error_set(error, "cannot update train index");
        return -1;
    }
    if (train_state_save(state, error) != 0) {
        return -1;
    }
    if (route_state_save(state, error) != 0) {
        return -1;
    }
    if (picked != 0) {
        (void)rotation_save(&state->station_routes, error);
    }
    return 0;
}

// 修改指定车次并保存状态，成功返回 0。
int service_train_update(RailsysState *state, const char *id,
                         const Train *updated, RailsysError *error)
{
    Train *target;
    Train actual = *updated;

    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    target = train_index_lookup_mut(state, id);
    if (target == nullptr) {
        railsys_error_set(error, "train not found: %s", id);
        return -1;
    }
    if (validate_train_stations(state, &actual, error) != 0) {
        return -1;
    }
    if (prepare_train_route(state, &actual, error) != 0) {
        return -1;
    }
    if (strcmp(target->from, actual.from) != 0 ||
        strcmp(target->to, actual.to) != 0) {
        int i;
        int has_record = 0;

        for (i = 0; i < state->passengers.length; ++i) {
            if (strcmp(state->passengers.data[i].train_id, id) == 0) {
                has_record = 1;
            }
        }
        for (i = 0; i < state->bookings.length; ++i) {
            if (strcmp(state->bookings.data[i].train_id, id) == 0) {
                has_record = 1;
            }
        }
        if (has_record != 0) {
            railsys_error_set(
                error,
                "train has tickets, cannot change route: %s", id);
            return -1;
        }
    }
    *target = actual;
    if (train_state_save(state, error) != 0) {
        return -1;
    }
    return route_state_save(state, error);
}

// 删除指定车次并保存状态，成功返回 0。
int service_train_del(RailsysState *state, const char *id,
                      RailsysError *error)
{
    Group *group;
    int i;
    int kept;

    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    if (train_index_lookup(state, id) == nullptr) {
        railsys_error_set(error, "train not found: %s", id);
        return -1;
    }
    /* 清理该车次的座席占用、区间记录与乘客 */
    group = group_find(state->groups, state->group_count, id);
    if (group != nullptr) {
        Coach *coach;

        for (coach = group->head; coach != nullptr; coach = coach->next) {
            int slot;

            for (slot = 0; slot < coach->seats.capacity; ++slot) {
                if (coach->seats.slots[slot].used != 0) {
                    (void)seat_free(&coach->seats,
                                    coach->seats.slots[slot].id);
                }
            }
        }
    }
    kept = 0;
    for (i = 0; i < state->bookings.length; ++i) {
        if (strcmp(state->bookings.data[i].train_id, id) != 0) {
            state->bookings.data[kept++] = state->bookings.data[i];
        }
    }
    state->bookings.length = kept;
    kept = 0;
    for (i = 0; i < state->passengers.length; ++i) {
        if (strcmp(state->passengers.data[i].train_id, id) != 0) {
            state->passengers.data[kept++] = state->passengers.data[i];
        }
    }
    state->passengers.length = kept;
    if (seqlist_del_by_id(&state->trains, id) != 0) {
        railsys_error_set(error, "train not found: %s", id);
        return -1;
    }
    train_index_rebuild(state);
    if (train_state_save(state, error) != 0 ||
        route_state_save(state, error) != 0 ||
        booking_state_save(&state->bookings, state->current_date,
                           error) != 0 ||
        passenger_state_save(&state->passengers, state->current_date,
                             error) != 0 ||
        seat_state_save(state->groups, state->group_count,
                        state->current_date, error) != 0) {
        return -1;
    }
    return 0;
}

// 一键从全部模板开行当天车次。
// 判断现有车次是否与某条每日计划路线的经停序列一致。
static int train_matches_daily_route(const Train *train,
                                     const DailyPlanService *plan)
{
    int k;

    if (plan->stop_count <= 0) {
        return strcmp(train->from, plan->from) == 0 &&
               strcmp(train->to, plan->to) == 0;
    }
    if (train->stop_count != plan->stop_count) {
        return 0;
    }
    for (k = 0; k < plan->stop_count; ++k) {
        if (strcmp(train->stop_station[k], plan->stops[k]) != 0) {
            return 0;
        }
    }
    return 1;
}

// 查找一条每日计划路线的同区间反向计划路线下标，找不到返回 -1。
static int daily_plan_pair_index(const RailsysState *state,
                                 int plan_index)
{
    const DailyPlanService *plan;
    int i;

    if (state == nullptr || plan_index < 0 ||
        plan_index >= state->daily_plan.length) {
        return -1;
    }
    plan = &state->daily_plan.data[plan_index];
    for (i = 0; i < state->daily_plan.length; ++i) {
        const DailyPlanService *other = &state->daily_plan.data[i];

        if (i == plan_index) {
            continue;
        }
        if (strcmp(other->from, plan->to) == 0 &&
            strcmp(other->to, plan->from) == 0) {
            return i;
        }
    }
    return -1;
}

// 某条每日计划路线在指定日期应执行的基础列车编号。
int daily_plan_expected_train(const RailsysState *state, int plan_index,
                              const char *date, char out_id[16])
{
    const DailyPlanService *plan;
    int day;

    if (state == nullptr || out_id == nullptr || plan_index < 0 ||
        plan_index >= state->daily_plan.length) {
        return -1;
    }
    day = date_plan_day(date);
    if (day < 0) {
        day = 0;
    }
    plan = &state->daily_plan.data[plan_index];
    if (day == 1) {
        int pair = daily_plan_pair_index(state, plan_index);

        if (pair >= 0) {
            snprintf(out_id, 16, "%s", state->daily_plan.data[pair].id);
            return 0;
        }
    }
    snprintf(out_id, 16, "%s", plan->id);
    return 0;
}

// 某些列车模板在 A/B 日交替运行时的实际当前站。
int daily_template_station(const RailsysState *state, const char *train_id,
                           const char *date, char out_station[32])
{
    const Train *tpl;
    int day;
    int i;

    if (state == nullptr || train_id == nullptr ||
        out_station == nullptr) {
        return -1;
    }
    tpl = seqlist_find_by_id((SeqList *)&state->templates, train_id);
    if (tpl == nullptr) {
        return -1;
    }
    snprintf(out_station, 32, "%s", tpl->current_station);
    day = date_plan_day(date);
    if (day < 0) {
        day = 0;
    }
    if (day == 1) {
        for (i = 0; i < state->daily_plan.length; ++i) {
            const DailyPlanService *plan = &state->daily_plan.data[i];

            if (strcmp(plan->id, train_id) == 0) {
                if (plan->to[0] != '\0') {
                    snprintf(out_station, 32, "%s", plan->to);
                }
                break;
            }
        }
    }
    return 0;
}

// 判断模板编号是否为每日计划中的基础列车。
static int is_daily_plan_train(const RailsysState *state, const char *id)
{
    int i;

    for (i = 0; i < state->daily_plan.length; ++i) {
        if (strcmp(state->daily_plan.data[i].id, id) == 0) {
            return 1;
        }
    }
    return 0;
}

// 列车模板在某日期是否位于指定出发站且尚未被占用。
static int template_available_for_route(const RailsysState *state,
                                        const char *template_id,
                                        const char *from,
                                        const char *date)
{
    char station[32];

    if (seqlist_find_by_id((SeqList *)&state->templates, template_id) ==
        nullptr) {
        return 0;
    }
    if (daily_template_station(state, template_id, date, station) != 0) {
        return 0;
    }
    if (strcmp(station, from) != 0) {
        return 0;
    }
    if (train_index_lookup(state, template_id) != nullptr) {
        return 0;
    }
    return 1;
}

// 为一条每日计划路线选择在该日期可执行的列车：
// 1) 优先 A/B 日对应的基础列车（A 日 plan.id，B 日同区间对向列车）；
// 2) 同字头空闲备用列车（非每日计划模板）；
// 3) 同字头空闲列车；
// 4) 任意空闲备用列车；
// 5) 任意位于出发站且未占用的列车。
static int choose_template_for_route(const RailsysState *state,
                                     const DailyPlanService *plan,
                                     int plan_index,
                                     int require_formation,
                                     const char *date,
                                     char out_id[16])
{
    char expected[16];
    int i;

    if (daily_plan_expected_train(state, plan_index, date, expected) ==
            0 &&
        template_available_for_route(state, expected, plan->from, date) &&
        (require_formation == 0 ||
         train_has_formation(state, expected))) {
        snprintf(out_id, 16, "%s", expected);
        return 1;
    }
    for (i = 0; i < state->templates.length; ++i) {
        const Train *tpl = &state->templates.data[i];

        if (tpl->id[0] != plan->id[0] ||
            is_daily_plan_train(state, tpl->id)) {
            continue;
        }
        if (template_available_for_route(state, tpl->id, plan->from,
                                         date) &&
            (require_formation == 0 ||
             train_has_formation(state, tpl->id))) {
            snprintf(out_id, 16, "%s", tpl->id);
            return 1;
        }
    }
    for (i = 0; i < state->templates.length; ++i) {
        const Train *tpl = &state->templates.data[i];

        if (tpl->id[0] != plan->id[0]) {
            continue;
        }
        if (template_available_for_route(state, tpl->id, plan->from,
                                         date) &&
            (require_formation == 0 ||
             train_has_formation(state, tpl->id))) {
            snprintf(out_id, 16, "%s", tpl->id);
            return 1;
        }
    }
    for (i = 0; i < state->templates.length; ++i) {
        const Train *tpl = &state->templates.data[i];

        if (is_daily_plan_train(state, tpl->id)) {
            continue;
        }
        if (template_available_for_route(state, tpl->id, plan->from,
                                         date) &&
            (require_formation == 0 ||
             train_has_formation(state, tpl->id))) {
            snprintf(out_id, 16, "%s", tpl->id);
            return 1;
        }
    }
    for (i = 0; i < state->templates.length; ++i) {
        const Train *tpl = &state->templates.data[i];

        if (template_available_for_route(state, tpl->id, plan->from,
                                         date) &&
            (require_formation == 0 ||
             train_has_formation(state, tpl->id))) {
            snprintf(out_id, 16, "%s", tpl->id);
            return 1;
        }
    }
    return 0;
}

// 用指定列车与每日计划路线创建当天车次（自动建编组）。
static int create_train_on_plan_with_template(
    RailsysState *state, const DailyPlanService *plan,
    const char *train_id, int auto_create_formation,
    RailsysError *error)
{
    Train actual;
    const char *stops[MAX_ROUTE_STOPS];
    int k;

    memset(&actual, 0, sizeof(actual));
    snprintf(actual.id, sizeof(actual.id), "%s", train_id);
    snprintf(actual.from, sizeof(actual.from), "%s", plan->from);
    snprintf(actual.to, sizeof(actual.to), "%s", plan->to);
    snprintf(actual.depart, sizeof(actual.depart), "%s", plan->depart);
    snprintf(actual.current_station, sizeof(actual.current_station),
             "%s", plan->from);
    if (!rail_station_allowed_terminal(state, actual.from) ||
        !rail_station_allowed_terminal(state, actual.to)) {
        railsys_error_set(error,
                          "daily plan endpoint not allowed: %s %s->%s",
                          actual.id, actual.from, actual.to);
        return -1;
    }
    if (plan->stop_count > 0) {
        for (k = 0; k < plan->stop_count; ++k) {
            stops[k] = plan->stops[k];
        }
        if (route_plan_explicit(state, &actual, stops,
                                plan->stop_count, error) != 0) {
            return -1;
        }
    } else if (route_plan_train(state, &actual, error) != 0) {
        return -1;
    }
    if (auto_create_formation == 0 &&
        !train_has_formation(state, train_id)) {
        railsys_error_set(error, "列车 %s 尚未编组，无法发车", train_id);
        return -1;
    }
    if (seqlist_add(&state->trains, &actual) != 0) {
        railsys_error_set(error, "train storage is full");
        return -1;
    }
    if (train_index_add_id(state, actual.id,
                           state->trains.length - 1) != 0) {
        railsys_error_set(error, "cannot update train index");
        return -1;
    }
    if (auto_create_formation != 0 &&
        ensure_group_for_train(state, train_id, error) != 0) {
        return -1;
    }
    return 0;
}

// 按每日计划路线逐条调度可用列车，统计开行/跳过/缺车数量。
static int dispatch_daily_routes(RailsysState *state, int *created,
                                 int *skipped, int *missing,
                                 int auto_create_formation,
                                 RailsysError *error)
{
    int made = 0;
    int skip = 0;
    int miss = 0;
    int i;

    if (created != nullptr) {
        *created = 0;
    }
    if (skipped != nullptr) {
        *skipped = 0;
    }
    if (missing != nullptr) {
        *missing = 0;
    }
    for (i = 0; i < state->daily_plan.length; ++i) {
        const DailyPlanService *plan = &state->daily_plan.data[i];
        char chosen[16];
        int covered = 0;
        int t;

        for (t = 0; t < state->trains.length; ++t) {
            if (train_matches_daily_route(&state->trains.data[t],
                                          plan)) {
                covered = 1;
                break;
            }
        }
        if (covered) {
            ++skip;
            continue;
        }
        if (!choose_template_for_route(
                state, plan, i, auto_create_formation == 0 ? 1 : 0,
                state->current_date, chosen)) {
            ++miss;
            continue;
        }
        if (create_train_on_plan_with_template(
                state, plan, chosen, auto_create_formation, error) != 0) {
            return -1;
        }
        ++made;
    }
    if (created != nullptr) {
        *created = made;
    }
    if (skipped != nullptr) {
        *skipped = skip;
    }
    if (missing != nullptr) {
        *missing = miss;
    }
    return 0;
}

// 一键开行每日计划路线。
int service_create_all_trains(RailsysState *state, int *created,
                              int *skipped, int *missing,
                              RailsysError *error)
{
    int made = 0;
    int skip = 0;
    int miss = 0;

    railsys_error_clear(error);
    if (created != nullptr) {
        *created = 0;
    }
    if (skipped != nullptr) {
        *skipped = 0;
    }
    if (missing != nullptr) {
        *missing = 0;
    }
    if (require_editable(state, error) != 0) {
        return -1;
    }
    if (state->daily_plan.length == 0) {
        railsys_error_set(error, "daily plan data missing");
        return -1;
    }
    if (state->rail_lines.length == 0) {
        railsys_error_set(error, "rail line data missing");
        return -1;
    }
    if (dispatch_daily_routes(state, &made, &skip, &miss, 0, error) != 0) {
        return -1;
    }
    if (train_state_save(state, error) != 0 ||
        route_state_save(state, error) != 0 ||
        group_save_state(state->groups, state->group_count, error) != 0 ||
        seat_state_save(state->groups, state->group_count,
                        state->current_date, error) != 0) {
        return -1;
    }
    if (created != nullptr) {
        *created = made;
    }
    if (skipped != nullptr) {
        *skipped = skip;
    }
    if (missing != nullptr) {
        *missing = miss;
    }
    return 0;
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
    if (require_group_editable(state, train_id, error) != 0) {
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
    if (require_group_editable(state, train_id, error) != 0) {
        return -1;
    }
    group = group_find(state->groups, state->group_count, train_id);
    if (group == nullptr) {
        railsys_error_set(error, "group not found: %s", train_id);
        return -1;
    }
    {
        char auto_id[16];

        if (coach_id == nullptr || coach_id[0] == '\0') {
            group_format_coach_id(
                group_next_coach_number(group), auto_id,
                sizeof(auto_id));
            coach_id = auto_id;
        }
        if (group_find_coach(group, coach_id) != nullptr) {
            railsys_error_set(error, "coach already exists: %s",
                              coach_id);
            return -1;
        }
        if (group_add_coach(state->groups, &state->group_count,
                            train_id, coach_id, type_id,
                            &state->coach_types) != 0) {
            railsys_error_set(error, "cannot add coach: %s", coach_id);
            return -1;
        }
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
    if (require_group_editable(state, train_id, error) != 0) {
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
    if (require_group_editable(state, train_id, error) != 0) {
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

// 校验身份证号码：18 位，前 17 位为数字，末位为数字或 X。
int passenger_validate_id(const char *id_number, RailsysError *error)
{
    int i;

    if (id_number == nullptr || strlen(id_number) != 18) {
        railsys_error_set(error, "身份证号码格式错误（应为 18 位）");
        return -1;
    }
    for (i = 0; i < 17; ++i) {
        if (id_number[i] < '0' || id_number[i] > '9') {
            railsys_error_set(error,
                              "身份证号码格式错误（前 17 位应为数字）");
            return -1;
        }
    }
    if (!((id_number[17] >= '0' && id_number[17] <= '9') ||
          id_number[17] == 'X' || id_number[17] == 'x')) {
        railsys_error_set(error,
                          "身份证号码格式错误（末位应为数字或 X）");
        return -1;
    }
    return 0;
}

// 校验手机号码：11 位数字，以 1 开头，第二位为 3-9。
int passenger_validate_phone(const char *phone, RailsysError *error)
{
    int i;

    if (phone == nullptr || strlen(phone) != 11) {
        railsys_error_set(error, "手机号码格式错误（应为 11 位）");
        return -1;
    }
    for (i = 0; i < 11; ++i) {
        if (phone[i] < '0' || phone[i] > '9') {
            railsys_error_set(error, "手机号码格式错误（只能包含数字）");
            return -1;
        }
    }
    if (phone[0] != '1' || phone[1] < '3' || phone[1] > '9') {
        railsys_error_set(error, "手机号码格式错误（号段无效）");
        return -1;
    }
    return 0;
}

// 校验电子邮箱：local@domain.tld，不含空格。
int passenger_validate_email(const char *email, RailsysError *error)
{
    const char *at;
    const char *dot;
    size_t len;

    if (email == nullptr) {
        railsys_error_set(error, "电子邮箱格式错误");
        return -1;
    }
    len = strlen(email);
    if (len < 6 || len > 63) {
        railsys_error_set(error, "电子邮箱格式错误（长度不合法）");
        return -1;
    }
    if (strchr(email, ' ') != nullptr || strchr(email, '\t') != nullptr) {
        railsys_error_set(error, "电子邮箱格式错误（不能包含空格）");
        return -1;
    }
    at = strchr(email, '@');
    if (at == nullptr || at == email ||
        strchr(at + 1, '@') != nullptr) {
        railsys_error_set(error, "电子邮箱格式错误（缺少或重复 @）");
        return -1;
    }
    dot = strchr(at + 1, '.');
    if (dot == nullptr || dot == at + 1 || dot[1] == '\0' ||
        dot == email + len - 1) {
        railsys_error_set(error, "电子邮箱格式错误（域名不合法）");
        return -1;
    }
    return 0;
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
    passenger->phone[0] = '\0';
    passenger->email[0] = '\0';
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
    if (require_group_editable(state, train_id, error) != 0) {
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

// 在车次经停站序列中查找站点下标，找不到返回 -1。
static int route_stop_index(const Train *train, const char *station)
{
    int i;

    for (i = 0; i < train->stop_count; ++i) {
        if (strcmp(train->stop_station[i], station) == 0) {
            return i;
        }
    }
    return -1;
}

// 判断座席在指定区间内是否可用。
static int seat_segment_available(const RailsysState *state,
                                  const Train *train, const Coach *coach,
                                  const char *seat_id, const char *from,
                                  const char *to, int from_idx, int to_idx,
                                  int *has_booking)
{
    int i;
    int bookings = 0;

    if (has_booking != nullptr) {
        *has_booking = 0;
    }
    for (i = 0; i < state->bookings.length; ++i) {
        const SeatBooking *b = &state->bookings.data[i];
        int b_idx;
        int a_idx;

        if (strcmp(b->train_id, train->id) != 0 ||
            strcmp(b->coach_id, coach->id) != 0 ||
            strcmp(b->seat_id, seat_id) != 0) {
            continue;
        }
        ++bookings;
        if (has_booking != nullptr) {
            *has_booking = 1;
        }
        if (train->stop_count == 0) {
            if (strcmp(b->board, from) == 0 &&
                strcmp(b->alight, to) == 0) {
                return 0;
            }
            return 0;
        }
        b_idx = route_stop_index(train, b->board);
        a_idx = route_stop_index(train, b->alight);
        if (b_idx < 0 || a_idx < 0) {
            return 0;
        }
        if (b_idx < to_idx && from_idx < a_idx) {
            return 0;
        }
    }
    if (bookings == 0) {
        return 0;
    }
    return 1;
}

// 购票：按区间为乘客分配一个空座并记录乘客信息。
int service_passenger_purchase(RailsysState *state, const char *train_id,
                               const char *type_id, const char *from,
                               const char *to, const char *name,
                               const char *id_number, const char *phone,
                               const char *email, char *out_coach,
                               size_t coach_size, char *out_seat,
                               size_t seat_size, RailsysError *error)
{
    Group *group;
    Coach *coach;
    Passenger *passenger;
    const Train *train;
    const char *seat_id = nullptr;
    int from_idx = 0;
    int to_idx = 0;
    int i;

    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    if (require_train_created(state, train_id, error) != 0) {
        return -1;
    }
    train = train_index_lookup(state, train_id);
    if (train == nullptr) {
        railsys_error_set(error, "train not found: %s", train_id);
        return -1;
    }
    if (from == nullptr || to == nullptr || from[0] == '\0' ||
        to[0] == '\0') {
        railsys_error_set(error, "请选择上车站和下车站");
        return -1;
    }
    if (train->stop_count > 0) {
        from_idx = route_stop_index(train, from);
        to_idx = route_stop_index(train, to);
        if (from_idx < 0 || to_idx < 0) {
            railsys_error_set(error, "station not on train route: %s -> %s",
                              from, to);
            return -1;
        }
        if (from_idx >= to_idx) {
            railsys_error_set(error,
                              "boarding station must precede alighting station");
            return -1;
        }
    } else if (strcmp(from, train->from) != 0 ||
               strcmp(to, train->to) != 0) {
        railsys_error_set(error, "station not on train route: %s -> %s",
                          from, to);
        return -1;
    }
    if (name == nullptr || name[0] == '\0' ||
        id_number == nullptr || id_number[0] == '\0') {
        railsys_error_set(error, "姓名和身份证号码不能为空");
        return -1;
    }
    if (passenger_validate_id(id_number, error) != 0) {
        return -1;
    }
    if ((phone == nullptr || phone[0] == '\0') &&
        (email == nullptr || email[0] == '\0')) {
        railsys_error_set(error, "请至少填写手机号码或电子邮箱");
        return -1;
    }
    if (phone != nullptr && phone[0] != '\0' &&
        passenger_validate_phone(phone, error) != 0) {
        return -1;
    }
    if (email != nullptr && email[0] != '\0' &&
        passenger_validate_email(email, error) != 0) {
        return -1;
    }
    if (state->passengers.length >= MAX_PASSENGERS) {
        railsys_error_set(error, "passenger storage is full");
        return -1;
    }
    if (state->bookings.length >= MAX_BOOKINGS) {
        railsys_error_set(error, "booking storage is full");
        return -1;
    }
    group = group_find(state->groups, state->group_count, train_id);
    if (group == nullptr) {
        railsys_error_set(error, "group not found: %s", train_id);
        return -1;
    }
    coach = group->head;
    while (coach != nullptr && seat_id == nullptr) {
        if (type_id != nullptr && type_id[0] != '\0' &&
            strcmp(coach->type_id, type_id) != 0) {
            coach = coach->next;
            continue;
        }
        for (i = 0; i < coach->seats.capacity; ++i) {
            const char *candidate = coach->seats.slots[i].id;
            int has_booking = 0;

            if (coach->seats.slots[i].used == 0) {
                seat_id = candidate;
                break;
            }
            if (seat_segment_available(state, train, coach, candidate,
                                       from, to, from_idx, to_idx,
                                       &has_booking) != 0 &&
                has_booking != 0) {
                seat_id = candidate;
                break;
            }
        }
        if (seat_id == nullptr) {
            coach = coach->next;
        }
    }
    if (coach == nullptr || seat_id == nullptr) {
        if (type_id != nullptr && type_id[0] != '\0') {
            railsys_error_set(error,
                              "no free seat of type %s on train %s",
                              type_id, train_id);
        } else {
            railsys_error_set(error, "no free seat for train: %s",
                              train_id);
        }
        return -1;
    }
    if (coach->seats.slots[0].used == 0 || 1) {
        (void)seat_mark_used(&coach->seats, seat_id);
    }
    {
        SeatBooking *booking =
            &state->bookings.data[state->bookings.length];

        memset(booking, 0, sizeof(*booking));
        snprintf(booking->train_id, sizeof(booking->train_id), "%s",
                 train_id);
        snprintf(booking->coach_id, sizeof(booking->coach_id), "%s",
                 coach->id);
        snprintf(booking->seat_id, sizeof(booking->seat_id), "%s",
                 seat_id);
        snprintf(booking->board, sizeof(booking->board), "%s", from);
        snprintf(booking->alight, sizeof(booking->alight), "%s", to);
        ++state->bookings.length;
    }
    passenger = &state->passengers.data[state->passengers.length];
    memset(passenger, 0, sizeof(*passenger));
    snprintf(passenger->train_id, sizeof(passenger->train_id), "%s",
             train_id);
    snprintf(passenger->coach_id, sizeof(passenger->coach_id), "%s",
             coach->id);
    snprintf(passenger->seat_id, sizeof(passenger->seat_id), "%s",
             seat_id);
    snprintf(passenger->name, sizeof(passenger->name), "%s", name);
    snprintf(passenger->id_number, sizeof(passenger->id_number), "%s",
             id_number);
    snprintf(passenger->phone, sizeof(passenger->phone), "%s",
             phone != nullptr ? phone : "");
    snprintf(passenger->email, sizeof(passenger->email), "%s",
             email != nullptr ? email : "");
    snprintf(passenger->board, sizeof(passenger->board), "%s", from);
    snprintf(passenger->alight, sizeof(passenger->alight), "%s", to);
    ++state->passengers.length;
    if (seat_state_save(state->groups, state->group_count,
                        state->current_date, error) != 0 ||
        booking_state_save(&state->bookings, state->current_date,
                           error) != 0 ||
        passenger_state_save(&state->passengers, state->current_date,
                             error) != 0) {
        return -1;
    }
    if (out_coach != nullptr && coach_size > 0) {
        snprintf(out_coach, coach_size, "%s", coach->id);
    }
    if (out_seat != nullptr && seat_size > 0) {
        snprintf(out_seat, seat_size, "%s", seat_id);
    }
    return 0;
}

// 查询指定座席在指定区间是否可售。
int service_seat_available_for_segment(const RailsysState *state,
                                       const Train *train,
                                       const Coach *coach,
                                       const char *seat_id,
                                       const char *from, const char *to)
{
    int from_idx = 0;
    int to_idx = 0;
    int has_booking = 0;
    int slot;

    if (state == nullptr || train == nullptr || coach == nullptr ||
        seat_id == nullptr || from == nullptr || to == nullptr) {
        return 0;
    }
    if (train->stop_count > 0) {
        from_idx = route_stop_index(train, from);
        to_idx = route_stop_index(train, to);
        if (from_idx < 0 || to_idx < 0 || from_idx >= to_idx) {
            return 0;
        }
    }
    for (slot = 0; slot < coach->seats.capacity; ++slot) {
        if (strcmp(coach->seats.slots[slot].id, seat_id) == 0) {
            if (coach->seats.slots[slot].used == 0) {
                return 1;
            }
            return seat_segment_available(state, train, coach, seat_id,
                                          from, to, from_idx, to_idx,
                                          &has_booking) != 0 &&
                   has_booking != 0;
        }
    }
    return 0;
}

// 购票：按区间为乘客分配指定车厢与座位并出票。
int service_passenger_purchase_seat(
    RailsysState *state, const char *train_id, const char *type_id,
    const char *from, const char *to, const char *name,
    const char *id_number, const char *phone, const char *email,
    const char *coach_id, const char *seat_id, char *out_coach,
    size_t coach_size, char *out_seat, size_t seat_size,
    RailsysError *error)
{
    Group *group;
    Coach *coach;
    Passenger *passenger;
    SeatBooking *booking;
    const Train *train;
    int from_idx = 0;
    int to_idx = 0;
    int slot = -1;
    int i;

    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    if (require_train_created(state, train_id, error) != 0) {
        return -1;
    }
    train = train_index_lookup(state, train_id);
    if (train == nullptr) {
        railsys_error_set(error, "train not found: %s", train_id);
        return -1;
    }
    if (from == nullptr || to == nullptr || from[0] == '\0' ||
        to[0] == '\0') {
        railsys_error_set(error, "请选择上车站和下车站");
        return -1;
    }
    if (train->stop_count > 0) {
        from_idx = route_stop_index(train, from);
        to_idx = route_stop_index(train, to);
        if (from_idx < 0 || to_idx < 0) {
            railsys_error_set(error, "station not on train route: %s -> %s",
                              from, to);
            return -1;
        }
        if (from_idx >= to_idx) {
            railsys_error_set(
                error, "boarding station must precede alighting station");
            return -1;
        }
    } else if (strcmp(from, train->from) != 0 ||
               strcmp(to, train->to) != 0) {
        railsys_error_set(error, "station not on train route: %s -> %s",
                          from, to);
        return -1;
    }
    if (name == nullptr || name[0] == '\0' ||
        id_number == nullptr || id_number[0] == '\0') {
        railsys_error_set(error, "姓名和身份证号码不能为空");
        return -1;
    }
    if (passenger_validate_id(id_number, error) != 0) {
        return -1;
    }
    if ((phone == nullptr || phone[0] == '\0') &&
        (email == nullptr || email[0] == '\0')) {
        railsys_error_set(error, "请至少填写手机号码或电子邮箱");
        return -1;
    }
    if (phone != nullptr && phone[0] != '\0' &&
        passenger_validate_phone(phone, error) != 0) {
        return -1;
    }
    if (email != nullptr && email[0] != '\0' &&
        passenger_validate_email(email, error) != 0) {
        return -1;
    }
    if (coach_id == nullptr || coach_id[0] == '\0' || seat_id == nullptr ||
        seat_id[0] == '\0') {
        railsys_error_set(error, "请选择车厢和座位");
        return -1;
    }
    if (state->passengers.length >= MAX_PASSENGERS) {
        railsys_error_set(error, "passenger storage is full");
        return -1;
    }
    if (state->bookings.length >= MAX_BOOKINGS) {
        railsys_error_set(error, "booking storage is full");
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
    if (type_id != nullptr && type_id[0] != '\0' &&
        strcmp(coach->type_id, type_id) != 0) {
        railsys_error_set(error, "coach type mismatch: %s", coach_id);
        return -1;
    }
    for (i = 0; i < coach->seats.capacity; ++i) {
        if (strcmp(coach->seats.slots[i].id, seat_id) == 0) {
            slot = i;
            break;
        }
    }
    if (slot < 0) {
        railsys_error_set(error, "seat not found: %s", seat_id);
        return -1;
    }
    if (service_seat_available_for_segment(state, train, coach, seat_id,
                                           from, to) == 0) {
        railsys_error_set(error, "seat unavailable for segment: %s %s",
                          coach_id, seat_id);
        return -1;
    }
    (void)seat_mark_used(&coach->seats, seat_id);
    booking = &state->bookings.data[state->bookings.length];
    memset(booking, 0, sizeof(*booking));
    snprintf(booking->train_id, sizeof(booking->train_id), "%s", train_id);
    snprintf(booking->coach_id, sizeof(booking->coach_id), "%s", coach->id);
    snprintf(booking->seat_id, sizeof(booking->seat_id), "%s", seat_id);
    snprintf(booking->board, sizeof(booking->board), "%s", from);
    snprintf(booking->alight, sizeof(booking->alight), "%s", to);
    ++state->bookings.length;
    passenger = &state->passengers.data[state->passengers.length];
    memset(passenger, 0, sizeof(*passenger));
    snprintf(passenger->train_id, sizeof(passenger->train_id), "%s",
             train_id);
    snprintf(passenger->coach_id, sizeof(passenger->coach_id), "%s",
             coach->id);
    snprintf(passenger->seat_id, sizeof(passenger->seat_id), "%s",
             seat_id);
    snprintf(passenger->name, sizeof(passenger->name), "%s", name);
    snprintf(passenger->id_number, sizeof(passenger->id_number), "%s",
             id_number);
    snprintf(passenger->phone, sizeof(passenger->phone), "%s",
             phone != nullptr ? phone : "");
    snprintf(passenger->email, sizeof(passenger->email), "%s",
             email != nullptr ? email : "");
    snprintf(passenger->board, sizeof(passenger->board), "%s", from);
    snprintf(passenger->alight, sizeof(passenger->alight), "%s", to);
    ++state->passengers.length;
    if (seat_state_save(state->groups, state->group_count,
                        state->current_date, error) != 0 ||
        booking_state_save(&state->bookings, state->current_date,
                           error) != 0 ||
        passenger_state_save(&state->passengers, state->current_date,
                             error) != 0) {
        return -1;
    }
    if (out_coach != nullptr && coach_size > 0) {
        snprintf(out_coach, coach_size, "%s", coach->id);
    }
    if (out_seat != nullptr && seat_size > 0) {
        snprintf(out_seat, seat_size, "%s", seat_id);
    }
    return 0;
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
            booking_release_seat(&state->bookings, train_id, coach_id,
                                 coach->seats.slots[i].id);
            ++released;
        }
    }
    if (booking_state_save(&state->bookings, state->current_date,
                           error) != 0) {
        return -1;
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
    booking_release_seat(&state->bookings, train_id, coach_id, seat_id);
    if (booking_state_save(&state->bookings, state->current_date,
                           error) != 0) {
        return -1;
    }
    return seat_state_save(state->groups, state->group_count,
                           state->current_date, error);
}

// 为指定车次按首字母套用模板编组（若不存在则创建）。
static int ensure_group_for_train(RailsysState *state,
                                  const char *train_id,
                                  RailsysError *error)
{
    const char *tpl_id;
    const FormationTemplate *tpl = nullptr;
    char first[16];
    int c;
    int i;

    if (group_find(state->groups, state->group_count, train_id) !=
        nullptr) {
        return 0;
    }
    if (train_id[0] == 'G') {
        tpl_id = "dg8";
    } else if (train_id[0] == 'D') {
        tpl_id = "dg16";
    } else if (train_id[0] == 'C') {
        tpl_id = "c8";
    } else {
        tpl_id = "k18";
    }
    for (i = 0; i < state->formation_templates.length; ++i) {
        if (strcmp(state->formation_templates.data[i].id, tpl_id) == 0) {
            tpl = &state->formation_templates.data[i];
            break;
        }
    }
    if (tpl == nullptr || tpl->coach_count == 0) {
        railsys_error_set(error, "formation template missing: %s",
                          tpl_id);
        return -1;
    }
    if (group_create_train(state->groups, &state->group_count,
                           train_id, tpl->type_ids[0],
                           &state->coach_types) != 0) {
        railsys_error_set(error, "cannot create group: %s", train_id);
        return -1;
    }
    for (c = 1; c < tpl->coach_count; ++c) {
        Group *g = group_find(state->groups, state->group_count,
                              train_id);

        group_format_coach_id(group_next_coach_number(g), first,
                              sizeof(first));
        if (group_add_coach(state->groups, &state->group_count, train_id,
                            first, tpl->type_ids[c],
                            &state->coach_types) != 0) {
            railsys_error_set(error, "cannot add coach to group: %s",
                              train_id);
            return -1;
        }
    }
    return 0;
}

// 当日期尚无车次时，按每日计划自动开行并生成编组。
int service_ensure_daily_trains(RailsysState *state, RailsysError *error)
{
    int created = 0;
    int skipped = 0;
    int missing = 0;

    if (state->daily_plan.length == 0) {
        return 0;
    }
    if (state->trains.length > 0) {
        return 0;
    }
    if (state->rail_lines.length == 0) {
        return 0;
    }
    if (state->templates.length == 0) {
        return 0;
    }
    if (dispatch_daily_routes(state, &created, &skipped, &missing, 1,
                              error) != 0) {
        return -1;
    }
    if (train_state_save(state, error) != 0 ||
        route_state_save(state, error) != 0 ||
        group_save_state(state->groups, state->group_count, error) != 0 ||
        seat_state_save(state->groups, state->group_count,
                        state->current_date, error) != 0) {
        return -1;
    }
    return 0;
}


// 计算列车当前站与运行状态。
int service_train_live_status(const RailsysState *state,
                              const Train *train, char out_station[32])
{
    int now_min;
    int dep_min;
    int arr_min;
    int i;
    int last_passed = 0;
    int prev_clock = -1;
    int day_base = 0;
    int stop_arr[MAX_ROUTE_STOPS];

    if (train == nullptr) {
        if (out_station != nullptr) {
            out_station[0] = '\0';
        }
        return 0;
    }
    dep_min = parse_hhmm(train->depart);
    arr_min = parse_hhmm(train->arrive);
    if (dep_min < 0) {
        dep_min = 0;
    }
    if (arr_min < 0) {
        arr_min = dep_min;
    }
    if (arr_min < dep_min) {
        arr_min += 24 * 60;
    }
    /* 非今天日期：过去的日期视为已到达，未来日期视为未发车 */
    if (strcmp(state->current_date, state->today) != 0) {
        int cmp = strcmp(state->current_date, state->today);

        if (out_station != nullptr) {
            snprintf(out_station, 32, "%s",
                     cmp < 0 ? train->to : train->from);
        }
        return cmp < 0 ? 2 : 0;
    }
    {
        time_t now = time(nullptr);
        struct tm tm_value;

        if (localtime_r(&now, &tm_value) == nullptr) {
            now_min = dep_min;
        } else {
            now_min = tm_value.tm_hour * 60 + tm_value.tm_min;
        }
    }
    if (train->stop_count > 0) {
        for (i = 0; i < train->stop_count; ++i) {
            int a = parse_hhmm(train->stop_arrive[i]);
            int d = parse_hhmm(train->stop_depart[i]);

            if (a < 0) {
                a = i == 0 ? dep_min : prev_clock;
            }
            if (d < 0) {
                d = a;
            }
            if (i == 0) {
                a = dep_min;
                d = dep_min;
                day_base = 0;
            } else {
                int base_a = a + day_base;
                int base_d = d + day_base;

                while (base_a < prev_clock) {
                    base_a += 24 * 60;
                }
                while (base_d < base_a) {
                    base_d += 24 * 60;
                }
                day_base = base_a - a;
                a = base_a;
                d = base_d;
            }
            stop_arr[i] = a;
            prev_clock = d;
        }
        last_passed = 0;
        for (i = 0; i < train->stop_count; ++i) {
            if (stop_arr[i] <= now_min) {
                last_passed = i;
            }
        }
        if (now_min >= stop_arr[train->stop_count - 1]) {
            if (out_station != nullptr) {
                snprintf(out_station, 32, "%s", train->to);
            }
            return 2;
        }
        if (now_min < dep_min) {
            if (out_station != nullptr) {
                snprintf(out_station, 32, "%s", train->from);
            }
            return 0;
        }
        if (out_station != nullptr) {
            snprintf(out_station, 32, "%s",
                     train->stop_station[last_passed]);
        }
        return 1;
    }
    if (now_min < dep_min) {
        if (out_station != nullptr) {
            snprintf(out_station, 32, "%s", train->from);
        }
        return 0;
    }
    if (now_min >= arr_min) {
        if (out_station != nullptr) {
            snprintf(out_station, 32, "%s", train->to);
        }
        return 2;
    }
    if (out_station != nullptr) {
        snprintf(out_station, 32, "%s", train->from);
    }
    return 1;
}

// 新增列车模板。
int service_template_add(RailsysState *state, const char *id,
                         const char *current_station, RailsysError *error)
{
    Train t;

    railsys_error_clear(error);
    if (id == nullptr || id[0] == '\0') {
        railsys_error_set(error, "列车编号不能为空");
        return -1;
    }
    if (strlen(id) >= sizeof(t.id)) {
        railsys_error_set(error, "列车编号过长");
        return -1;
    }
    if (id[0] != 'G' && id[0] != 'D' && id[0] != 'C' &&
        id[0] != 'K') {
        railsys_error_set(error, "列车编号须以 G/D/C/K 开头");
        return -1;
    }
    if (current_station == nullptr || current_station[0] == '\0' ||
        station_hash_find(state, current_station) == nullptr) {
        railsys_error_set(error, "请选择有效的当前站");
        return -1;
    }
    if (seqlist_find_by_id(&state->templates, id) != nullptr) {
        railsys_error_set(error, "列车已存在: %s", id);
        return -1;
    }
    if (state->templates.length >= MAX_TRAINS) {
        railsys_error_set(error, "列车模板数量已达上限");
        return -1;
    }
    memset(&t, 0, sizeof(t));
    snprintf(t.id, sizeof(t.id), "%s", id);
    snprintf(t.current_station, sizeof(t.current_station), "%s",
             current_station);
    if (seqlist_add(&state->templates, &t) != 0) {
        railsys_error_set(error, "列车模板数量已达上限");
        return -1;
    }
    if (train_templates_save(state, error) != 0) {
        return -1;
    }
    return 0;
}

// 删除列车模板；若当天已开行则该车次一并删除。
int service_template_del(RailsysState *state, const char *id,
                         RailsysError *error)
{
    int i;

    railsys_error_clear(error);
    if (seqlist_find_by_id(&state->templates, id) == nullptr) {
        railsys_error_set(error, "列车不存在: %s", id);
        return -1;
    }
    if (train_index_lookup(state, id) != nullptr) {
        if (service_train_del(state, id, error) != 0) {
            return -1;
        }
    }
    for (i = 0; i < state->templates.length; ++i) {
        if (strcmp(state->templates.data[i].id, id) == 0) {
            seqlist_del_by_id(&state->templates, id);
            break;
        }
    }
    {
        Group *g = group_find(state->groups, state->group_count, id);

        while (g != nullptr && g->head != nullptr) {
            char coach_id[16];

            snprintf(coach_id, sizeof(coach_id), "%s", g->head->id);
            if (group_del_coach(state->groups, &state->group_count,
                                id, coach_id) != 0) {
                break;
            }
            g = group_find(state->groups, state->group_count, id);
        }
    }
    if (group_save_state(state->groups, state->group_count, error) != 0 ||
        seat_state_save(state->groups, state->group_count,
                        state->current_date, error) != 0) {
        return -1;
    }
    return train_templates_save(state, error);
}

// 选择一条每日路线，由指定列车运行并在当天创建车次。
int service_create_train_on_route(RailsysState *state,
                                  const char *train_id, int route_index,
                                  const char *depart, RailsysError *error)
{
    const DailyPlanService *plan;
    const Train *tpl;
    Train actual;
    const char *stops[MAX_ROUTE_STOPS];
    int dep_min;
    int k;

    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    if (route_index < 0 || route_index >= state->daily_plan.length) {
        railsys_error_set(error, "路线不存在");
        return -1;
    }
    plan = &state->daily_plan.data[route_index];
    tpl = seqlist_find_by_id(&state->templates, train_id);
    if (tpl == nullptr) {
        railsys_error_set(error, "请先选择或创建列车: %s", train_id);
        return -1;
    }
    if (train_index_lookup(state, train_id) != nullptr) {
        railsys_error_set(error, "该列车今日已开行: %s", train_id);
        return -1;
    }
    {
        char actual_station[32];

        if (daily_template_station(state, train_id,
                                   state->current_date,
                                   actual_station) != 0) {
            snprintf(actual_station, sizeof(actual_station), "%s",
                     tpl->current_station);
        }
        if (strcmp(actual_station, plan->from) != 0) {
            railsys_error_set(error,
                              "当前站（%s）与出发站（%s）不同，无法发车",
                              actual_station, plan->from);
            return -1;
        }
    }
    if (!train_has_formation(state, train_id)) {
        railsys_error_set(
            error, "列车 %s 尚未编组，请先在编组页完成编组后再发车",
            train_id);
        return -1;
    }
    if (strcmp(plan->from, plan->to) == 0) {
        railsys_error_set(error, "出发站与终点站相同，无法发车");
        return -1;
    }
    dep_min = parse_hhmm(depart);
    if (depart == nullptr || strlen(depart) != 5 || dep_min < 0 ||
        dep_min >= 24 * 60) {
        railsys_error_set(error, "出发时间格式错误（HH:MM）");
        return -1;
    }
    memset(&actual, 0, sizeof(actual));
    snprintf(actual.id, sizeof(actual.id), "%s", train_id);
    snprintf(actual.from, sizeof(actual.from), "%s", plan->from);
    snprintf(actual.to, sizeof(actual.to), "%s", plan->to);
    snprintf(actual.depart, sizeof(actual.depart), "%s", depart);
    snprintf(actual.current_station, sizeof(actual.current_station),
             "%s", plan->from);
    if (!rail_station_allowed_terminal(state, actual.from) ||
        !rail_station_allowed_terminal(state, actual.to)) {
        railsys_error_set(error, "路线端点必须为特等站或一等站");
        return -1;
    }
    if (plan->stop_count > 0) {
        for (k = 0; k < plan->stop_count; ++k) {
            stops[k] = plan->stops[k];
        }
        if (route_plan_explicit(state, &actual, stops,
                                plan->stop_count, error) != 0) {
            return -1;
        }
    } else if (route_plan_train(state, &actual, error) != 0) {
        return -1;
    }
    if (seqlist_add(&state->trains, &actual) != 0) {
        railsys_error_set(error, "车次数量已达上限");
        return -1;
    }
    if (train_index_add_id(state, actual.id,
                           state->trains.length - 1) != 0) {
        railsys_error_set(error, "cannot update train index");
        return -1;
    }
    if (ensure_group_for_train(state, train_id, error) != 0) {
        return -1;
    }
    if (train_state_save(state, error) != 0 ||
        route_state_save(state, error) != 0 ||
        group_save_state(state->groups, state->group_count, error) != 0 ||
        seat_state_save(state->groups, state->group_count,
                        state->current_date, error) != 0) {
        return -1;
    }
    return 0;
}


// 选择路线库中的路线，由指定列车运行并在当天创建车次。
int service_create_train_on_route_def(RailsysState *state,
                                      const char *train_id,
                                      const char *route_id,
                                      const char *depart,
                                      RailsysError *error)
{
    const RouteDef *route = nullptr;
    const Train *tpl;
    Train actual;
    const char *stops[MAX_ROUTE_STOPS];
    int dep_min;
    int k;
    int i;

    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    for (i = 0; i < state->routes.length; ++i) {
        if (strcmp(state->routes.data[i].id, route_id) == 0) {
            route = &state->routes.data[i];
            break;
        }
    }
    if (route == nullptr) {
        railsys_error_set(error, "路线不存在: %s", route_id);
        return -1;
    }
    tpl = seqlist_find_by_id(&state->templates, train_id);
    if (tpl == nullptr) {
        railsys_error_set(error, "请先选择或创建列车: %s", train_id);
        return -1;
    }
    if (train_index_lookup(state, train_id) != nullptr) {
        railsys_error_set(error, "该列车今日已开行: %s", train_id);
        return -1;
    }
    {
        char actual_station[32];

        if (daily_template_station(state, train_id,
                                   state->current_date,
                                   actual_station) != 0) {
            snprintf(actual_station, sizeof(actual_station), "%s",
                     tpl->current_station);
        }
        if (strcmp(actual_station, route->from) != 0) {
            railsys_error_set(error,
                              "当前站（%s）与出发站（%s）不同，无法发车",
                              actual_station, route->from);
            return -1;
        }
    }
    if (!train_has_formation(state, train_id)) {
        railsys_error_set(
            error, "列车 %s 尚未编组，请先在编组页完成编组后再发车",
            train_id);
        return -1;
    }
    if (strcmp(route->from, route->to) == 0) {
        railsys_error_set(error, "出发站与终点站相同，无法发车");
        return -1;
    }
    dep_min = parse_hhmm(depart);
    if (depart == nullptr || strlen(depart) != 5 || dep_min < 0 ||
        dep_min >= 24 * 60) {
        railsys_error_set(error, "出发时间格式错误（HH:MM）");
        return -1;
    }
    memset(&actual, 0, sizeof(actual));
    snprintf(actual.id, sizeof(actual.id), "%s", train_id);
    snprintf(actual.from, sizeof(actual.from), "%s", route->from);
    snprintf(actual.to, sizeof(actual.to), "%s", route->to);
    snprintf(actual.depart, sizeof(actual.depart), "%s", depart);
    snprintf(actual.current_station, sizeof(actual.current_station),
             "%s", route->from);
    if (!rail_station_allowed_terminal(state, actual.from) ||
        !rail_station_allowed_terminal(state, actual.to)) {
        railsys_error_set(error, "路线端点必须为特等站或一等站");
        return -1;
    }
    if (route->stop_count > 0) {
        for (k = 0; k < route->stop_count; ++k) {
            stops[k] = route->stops[k];
        }
        if (route_plan_explicit(state, &actual, stops,
                                route->stop_count, error) != 0) {
            return -1;
        }
    } else if (route_plan_train(state, &actual, error) != 0) {
        return -1;
    }
    if (seqlist_add(&state->trains, &actual) != 0) {
        railsys_error_set(error, "车次数量已达上限");
        return -1;
    }
    if (train_index_add_id(state, actual.id,
                           state->trains.length - 1) != 0) {
        railsys_error_set(error, "cannot update train index");
        return -1;
    }
    if (ensure_group_for_train(state, train_id, error) != 0) {
        return -1;
    }
    if (train_state_save(state, error) != 0 ||
        route_state_save(state, error) != 0 ||
        group_save_state(state->groups, state->group_count, error) != 0 ||
        seat_state_save(state->groups, state->group_count,
                        state->current_date, error) != 0) {
        return -1;
    }
    return 0;
}

// 新建自定义路线（非每日计划，初始为空路线）。
int service_route_add(RailsysState *state, const char *name,
                      const char *from, const char *to,
                      const char *depart, RailsysError *error)
{
    Train temp;
    RouteDef route;
    int dep_min;
    int next = 901;
    int i;
    int k;

    railsys_error_clear(error);
    if (from == nullptr || to == nullptr || from[0] == '\0' ||
        to[0] == '\0') {
        railsys_error_set(error, "请选择路线起点与终点");
        return -1;
    }
    if (station_hash_find(state, from) == nullptr ||
        station_hash_find(state, to) == nullptr) {
        railsys_error_set(error, "站点不存在");
        return -1;
    }
    if (strcmp(from, to) == 0) {
        railsys_error_set(error, "起点与终点不能相同");
        return -1;
    }
    if (!rail_station_allowed_terminal(state, from) ||
        !rail_station_allowed_terminal(state, to)) {
        railsys_error_set(error, "路线端点必须为特等站或一等站");
        return -1;
    }
    dep_min = parse_hhmm(depart);
    if (depart == nullptr || strlen(depart) != 5 || dep_min < 0 ||
        dep_min >= 24 * 60) {
        railsys_error_set(error, "出发时间格式错误（HH:MM）");
        return -1;
    }
    if (state->routes.length >= MAX_ROUTES) {
        railsys_error_set(error, "路线数量已达上限");
        return -1;
    }
    memset(&temp, 0, sizeof(temp));
    snprintf(temp.id, sizeof(temp.id), "G0000");
    snprintf(temp.from, sizeof(temp.from), "%s", from);
    snprintf(temp.to, sizeof(temp.to), "%s", to);
    snprintf(temp.depart, sizeof(temp.depart), "%s", depart);
    snprintf(temp.current_station, sizeof(temp.current_station), "%s",
             from);
    if (route_plan_train(state, &temp, error) != 0) {
        return -1;
    }
    memset(&route, 0, sizeof(route));
    while (route.id[0] == '\0') {
        char candidate[16];
        int used = 0;

        snprintf(candidate, sizeof(candidate), "R%d", next);
        for (i = 0; i < state->routes.length; ++i) {
            if (strcmp(state->routes.data[i].id, candidate) == 0) {
                used = 1;
                break;
            }
        }
        if (used == 0) {
            snprintf(route.id, sizeof(route.id), "%s", candidate);
        }
        ++next;
        if (next > 9999) {
            railsys_error_set(error, "无法生成路线编号");
            return -1;
        }
    }
    if (name == nullptr || name[0] == '\0') {
        snprintf(route.name, sizeof(route.name), "%s—%s", from, to);
    } else {
        snprintf(route.name, sizeof(route.name), "%s", name);
    }
    route.is_daily = 0;
    snprintf(route.from, sizeof(route.from), "%s", from);
    snprintf(route.to, sizeof(route.to), "%s", to);
    snprintf(route.depart, sizeof(route.depart), "%s", depart);
    for (k = 0; k < temp.stop_count && k < MAX_ROUTE_STOPS; ++k) {
        snprintf(route.stops[route.stop_count],
                 sizeof(route.stops[0]), "%s", temp.stop_station[k]);
        ++route.stop_count;
    }
    state->routes.data[state->routes.length] = route;
    ++state->routes.length;
    return routes_save(state, error);
}

// 删除自定义路线（每日计划路线不可删除）。
int service_route_delete(RailsysState *state, const char *route_id,
                         RailsysError *error)
{
    int i;

    railsys_error_clear(error);
    for (i = 0; i < state->routes.length; ++i) {
        if (strcmp(state->routes.data[i].id, route_id) == 0) {
            if (state->routes.data[i].is_daily != 0) {
                railsys_error_set(error,
                                  "每日计划路线不可删除: %s", route_id);
                return -1;
            }
            break;
        }
    }
    if (i >= state->routes.length) {
        railsys_error_set(error, "路线不存在: %s", route_id);
        return -1;
    }
    for (; i + 1 < state->routes.length; ++i) {
        state->routes.data[i] = state->routes.data[i + 1];
    }
    --state->routes.length;
    return routes_save(state, error);
}


// 计算某车次各站的绝对到发分钟数（相对当天 00:00，跨日累加）。
static void train_abs_schedule(const Train *t, int *arr_abs,
                               int *dep_abs)
{
    int base_dep = parse_hhmm(t->depart);
    int i;
    int prev = 0;

    if (base_dep < 0) {
        base_dep = 0;
    }
    for (i = 0; i < t->stop_count; ++i) {
        int a = parse_hhmm(t->stop_arrive[i]);
        int d = parse_hhmm(t->stop_depart[i]);

        if (a < 0) {
            a = i == 0 ? base_dep : prev;
        }
        if (d < 0) {
            d = a;
        }
        if (i == 0) {
            a = base_dep;
            d = base_dep;
        } else {
            while (a < prev) {
                a += 24 * 60;
            }
            while (d < a) {
                d += 24 * 60;
            }
        }
        arr_abs[i] = a;
        dep_abs[i] = d;
        prev = d;
    }
}

// 统计区间内可售座位总数（任意席别）。
static int count_segment_free_any(const RailsysState *state,
                                  const Train *train, const char *from,
                                  const char *to)
{
    Group *group;
    Coach *coach;
    int from_idx = 0;
    int to_idx = 0;
    int count = 0;

    if (train->stop_count > 0) {
        from_idx = route_stop_index(train, from);
        to_idx = route_stop_index(train, to);
        if (from_idx < 0 || to_idx < 0 || from_idx >= to_idx) {
            return 0;
        }
    }
    group = group_find((Group *)state->groups, state->group_count,
                       train->id);
    if (group == nullptr) {
        return 0;
    }
    for (coach = group->head; coach != nullptr; coach = coach->next) {
        int slot;

        for (slot = 0; slot < coach->seats.capacity; ++slot) {
            const char *seat_id = coach->seats.slots[slot].id;
            int has_booking = 0;

            if (coach->seats.slots[slot].used == 0) {
                ++count;
                continue;
            }
            if (seat_segment_available(state, train, coach, seat_id,
                                       from, to, from_idx, to_idx,
                                       &has_booking) != 0 &&
                has_booking != 0) {
                ++count;
            }
        }
    }
    return count;
}

// 基于线路相邻站里程计算某站到全部站点的最短里程（无向图 Dijkstra）。
static void transfer_station_distances(const RailsysState *state,
                                       int source_idx, double *dist)
{
    int visited[MAX_STATIONS];
    int pass;
    int i;
    int k;

    for (i = 0; i < state->stations.length; ++i) {
        dist[i] = 1e18;
        visited[i] = 0;
    }
    if (source_idx < 0 || source_idx >= state->stations.length) {
        return;
    }
    dist[source_idx] = 0.0;
    for (pass = 0; pass < state->stations.length; ++pass) {
        int pick = -1;

        for (i = 0; i < state->stations.length; ++i) {
            if (visited[i] == 0 && dist[i] < 1e17 &&
                (pick < 0 || dist[i] < dist[pick])) {
                pick = i;
            }
        }
        if (pick < 0) {
            break;
        }
        visited[pick] = 1;
        for (i = 0; i < state->rail_lines.length; ++i) {
            const RailLine *line = &state->rail_lines.data[i];

            for (k = 0; k + 1 < line->stop_count; ++k) {
                const char *su = line->stops[k].station;
                const char *sv = line->stops[k + 1].station;
                int v = -1;
                int j;
                double w;

                if (strcmp(state->stations.data[pick].station, su) ==
                    0) {
                    for (j = 0; j < state->stations.length; ++j) {
                        if (strcmp(state->stations.data[j].station, sv) ==
                            0) {
                            v = j;
                            break;
                        }
                    }
                } else if (strcmp(state->stations.data[pick].station,
                                  sv) == 0) {
                    for (j = 0; j < state->stations.length; ++j) {
                        if (strcmp(state->stations.data[j].station, su) ==
                            0) {
                            v = j;
                            break;
                        }
                    }
                } else {
                    continue;
                }
                w = line->stops[k + 1].km - line->stops[k].km;
                if (w < 0) {
                    w = -w;
                }
                if (v >= 0 && dist[pick] + w < dist[v]) {
                    dist[v] = dist[pick] + w;
                }
            }
        }
    }
}

// 多关键字比较：返回 1 表示 a 优于 b。
static int transfer_plan_better(const TransferPlan *a,
                                const TransferPlan *b, int sort_mode)
{
    int cmp;

    if (sort_mode == 1) {
        if (a->duration_minutes != b->duration_minutes) {
            return a->duration_minutes < b->duration_minutes;
        }
    } else if (sort_mode == 2) {
        if (a->wait_minutes != b->wait_minutes) {
            return a->wait_minutes < b->wait_minutes;
        }
        if (a->arr2_abs != b->arr2_abs) {
            return a->arr2_abs < b->arr2_abs;
        }
    } else if (sort_mode == 3) {
        if (a->dep1_abs != b->dep1_abs) {
            return a->dep1_abs < b->dep1_abs;
        }
        if (a->arr2_abs != b->arr2_abs) {
            return a->arr2_abs < b->arr2_abs;
        }
    } else {
        if (a->arr2_abs != b->arr2_abs) {
            return a->arr2_abs < b->arr2_abs;
        }
    }
    /* 统一的多关键字次级排序：历时 → 等待 → 绕行 → 车次 */
    if (a->duration_minutes != b->duration_minutes) {
        return a->duration_minutes < b->duration_minutes;
    }
    if (a->wait_minutes != b->wait_minutes) {
        return a->wait_minutes < b->wait_minutes;
    }
    if (a->detour_km != b->detour_km) {
        return a->detour_km < b->detour_km;
    }
    cmp = strcmp(a->train1, b->train1);
    if (cmp != 0) {
        return cmp < 0;
    }
    return strcmp(a->train2, b->train2) < 0;
}

// 查询中转方案：结合列车时刻、最短路径绕行与多关键字排序。
int service_find_transfer_plans(const RailsysState *state,
                                const char *from, const char *to,
                                int sort_mode, TransferPlan *out,
                                int max_out, int *count,
                                RailsysError *error)
{
    enum { MAX_TOP = 160 };
    enum { MIN_WAIT = 15, MAX_WAIT = 360, MAX_DETOUR = 350 };
    static int arr_abs[MAX_TRAINS][MAX_ROUTE_STOPS];
    static int dep_abs[MAX_TRAINS][MAX_ROUTE_STOPS];
    static double dist_a[MAX_STATIONS];
    static double dist_b[MAX_STATIONS];
    TransferPlan top[MAX_TOP];
    int top_count = 0;
    int from_idx = -1;
    int to_idx = -1;
    int i;
    int t;
    int k;

    railsys_error_clear(error);
    if (count != nullptr) {
        *count = 0;
    }
    if (state == nullptr || from == nullptr || to == nullptr ||
        from[0] == '\0' || to[0] == '\0') {
        railsys_error_set(error, "请选择出发地与目的地");
        return -1;
    }
    for (i = 0; i < state->stations.length; ++i) {
        if (strcmp(state->stations.data[i].station, from) == 0) {
            from_idx = i;
        }
        if (strcmp(state->stations.data[i].station, to) == 0) {
            to_idx = i;
        }
    }
    if (from_idx < 0 || to_idx < 0) {
        railsys_error_set(error, "站点不存在");
        return -1;
    }
    if (from_idx == to_idx) {
        railsys_error_set(error, "出发地与目的地不能相同");
        return -1;
    }
    if (out == nullptr || max_out <= 0) {
        return 0;
    }
    transfer_station_distances(state, from_idx, dist_a);
    transfer_station_distances(state, to_idx, dist_b);
    for (t = 0; t < state->trains.length; ++t) {
        const Train *train = &state->trains.data[t];

        if (train->stop_count <= 0) {
            continue;
        }
        train_abs_schedule(train, arr_abs[t], dep_abs[t]);
    }

    /* 以中转站为枢纽枚举两程组合，使用最短路径绕行过滤与多关键字优选 */
    for (i = 0; i < state->stations.length; ++i) {
        const char *c_station = state->stations.data[i].station;
        double detour;
        int detour_km;
        int leg1_train[MAX_TRAINS];
        int leg1_fi[MAX_TRAINS];
        int leg1_ci[MAX_TRAINS];
        int n1 = 0;
        int leg2_train[MAX_TRAINS];
        int leg2_cj[MAX_TRAINS];
        int leg2_tj[MAX_TRAINS];
        int n2 = 0;
        int a;
        int b;

        if (i == from_idx || i == to_idx) {
            continue;
        }
        if (dist_a[i] > 1e17 || dist_b[i] > 1e17) {
            continue;
        }
        detour = dist_a[i] + dist_b[i] - dist_a[to_idx];
        if (detour < 0) {
            detour = 0;
        }
        if (detour > MAX_DETOUR) {
            continue;
        }
        detour_km = (int)(detour + 0.5);
        for (t = 0; t < state->trains.length; ++t) {
            const Train *train = &state->trains.data[t];
            int fi;
            int ci;
            int cj;
            int tj;

            if (train->stop_count <= 0) {
                continue;
            }
            fi = route_stop_index(train, from);
            ci = route_stop_index(train, c_station);
            if (fi >= 0 && ci > fi && arr_abs[t][ci] > dep_abs[t][fi] &&
                n1 < MAX_TRAINS) {
                leg1_train[n1] = t;
                leg1_fi[n1] = fi;
                leg1_ci[n1] = ci;
                ++n1;
            }
            cj = ci;
            tj = route_stop_index(train, to);
            if (cj >= 0 && tj > cj && n2 < MAX_TRAINS) {
                leg2_train[n2] = t;
                leg2_cj[n2] = cj;
                leg2_tj[n2] = tj;
                ++n2;
            }
        }
        for (a = 0; a < n1; ++a) {
            const Train *t1 = &state->trains.data[leg1_train[a]];
            int fi = leg1_fi[a];
            int ci = leg1_ci[a];

            for (b = 0; b < n2; ++b) {
                const Train *t2 = &state->trains.data[leg2_train[b]];
                int cj = leg2_cj[b];
                int tj = leg2_tj[b];
                int wait;
                int arr_final;
                int duration;
                TransferPlan cand;
                int pos;

                if (leg1_train[a] == leg2_train[b]) {
                    continue;
                }
                wait = dep_abs[leg2_train[b]][cj] -
                       arr_abs[leg1_train[a]][ci];
                if (wait < MIN_WAIT || wait > MAX_WAIT) {
                    continue;
                }
                arr_final = arr_abs[leg2_train[b]][tj];
                duration = arr_final - dep_abs[leg1_train[a]][fi];
                if (duration <= 0 || duration > 48 * 60) {
                    continue;
                }
                memset(&cand, 0, sizeof(cand));
                snprintf(cand.train1, sizeof(cand.train1), "%s",
                         t1->id);
                snprintf(cand.train2, sizeof(cand.train2), "%s",
                         t2->id);
                snprintf(cand.from, sizeof(cand.from), "%s", from);
                snprintf(cand.transfer, sizeof(cand.transfer), "%s",
                         c_station);
                snprintf(cand.to, sizeof(cand.to), "%s", to);
                snprintf(cand.dep1, sizeof(cand.dep1), "%s",
                         t1->stop_depart[fi]);
                snprintf(cand.arr1, sizeof(cand.arr1), "%s",
                         t1->stop_arrive[ci]);
                snprintf(cand.dep2, sizeof(cand.dep2), "%s",
                         t2->stop_depart[cj]);
                snprintf(cand.arr2, sizeof(cand.arr2), "%s",
                         t2->stop_arrive[tj]);
                cand.dep1_abs = dep_abs[leg1_train[a]][fi];
                cand.arr1_abs = arr_abs[leg1_train[a]][ci];
                cand.dep2_abs = dep_abs[leg2_train[b]][cj];
                cand.arr2_abs = arr_final;
                cand.wait_minutes = wait;
                cand.duration_minutes = duration;
                cand.detour_km = detour_km;
                pos = 0;
                while (pos < top_count &&
                       !transfer_plan_better(&cand, &top[pos],
                                             sort_mode)) {
                    ++pos;
                }
                if (pos >= MAX_TOP) {
                    continue;
                }
                if (top_count < MAX_TOP) {
                    ++top_count;
                }
                for (k = top_count - 1; k > pos; --k) {
                    top[k] = top[k - 1];
                }
                top[pos] = cand;
            }
        }
    }

    /* 按排好序的方案检查两程余票，输出可行方案 */
    {
        int produced = 0;

        for (i = 0; i < top_count && produced < max_out; ++i) {
            const Train *t1 =
                train_index_lookup(state, top[i].train1);
            const Train *t2 =
                train_index_lookup(state, top[i].train2);
            int free1;
            int free2;

            if (t1 == nullptr || t2 == nullptr) {
                continue;
            }
            free1 = count_segment_free_any(state, t1, top[i].from,
                                           top[i].transfer);
            free2 = count_segment_free_any(state, t2, top[i].transfer,
                                           top[i].to);
            if (free1 <= 0 || free2 <= 0) {
                continue;
            }
            top[i].free_seats1 = free1;
            top[i].free_seats2 = free2;
            out[produced++] = top[i];
        }
        if (count != nullptr) {
            *count = produced;
        }
    }
    return 0;
}


// 清空某车次当天全部座席占用（不删除编组）。
static void clear_train_seat_usage(RailsysState *state,
                                   const char *train_id)
{
    Group *g = group_find(state->groups, state->group_count, train_id);
    Coach *coach;

    if (g == nullptr) {
        return;
    }
    for (coach = g->head; coach != nullptr; coach = coach->next) {
        int slot;

        for (slot = 0; slot < coach->seats.capacity; ++slot) {
            if (coach->seats.slots[slot].used != 0) {
                (void)seat_free(&coach->seats,
                                coach->seats.slots[slot].id);
            }
        }
    }
}

// 判断路线库条目与当前车次经停序列是否一致。
static int route_matches_train(const RouteDef *route,
                               const char *to, int stop_count,
                               const char stops[][32])
{
    int k;

    if (strcmp(route->to, to) != 0) {
        return 0;
    }
    if (route->stop_count != stop_count) {
        return 0;
    }
    for (k = 0; k < stop_count; ++k) {
        if (strcmp(route->stops[k], stops[k]) != 0) {
            return 0;
        }
    }
    return 1;
}

// 修改某天某趟行程：更换执行列车、路线或出发时间。
int service_train_trip_update(RailsysState *state, const char *old_id,
                              const char *new_train_id,
                              const char *route_id_or_empty,
                              const char *depart, RailsysError *error)
{
    Train *old;
    char old_from[32];
    char old_to[32];
    char old_depart[8];
    char target_id[16];
    char old_stops[MAX_ROUTE_STOPS][32];
    int old_stop_count;
    int id_changed;
    int route_changed = 0;
    int dep_min;
    int pax = 0;
    int bookings = 0;
    int i;
    int k;
    const RouteDef *route = nullptr;
    Train actual;
    const char *stops[MAX_ROUTE_STOPS];

    railsys_error_clear(error);
    if (require_editable(state, error) != 0) {
        return -1;
    }
    old = train_index_lookup_mut(state, old_id);
    if (old == nullptr) {
        railsys_error_set(error, "train not found: %s", old_id);
        return -1;
    }
    if (new_train_id == nullptr || new_train_id[0] == '\0') {
        railsys_error_set(error, "请选择执行该行程的现有列车");
        return -1;
    }
    if (strlen(new_train_id) >= sizeof(target_id)) {
        railsys_error_set(error, "列车编号过长");
        return -1;
    }
    dep_min = parse_hhmm(depart);
    if (depart == nullptr || strlen(depart) != 5 || dep_min < 0 ||
        dep_min >= 24 * 60) {
        railsys_error_set(error, "出发时间格式错误（HH:MM）");
        return -1;
    }
    snprintf(target_id, sizeof(target_id), "%s", new_train_id);
    id_changed = strcmp(target_id, old_id) != 0;
    snprintf(old_from, sizeof(old_from), "%s", old->from);
    snprintf(old_to, sizeof(old_to), "%s", old->to);
    snprintf(old_depart, sizeof(old_depart), "%s", old->depart);
    old_stop_count = old->stop_count;
    for (k = 0; k < old_stop_count && k < MAX_ROUTE_STOPS; ++k) {
        snprintf(old_stops[k], sizeof(old_stops[k]), "%s",
                 old->stop_station[k]);
    }
    for (i = 0; i < state->passengers.length; ++i) {
        if (strcmp(state->passengers.data[i].train_id, old_id) == 0) {
            ++pax;
        }
    }
    for (i = 0; i < state->bookings.length; ++i) {
        if (strcmp(state->bookings.data[i].train_id, old_id) == 0) {
            ++bookings;
        }
    }
    if (route_id_or_empty != nullptr && route_id_or_empty[0] != '\0') {
        for (i = 0; i < state->routes.length; ++i) {
            if (strcmp(state->routes.data[i].id, route_id_or_empty) ==
                0) {
                route = &state->routes.data[i];
                break;
            }
        }
        if (route == nullptr) {
            railsys_error_set(error, "路线不存在: %s",
                              route_id_or_empty);
            return -1;
        }
        if (strcmp(route->from, old_from) != 0) {
            railsys_error_set(
                error, "路线出发站（%s）与车次出发站（%s）不一致",
                route->from, old_from);
            return -1;
        }
        if (route->is_daily != 0 && route->stop_count <= 0) {
            railsys_error_set(error, "路线数据不完整: %s", route->id);
            return -1;
        }
        route_changed = !route_matches_train(route, old_to,
                                             old_stop_count,
                                             old_stops);
    }
    if ((id_changed || route_changed) && (pax > 0 || bookings > 0)) {
        railsys_error_set(
            error,
            "该车次已有 %d 位乘客/%d 条售票记录，不能更换列车或路线，"
            "只能修改出发时间", pax, bookings);
        return -1;
    }
    if (id_changed) {
        const Train *tpl =
            seqlist_find_by_id((SeqList *)&state->templates, target_id);

        if (tpl == nullptr) {
            railsys_error_set(error, "请选择现有列车: %s", target_id);
            return -1;
        }
        {
            char actual_station[32];

            if (daily_template_station(state, target_id,
                                       state->current_date,
                                       actual_station) != 0) {
                snprintf(actual_station, sizeof(actual_station), "%s",
                         tpl->current_station);
            }
            if (strcmp(actual_station, old_from) != 0) {
                railsys_error_set(
                    error,
                    "列车当前站（%s）与车次出发站（%s）不一致，无法发车",
                    actual_station, old_from);
                return -1;
            }
        }
        if (train_index_lookup(state, target_id) != nullptr) {
            railsys_error_set(error, "该列车今日已开行: %s", target_id);
            return -1;
        }
    }
    if ((id_changed || route_changed) &&
        !train_has_formation(state, target_id)) {
        railsys_error_set(
            error, "列车 %s 尚未编组，请先在编组页完成编组后再发车",
            target_id);
        return -1;
    }
    memset(&actual, 0, sizeof(actual));
    snprintf(actual.id, sizeof(actual.id), "%s", target_id);
    snprintf(actual.from, sizeof(actual.from), "%s", old_from);
    snprintf(actual.to, sizeof(actual.to), "%s",
             route_changed ? route->to : old_to);
    snprintf(actual.depart, sizeof(actual.depart), "%s", depart);
    snprintf(actual.current_station, sizeof(actual.current_station),
             "%s", old_from);
    if (!rail_station_allowed_terminal(state, actual.from) ||
        !rail_station_allowed_terminal(state, actual.to)) {
        railsys_error_set(error, "路线端点必须为特等站或一等站");
        return -1;
    }
    if (route_changed) {
        if (route->stop_count > 0) {
            for (k = 0; k < route->stop_count; ++k) {
                stops[k] = route->stops[k];
            }
            if (route_plan_explicit(state, &actual, stops,
                                    route->stop_count, error) != 0) {
                return -1;
            }
        } else if (route_plan_train(state, &actual, error) != 0) {
            return -1;
        }
    } else if (old_stop_count > 0) {
        for (k = 0; k < old_stop_count; ++k) {
            stops[k] = old_stops[k];
        }
        if (route_plan_explicit(state, &actual, stops, old_stop_count,
                                error) != 0) {
            return -1;
        }
    } else if (route_plan_train(state, &actual, error) != 0) {
        return -1;
    }
    if (id_changed) {
        clear_train_seat_usage(state, old_id);
        if (seqlist_del_by_id(&state->trains, old_id) != 0) {
            railsys_error_set(error, "train not found: %s", old_id);
            return -1;
        }
        if (seqlist_add(&state->trains, &actual) != 0) {
            railsys_error_set(error, "车次数量已达上限");
            return -1;
        }
        train_index_rebuild(state);
        if (ensure_group_for_train(state, target_id, error) != 0) {
            return -1;
        }
    } else {
        if (route_changed) {
            clear_train_seat_usage(state, old_id);
        }
        old = train_index_lookup_mut(state, old_id);
        if (old == nullptr) {
            railsys_error_set(error, "train not found: %s", old_id);
            return -1;
        }
        *old = actual;
    }
    if (train_state_save(state, error) != 0 ||
        route_state_save(state, error) != 0) {
        return -1;
    }
    if (id_changed || route_changed) {
        if (group_save_state(state->groups, state->group_count,
                             error) != 0 ||
            seat_state_save(state->groups, state->group_count,
                            state->current_date, error) != 0) {
            return -1;
        }
    }
    (void)old_depart;
    return 0;
}
