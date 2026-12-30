// src/state.cpp - 日期化核心状态、持久化、旧状态迁移与过期数据清理

#include "railsys.hpp"

#include <cerrno>
#include <cstdarg>
#include <cstdio>
#include <cstring>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#define PATH_TEXT 512

static const char kTrainDataPath[] = "data/trains.csv";
static const char kStationDataPath[] = "data/stations.csv";
static const char kStateRoot[] = "data/state";
static const char kTrainDateDir[] = "data/state/trains";
static const char kSeatDateDir[] = "data/state/seats";
static const char kGroupDir[] = "data/state/groups";
static const char kLegacySeatPath[] = "data/state/seats/seats.csv";

// 清空错误文本。
void railsys_error_clear(RailsysError *error)
{
    if (error != nullptr) {
        error->message[0] = '\0';
    }
}

// 按 printf 风格写入错误文本。
void railsys_error_set(RailsysError *error, const char *format, ...)
{
    va_list args;

    if (error == nullptr) {
        return;
    }
    va_start(args, format);
    vsnprintf(error->message, sizeof(error->message), format, args);
    va_end(args);
}

// 创建目录，已存在视为成功。
static int ensure_dir(const char *path, RailsysError *error)
{
    if (mkdir(path, 0755) == 0 || errno == EEXIST) {
        return 0;
    }
    railsys_error_set(error, "cannot create directory: %s", path);
    return -1;
}

// 确认状态根目录和日期子目录存在。
static int ensure_state_dirs(RailsysError *error)
{
    if (ensure_dir(kStateRoot, error) != 0 ||
        ensure_dir(kTrainDateDir, error) != 0 ||
        ensure_dir(kSeatDateDir, error) != 0 ||
        ensure_dir(kGroupDir, error) != 0) {
        return -1;
    }
    return 0;
}

// 判断普通文件是否存在。
static int file_exists(const char *path)
{
    FILE *file = fopen(path, "r");

    if (file == nullptr) {
        return 0;
    }
    fclose(file);
    return 1;
}

// 构造某日期目录下的 YYYY-MM-DD.csv 路径。
static int build_date_path(char *out, size_t size, const char *dir,
                           const char *date)
{
    int written = snprintf(out, size, "%s/%s.csv", dir, date);

    return (written > 0 && (size_t)written < size) ? 0 : -1;
}

// 将车次顺序表写入指定路径，成功返回 0。
static int save_trains_path(const SeqList *list, const char *path,
                            RailsysError *error)
{
    FILE *file;
    int i;

    file = fopen(path, "w");
    if (file == nullptr) {
        railsys_error_set(error, "cannot write state file: %s", path);
        return -1;
    }
    if (fprintf(file, "id,from,to,depart,arrive,current_station\n") < 0) {
        fclose(file);
        railsys_error_set(error, "cannot write state file: %s", path);
        return -1;
    }
    for (i = 0; i < list->length; ++i) {
        if (fprintf(file, "%s,%s,%s,%s,%s,%s\n",
                    list->data[i].id, list->data[i].from,
                    list->data[i].to, list->data[i].depart,
                    list->data[i].arrive,
                    list->data[i].current_station) < 0) {
            fclose(file);
            railsys_error_set(error, "cannot write state file: %s", path);
            return -1;
        }
    }
    if (fclose(file) != 0) {
        railsys_error_set(error, "cannot write state file: %s", path);
        return -1;
    }
    return 0;
}

// 若目标日期文件不存在，则创建只有表头的空车次文件。
static int ensure_train_file(const RailsysState *state, const char *date,
                             RailsysError *error)
{
    char path[PATH_TEXT];
    SeqList empty;

    (void)state;
    if (build_date_path(path, sizeof(path), kTrainDateDir, date) != 0) {
        railsys_error_set(error, "date file path is too long");
        return -1;
    }
    if (file_exists(path)) {
        return 0;
    }
    seqlist_init(&empty);
    return save_trains_path(&empty, path, error);
}

// 从 data/trains.csv 装载车次模板库。
int train_catalog_load(RailsysState *state, RailsysError *error)
{
    int count = 0;

    seqlist_init(&state->templates);
    if (load_train_templates(kTrainDataPath, state->templates.data,
                             MAX_TRAINS, &count, error) != 0) {
        return -1;
    }
    state->templates.length = count;
    return 0;
}

