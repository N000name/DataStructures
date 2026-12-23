#include "railsys.hpp"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cerrno>
#include <sys/stat.h>

// 线路末端站：允许作为车次始发/终到站，即使等级低于一等。
static const char *const kTerminalStations[] = {
    "庆元", "开化", "江山", "苍南", "千岛湖", "安吉",
    "湖州南浔", "嘉善", "嘉善南", "长兴", "长兴南", "玉环", "温州北"
};

// 车站等级名称，找不到站点时返回空串。
static const char *route_station_grade(const RailsysState *state,
                                       const char *station)
{
    int i;

    for (i = 0; i < state->stations.length; ++i) {
        if (strcmp(state->stations.data[i].station, station) == 0) {
            return state->stations.data[i].grade;
        }
    }
    return "";
}

// 判断站点能否作为车次始发/终到站。
int rail_station_allowed_terminal(const RailsysState *state,
                                  const char *station)
{
    const char *grade = route_station_grade(state, station);
    int i;
    size_t count = sizeof(kTerminalStations) / sizeof(kTerminalStations[0]);

    if (strstr(grade, "特等") != nullptr ||
        strstr(grade, "一等") != nullptr) {
        return 1;
    }
    for (i = 0; i < (int)count; ++i) {
        if (strcmp(kTerminalStations[i], station) == 0) {
            return 1;
        }
    }
    return 0;
}

// 站台停靠时间：特等 5 分钟、一等 3 分钟、其他 2 分钟。
static int route_dwell_minutes(const RailsysState *state,
                               const char *station)
{
    const char *grade = route_station_grade(state, station);

    if (strstr(grade, "特等") != nullptr) {
        return 5;
    }
    if (strstr(grade, "一等") != nullptr) {
        return 3;
    }
    return 2;
}

// 判断线路是否为高铁/客专线路。
static int route_line_is_hs(const char *line_id)
{
    static const char *const hs[] = {"L01", "L03", "L05", "L06", "L07",
                                     "L09", "L10", "L11", "L12", "L13",
                                     "L15", "L20", "L21", "L22"};
    size_t i;

    for (i = 0; i < sizeof(hs) / sizeof(hs[0]); ++i) {
        if (strcmp(hs[i], line_id) == 0) {
            return 1;
        }
    }
    return 0;
}

// 计算线路对该车次的偏好系数。
static double route_line_factor(const char *train_id, const char *line_id)
{
    int hs = route_line_is_hs(line_id);

    if (train_id[0] == 'K') {
        return hs ? 3.0 : 1.0;
    }
    return hs ? 1.0 : 1.6;
}

// 按车次首字母取平均运行速度（km/h）。
static double route_train_speed(const char *train_id)
{
    if (train_id[0] == 'G') {
        return 300.0;
    }
    if (train_id[0] == 'D') {
        return 250.0;
    }
    if (train_id[0] == 'C') {
        return 200.0;
    }
    if (train_id[0] == 'K') {
        return 120.0;
    }
    return 160.0;
}

// 把分钟数格式化为 HH:MM（自动按 24 小时取模）。
static void route_format_minutes(int minutes, char *out, size_t size)
{
    int hour;
    int minute;

    if (minutes < 0) {
        minutes = 0;
    }
    hour = (minutes / 60) % 24;
    minute = minutes % 60;
    snprintf(out, size, "%02d:%02d", hour, minute);
}

// 解析 HH:MM，失败返回 -1。
static int route_parse_hhmm(const char *text)
{
    if (text == nullptr || strlen(text) < 5 || text[2] != ':') {
        return -1;
    }
    return ((text[0] - '0') * 10 + (text[1] - '0')) * 60 +
           (text[3] - '0') * 10 + (text[4] - '0');
}

// 在站点表中查找站点下标，找不到返回 -1。
static int route_station_index(const RailsysState *state,
                               const char *station)
{
    int i;

    for (i = 0; i < state->stations.length; ++i) {
        if (strcmp(state->stations.data[i].station, station) == 0) {
            return i;
        }
    }
    return -1;
}