// 若当天座席文件不存在，则迁移旧版无日期座席文件。
static void migrate_legacy_seat_file(const RailsysState *state,
                                     const char *date)
{
    char path[PATH_TEXT];
    FILE *source;
    FILE *target;
    char buffer[4096];
    size_t length;

    if (strcmp(date, state->today) != 0 ||
        build_date_path(path, sizeof(path), kSeatDateDir, date) != 0 ||
        file_exists(path) || !file_exists(kLegacySeatPath)) {
        return;
    }
    source = fopen(kLegacySeatPath, "rb");
    if (source == nullptr) {
        return;
    }
    target = fopen(path, "wb");
    if (target == nullptr) {
        fclose(source);
        return;
    }
    while ((length = fread(buffer, 1, sizeof(buffer), source)) > 0) {
        if (fwrite(buffer, 1, length, target) != length) {
            break;
        }
    }
    fclose(source);
    fclose(target);
}

// 删除目录中早于指定日期的日期文件。
static int cleanup_date_dir(const char *dir, const char *cutoff,
                            RailsysError *error)
{
    DIR *directory;
    struct dirent *entry;

    directory = opendir(dir);
    if (directory == nullptr) {
        if (errno == ENOENT) {
            return 0;
        }
        railsys_error_set(error, "cannot open state directory: %s", dir);
        return -1;
    }
    while ((entry = readdir(directory)) != nullptr) {
        char date[DATE_TEXT];
        char path[PATH_TEXT];
        size_t name_length;

        if (entry->d_name[0] == '.') {
            continue;
        }
        name_length = strlen(entry->d_name);
        if (name_length != 14 ||
            strcmp(entry->d_name + 10, ".csv") != 0) {
            continue;
        }
        memcpy(date, entry->d_name, 10);
        date[10] = '\0';
        if (!date_is_valid(date) || date_compare(date, cutoff) >= 0) {
            continue;
        }
        if (build_date_path(path, sizeof(path), dir, date) != 0) {
            closedir(directory);
            railsys_error_set(error, "date file path is too long");
            return -1;
        }
        if (unlink(path) != 0) {
            closedir(directory);
            railsys_error_set(error, "cannot remove old date file: %s",
                              path);
            return -1;
        }
    }
    closedir(directory);
    return 0;
}

// 清理早于 today-7 的车次和座席日期文件。
static int cleanup_old_dates(const char *today, RailsysError *error)
{
    char cutoff[DATE_TEXT];

    if (date_add_days(today, -7, cutoff) != 0) {
        railsys_error_set(error, "cannot calculate retention cutoff");
        return -1;
    }
    if (cleanup_date_dir(kTrainDateDir, cutoff, error) != 0) {
        return -1;
    }
    return cleanup_date_dir(kSeatDateDir, cutoff, error);
}

// 初始化核心状态为空车次表和空编组表。
void railsys_state_init(RailsysState *state)
{
    seqlist_init(&state->trains);
    train_index_init(&state->train_index);
    seqlist_init(&state->templates);
    state->stations.length = 0;
    hash_table_init(&state->station_index);
    state->coach_types.length = 0;
    state->formation_templates.length = 0;
    state->rail_lines.length = 0;
    state->station_routes.length = 0;
    state->daily_plan.length = 0;
    state->routes.length = 0;
    state->passengers.length = 0;
    state->bookings.length = 0;
    group_init_all(state->groups, &state->group_count);
    state->current_date[0] = '\0';
    state->today[0] = '\0';
}

// 校验日期是否可查看并准备目录与过期数据清理。
static int prepare_date(RailsysState *state, const char *date,
                        RailsysError *error)
{
    char now[DATE_TEXT];

    if (date_today(now) != 0) {
        railsys_error_set(error, "cannot determine today's date");
        return -1;
    }
    if (!date_is_valid(date)) {
        railsys_error_set(error, "invalid date: %s", date);
        return -1;
    }
    if (!date_can_view(date, now)) {
        railsys_error_set(error,
                          "date out of range: %s (today-7 .. today+15)",
                          date);
        return -1;
    }
    snprintf(state->today, sizeof(state->today), "%s", now);
    if (ensure_state_dirs(error) != 0) {
        return -1;
    }
    return cleanup_old_dates(now, error);
}

// 装载指定日期的车次、共享编组和座席状态，成功返回 0。
int railsys_state_load_date(RailsysState *state, const char *date,
                            RailsysError *error)
{
    railsys_error_clear(error);
    if (prepare_date(state, date, error) != 0) {
        return -1;
    }
    snprintf(state->current_date, sizeof(state->current_date), "%s", date);
    group_init_all(state->groups, &state->group_count);
    if (load_stations(kStationDataPath, &state->stations, error) != 0) {
        return -1;
    }
    station_index_build(state);
    if (coach_types_load(&state->coach_types, error) != 0) {
        return -1;
    }
    if (formation_templates_load(&state->formation_templates,
                                 &state->coach_types, error) != 0) {
        return -1;
    }
    if (load_rail_lines("data/rail_lines.csv", &state->rail_lines,
                        error) != 0) {
        return -1;
    }
    if (load_station_routes("data/station_routes.csv",
                            &state->station_routes, error) != 0) {
        return -1;
    }
    if (load_daily_plan("data/daily_plan.csv", &state->daily_plan,
                        error) != 0) {
        return -1;
    }
    if (load_routes("data/routes.csv", &state->routes, error) != 0) {
        return -1;
    }
    rotation_load(&state->station_routes, error);
    if (group_load_state(state->groups, &state->group_count,
                         &state->coach_types, error) != 0) {
        return -1;
    }
    if (train_catalog_load(state, error) != 0) {
        return -1;
    }
    if (train_state_load(state, error) != 0) {
        return -1;
    }
    if (route_state_load(state, date, error) != 0) {
        return -1;
    }
    if (service_ensure_daily_trains(state, error) != 0) {
        return -1;
    }
    migrate_legacy_seat_file(state, date);
    group_reset_seats(state->groups, state->group_count);
    if (seat_state_load(state->groups, state->group_count, date,
                        error) != 0) {
        return -1;
    }
    if (booking_state_load(&state->bookings, date, error) != 0) {
        return -1;
    }
    if (passenger_state_load(&state->passengers, date, error) != 0) {
        return -1;
    }
    return train_index_persist_btree(state, error);
}

// 在已装载编组的基础上切换到另一个日期，成功返回 0。
int railsys_state_switch_date(RailsysState *state, const char *date,
                              RailsysError *error)
{
    railsys_error_clear(error);
    if (prepare_date(state, date, error) != 0) {
        return -1;
    }
    snprintf(state->current_date, sizeof(state->current_date), "%s", date);
    if (train_state_load(state, error) != 0) {
        return -1;
    }
    if (route_state_load(state, date, error) != 0) {
        return -1;
    }
    if (service_ensure_daily_trains(state, error) != 0) {
        return -1;
    }
    migrate_legacy_seat_file(state, date);
    group_reset_seats(state->groups, state->group_count);
    if (seat_state_load(state->groups, state->group_count, date,
                        error) != 0) {
        return -1;
    }
    return train_index_persist_btree(state, error);
}

// 装载日期车次文件，不存在时创建只有表头的空文件。
int train_state_load(RailsysState *state, RailsysError *error)
{
    char path[PATH_TEXT];
    int count = 0;

    if (ensure_train_file(state, state->current_date, error) != 0) {
        return -1;
    }
    if (build_date_path(path, sizeof(path), kTrainDateDir,
                        state->current_date) != 0) {
        railsys_error_set(error, "date file path is too long");
        return -1;
    }
    seqlist_init(&state->trains);
    train_index_rebuild(state);
    if (load_trains(path, state->trains.data, MAX_TRAINS, &count,
                    error) != 0) {
        return -1;
    }
    state->trains.length = count;
    train_index_rebuild(state);
    return 0;
}

// 将当前日期的车次顺序表保存到对应日期文件。
int train_state_save(const RailsysState *state, RailsysError *error)
{
    char path[PATH_TEXT];

    if (build_date_path(path, sizeof(path), kTrainDateDir,
                        state->current_date) != 0) {
        railsys_error_set(error, "date file path is too long");
        return -1;
    }
    if (save_trains_path(&state->trains, path, error) != 0) {
        return -1;
    }
    return train_index_persist_btree(state, error);
}

// 释放全部编组中的车厢节点并重置状态。
void railsys_state_destroy(RailsysState *state)
{
    group_destroy_all(state->groups, state->group_count);
    state->group_count = 0;
    train_index_destroy(&state->train_index);
    seqlist_init(&state->trains);
    seqlist_init(&state->templates);
    state->stations.length = 0;
    hash_table_destroy(&state->station_index);
    state->coach_types.length = 0;
    state->formation_templates.length = 0;
    state->rail_lines.length = 0;
    state->station_routes.length = 0;
    state->daily_plan.length = 0;
    state->routes.length = 0;
    state->passengers.length = 0;
    state->bookings.length = 0;
    state->current_date[0] = '\0';
    state->today[0] = '\0';
}