// 计算两站间的区间运行分钟数。
static int route_segment_minutes(double km, double speed)
{
    int minutes;

    if (km <= 0.0 || speed <= 0.0) {
        return 1;
    }
    minutes = (int)ceil(km * 60.0 / speed);
    return minutes < 1 ? 1 : minutes;
}

// 为车次规划路线并填充经停站、到发时刻。
int route_plan_train(const RailsysState *state, Train *train,
                     RailsysError *error)
{
    int n = state->stations.length;
    double dist[MAX_STATIONS];
    int prev[MAX_STATIONS];
    int visited[MAX_STATIONS];
    int from_index;
    int to_index;
    int i;
    int j;
    int current;
    int path[MAX_STATIONS];
    int path_count = 0;
    double speed;
    int total_minutes;
    char last_arrive[8];

    train->stop_count = 0;
    if (state->rail_lines.length == 0) {
        return 0;
    }
    from_index = route_station_index(state, train->from);
    to_index = route_station_index(state, train->to);
    if (from_index < 0 || to_index < 0) {
        railsys_error_set(error, "unknown station in route: %s -> %s",
                          train->from, train->to);
        return -1;
    }
    if (from_index == to_index) {
        railsys_error_set(error, "origin and destination are the same");
        return -1;
    }
    speed = route_train_speed(train->id);
    for (i = 0; i < n; ++i) {
        dist[i] = 1e18;
        prev[i] = -1;
        visited[i] = 0;
    }
    dist[from_index] = 0.0;
    for (;;) {
        int best = -1;

        for (i = 0; i < n; ++i) {
            if (visited[i] == 0 && dist[i] < 1e18 &&
                (best < 0 || dist[i] < dist[best])) {
                best = i;
            }
        }
        if (best < 0) {
            break;
        }
        visited[best] = 1;
        if (best == to_index) {
            break;
        }
        for (j = 0; j < state->rail_lines.length; ++j) {
            const RailLine *line = &state->rail_lines.data[j];
            int k;

            for (k = 0; k + 1 < line->stop_count; ++k) {
                int a = route_station_index(state,
                                            line->stops[k].station);
                int b = route_station_index(state,
                                            line->stops[k + 1].station);
                double km;
                int other;

                if (a < 0 || b < 0) {
                    continue;
                }
                km = line->stops[k + 1].km - line->stops[k].km;
                if (km < 0) {
                    km = -km;
                }
                if (a == best) {
                    other = b;
                } else if (b == best) {
                    other = a;
                } else {
                    continue;
                }
                if (km < 0.1) {
                    km = 0.1;
                }
                {
                    double cost = km *
                        route_line_factor(train->id, line->id) + 1.0;

                    if (dist[best] + cost < dist[other]) {
                        dist[other] = dist[best] + cost;
                        prev[other] = best;
                    }
                }
            }
        }
    }
    if (dist[to_index] >= 1e18) {
        railsys_error_set(error, "no rail route: %s -> %s",
                          train->from, train->to);
        return -1;
    }
    for (current = to_index; current >= 0 && path_count < MAX_STATIONS;
         current = prev[current]) {
        path[path_count++] = current;
    }
    if (path_count < 2 || path[path_count - 1] != from_index) {
        railsys_error_set(error, "failed to build route: %s -> %s",
                          train->from, train->to);
        return -1;
    }
    if (path_count > MAX_ROUTE_STOPS) {
        railsys_error_set(error, "route has too many stops: %s -> %s",
                          train->from, train->to);
        return -1;
    }
    for (i = 0; i < path_count / 2; ++i) {
        int tmp = path[i];

        path[i] = path[path_count - 1 - i];
        path[path_count - 1 - i] = tmp;
    }
    total_minutes = route_parse_hhmm(train->depart);
    if (total_minutes < 0) {
        total_minutes = 0;
    }
    for (i = 0; i < path_count; ++i) {
        int idx = path[i];
        const char *station = state->stations.data[idx].station;
        int dwell;
        int arrive_min;
        int depart_min;

        if (i == 0) {
            arrive_min = total_minutes;
            depart_min = total_minutes;
        } else {
            int prev_idx = path[i - 1];
            double km = 0.0;
            int line_i;

            for (line_i = 0; line_i < state->rail_lines.length; ++line_i) {
                const RailLine *line = &state->rail_lines.data[line_i];
                int k;

                for (k = 0; k + 1 < line->stop_count; ++k) {
                    const char *s1 = line->stops[k].station;
                    const char *s2 = line->stops[k + 1].station;

                    if ((strcmp(s1, state->stations.data[prev_idx]
                                       .station) == 0 &&
                         strcmp(s2, station) == 0) ||
                        (strcmp(s2, state->stations.data[prev_idx]
                                       .station) == 0 &&
                         strcmp(s1, station) == 0)) {
                        km = line->stops[k + 1].km - line->stops[k].km;
                        if (km < 0) {
                            km = -km;
                        }
                        break;
                    }
                }
                if (km > 0.0) {
                    break;
                }
            }
            if (km < 0.1) {
                km = 0.1;
            }
            arrive_min = total_minutes +
                         route_segment_minutes(km, speed);
            total_minutes = arrive_min;
            dwell = (i == path_count - 1)
                        ? 0 : route_dwell_minutes(state, station);
            depart_min = arrive_min + dwell;
            total_minutes = depart_min;
        }
        snprintf(train->stop_station[train->stop_count],
                 sizeof(train->stop_station[0]), "%s", station);
        route_format_minutes(arrive_min,
                             train->stop_arrive[train->stop_count],
                             sizeof(train->stop_arrive[0]));
        route_format_minutes(depart_min,
                             train->stop_depart[train->stop_count],
                             sizeof(train->stop_depart[0]));
        ++train->stop_count;
    }
    snprintf(last_arrive, sizeof(last_arrive), "%s",
             train->stop_arrive[train->stop_count - 1]);
    snprintf(train->arrive, sizeof(train->arrive), "%s", last_arrive);
    return 0;
}

// 保存当前日期所有车次的经停路线。
int route_state_save(const RailsysState *state, RailsysError *error)
{
    char path[256];
    FILE *file;
    int i;
    int k;

    (void)mkdir("data/state/routes", 0755);
    snprintf(path, sizeof(path), "data/state/routes/%s.csv",
             state->current_date);
    file = fopen(path, "w");
    if (file == nullptr) {
        railsys_error_set(error, "cannot write route file: %s", path);
        return -1;
    }
    if (fprintf(file, "train_id,seq,station,arrive,depart\n") < 0) {
        fclose(file);
        railsys_error_set(error, "cannot write route file: %s", path);
        return -1;
    }
    for (i = 0; i < state->trains.length; ++i) {
        const Train *train = &state->trains.data[i];

        for (k = 0; k < train->stop_count; ++k) {
            if (fprintf(file, "%s,%d,%s,%s,%s\n", train->id, k + 1,
                        train->stop_station[k],
                        train->stop_arrive[k],
                        train->stop_depart[k]) < 0) {
                fclose(file);
                railsys_error_set(error,
                                  "cannot write route file: %s", path);
                return -1;
            }
        }
    }
    if (fclose(file) != 0) {
        railsys_error_set(error, "cannot write route file: %s", path);
        return -1;
    }
    return 0;
}

// 装载指定日期的车次经停路线。
int route_state_load(RailsysState *state, const char *date,
                     RailsysError *error)
{
    char path[256];
    FILE *file;
    char line[256];
    int i;

    for (i = 0; i < state->trains.length; ++i) {
        state->trains.data[i].stop_count = 0;
    }
    snprintf(path, sizeof(path), "data/state/routes/%s.csv", date);
    file = fopen(path, "r");
    if (file == nullptr) {
        if (errno == ENOENT) {
            return 0;
        }
        railsys_error_set(error, "cannot open route file: %s", path);
        return -1;
    }
    if (fgets(line, sizeof(line), file) == nullptr) {
        fclose(file);
        return 0;
    }
    while (fgets(line, sizeof(line), file) != nullptr) {
        char *fields[5];
        int count = 0;
        char *cursor = line;
        Train *train;
        int seq;

        while (count < 5) {
            char *comma;

            fields[count++] = cursor;
            comma = strchr(cursor, ',');
            if (comma == nullptr) {
                break;
            }
            *comma = '\0';
            cursor = comma + 1;
            if (count == 5) {
                break;
            }
        }
        if (count != 5) {
            continue;
        }
        {
            char *nl = strpbrk(fields[4], "\r\n");

            if (nl != nullptr) {
                *nl = '\0';
            }
        }
        train = seqlist_find_by_id((SeqList *)&state->trains, fields[0]);
        if (train == nullptr) {
            continue;
        }
        seq = atoi(fields[1]) - 1;
        if (seq < 0 || seq >= MAX_ROUTE_STOPS) {
            continue;
        }
        if (strlen(fields[2]) >= sizeof(train->stop_station[0])) {
            continue;
        }
        memset(train->stop_station[seq], 0,
               sizeof(train->stop_station[seq]));
        snprintf(train->stop_station[seq],
                 sizeof(train->stop_station[seq]), "%s", fields[2]);
        snprintf(train->stop_arrive[seq],
                 sizeof(train->stop_arrive[seq]), "%s",
                 strlen(fields[3]) < sizeof(train->stop_arrive[0])
                     ? fields[3] : "");
        snprintf(train->stop_depart[seq],
                 sizeof(train->stop_depart[seq]), "%s",
                 strlen(fields[4]) < sizeof(train->stop_depart[0])
                     ? fields[4] : "");
        if (seq + 1 > train->stop_count) {
            train->stop_count = seq + 1;
        }
    }
    fclose(file);
    return 0;
}


// 取该站点该字头的下一个轮换终点，并推进轮换计数。
int station_route_take(StationRoutePoolList *pools, const char *station,
                       char prefix, char *out, size_t size)
{
    int i;

    for (i = 0; i < pools->length; ++i) {
        StationRoutePool *pool = &pools->data[i];

        if (pool->prefix == prefix &&
            strcmp(pool->station, station) == 0 &&
            pool->count > 0) {
            int index = pool->next_index % pool->count;

            if (index < 0) {
                index = 0;
            }
            snprintf(out, size, "%s", pool->destinations[index]);
            pool->next_index = (index + 1) % pool->count;
            return 0;
        }
    }
    return -1;
}

// 保存轮换计数。
int rotation_save(const StationRoutePoolList *pools, RailsysError *error)
{
    FILE *file;
    int i;

    (void)mkdir("data/state", 0755);
    file = fopen("data/state/rotation.csv", "w");
    if (file == nullptr) {
        railsys_error_set(error, "cannot write rotation file");
        return -1;
    }
    if (fprintf(file, "station,prefix,next\n") < 0) {
        fclose(file);
        railsys_error_set(error, "cannot write rotation file");
        return -1;
    }
    for (i = 0; i < pools->length; ++i) {
        const StationRoutePool *pool = &pools->data[i];

        if (fprintf(file, "%s,%c,%d\n", pool->station, pool->prefix,
                    pool->next_index) < 0) {
            fclose(file);
            railsys_error_set(error, "cannot write rotation file");
            return -1;
        }
    }
    if (fclose(file) != 0) {
        railsys_error_set(error, "cannot write rotation file");
        return -1;
    }
    return 0;
}

// 装载轮换计数。
int rotation_load(StationRoutePoolList *pools, RailsysError *error)
{
    FILE *file;
    char line[128];

    file = fopen("data/state/rotation.csv", "r");
    if (file == nullptr) {
        return 0;
    }
    if (fgets(line, sizeof(line), file) == nullptr) {
        fclose(file);
        return 0;
    }
    while (fgets(line, sizeof(line), file) != nullptr) {
        char *station = strtok(line, ",\r\n");
        char *prefix = strtok(nullptr, ",\r\n");
        char *next_text = strtok(nullptr, ",\r\n");
        int i;

        if (station == nullptr || prefix == nullptr ||
            next_text == nullptr) {
            continue;
        }
        for (i = 0; i < pools->length; ++i) {
            if (pools->data[i].prefix == prefix[0] &&
                strcmp(pools->data[i].station, station) == 0) {
                pools->data[i].next_index = atoi(next_text);
                break;
            }
        }
    }
    (void)error;
    fclose(file);
    return 0;
}


// 查找两相邻站之间的区间里程，找不到返回 -1。
static double route_pair_km(const RailsysState *state, const char *a,
                            const char *b)
{
    double best = -1.0;
    int i;
    int k;

    for (i = 0; i < state->rail_lines.length; ++i) {
        const RailLine *line = &state->rail_lines.data[i];

        for (k = 0; k + 1 < line->stop_count; ++k) {
            const char *s1 = line->stops[k].station;
            const char *s2 = line->stops[k + 1].station;

            if ((strcmp(s1, a) == 0 && strcmp(s2, b) == 0) ||
                (strcmp(s1, b) == 0 && strcmp(s2, a) == 0)) {
                double km = line->stops[k + 1].km - line->stops[k].km;

                if (km < 0) {
                    km = -km;
                }
                if (best < 0.0 || km < best) {
                    best = km;
                }
            }
        }
    }
    return best;
}

// 按给定经停站序列生成到发时刻。
int route_plan_explicit(const RailsysState *state, Train *train,
                        const char *const *stops, int stop_count,
                        RailsysError *error)
{
    double speed;
    int total_minutes;
    int i;

    if (stop_count < 2 || stop_count > MAX_ROUTE_STOPS) {
        railsys_error_set(error, "invalid route stop count: %d",
                          stop_count);
        return -1;
    }
    speed = route_train_speed(train->id);
    total_minutes = route_parse_hhmm(train->depart);
    if (total_minutes < 0) {
        total_minutes = 0;
    }
    train->stop_count = 0;
    for (i = 0; i < stop_count; ++i) {
        int arrive_min;
        int depart_min;

        if (route_station_index(state, stops[i]) < 0) {
            railsys_error_set(error, "unknown station in route: %s",
                              stops[i]);
            return -1;
        }
        if (i == 0) {
            arrive_min = total_minutes;
            depart_min = total_minutes;
        } else {
            double km = route_pair_km(state, stops[i - 1], stops[i]);
            int dwell;

            if (km < 0.0) {
                railsys_error_set(
                    error, "stations not adjacent: %s -> %s",
                    stops[i - 1], stops[i]);
                return -1;
            }
            if (km < 0.1) {
                km = 0.1;
            }
            arrive_min = total_minutes +
                         route_segment_minutes(km, speed);
            dwell = (i == stop_count - 1)
                        ? 0 : route_dwell_minutes(state, stops[i]);
            depart_min = arrive_min + dwell;
            total_minutes = depart_min;
        }
        snprintf(train->stop_station[train->stop_count],
                 sizeof(train->stop_station[0]), "%s", stops[i]);
        route_format_minutes(arrive_min,
                             train->stop_arrive[train->stop_count],
                             sizeof(train->stop_arrive[0]));
        route_format_minutes(depart_min,
                             train->stop_depart[train->stop_count],
                             sizeof(train->stop_depart[0]));
        ++train->stop_count;
    }
    snprintf(train->arrive, sizeof(train->arrive), "%s",
             train->stop_arrive[train->stop_count - 1]);
    return 0;
}
