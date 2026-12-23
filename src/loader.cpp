// src/loader.cpp - 从 CSV 文件装载车次数据

#include "railsys.hpp"

#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cerrno>
#include <sys/stat.h>
#include <stdlib.h>
#include <cstring>

#define LINE_SIZE 1024

// CSV 中必需列的逻辑编号，用于按表头建立下标映射。
enum {
    COL_ID,
    COL_FROM,
    COL_TO,
    COL_DEPART,
    COL_ARRIVE,
    COL_CURRENT,
    COL_COUNT
};

static const char *const kColumnNames[COL_COUNT] = {
    "id",
    "from",
    "to",
    "depart",
    "arrive",
    "current_station"
};

// 去掉行尾的换行符和回车符。
static void strip_line_end(char *line)
{
    size_t len = strlen(line);

    while (len > 0 &&
           (line[len - 1] == '\n' || line[len - 1] == '\r')) {
        line[len - 1] = '\0';
        --len;
    }
}

// 按列名查找每个必需列在表头中的下标，成功返回 0。
static int map_header(char *header, const char *path,
                      int *column, int *field_count,
                      RailsysError *error)
{
    char *token;
    int i;

    for (i = 0; i < COL_COUNT; ++i) {
        column[i] = -1;
    }

    *field_count = 0;
    token = strtok(header, ",");
    while (token != nullptr) {
        for (i = 0; i < COL_COUNT; ++i) {
            if (strcmp(token, kColumnNames[i]) == 0) {
                column[i] = *field_count;
            }
        }
        ++(*field_count);
        token = strtok(nullptr, ",");
    }

    for (i = 0; i < COL_COUNT; ++i) {
        if (column[i] < 0) {
            railsys_error_set(error, "bad header in %s", path);
            return -1;
        }
    }

    return 0;
}

// 将源文本复制到定长字段并保证以 '\0' 结尾。
static void copy_field(char *dest, size_t size, const char *src)
{
    size_t len = strlen(src);

    if (len >= size) {
        len = size - 1;
    }
    memcpy(dest, src, len);
    dest[len] = '\0';
}

// 从 CSV 文件装载车次，成功返回 0，失败返回 -1。
int load_trains(const char *path, Train *out, int max, int *count,
                RailsysError *error)
{
    FILE *file;
    char header[LINE_SIZE];
    char line[LINE_SIZE];
    int column[COL_COUNT];
    int header_fields;
    int line_no = 1;
    int i;

    *count = 0;
    file = fopen(path, "r");
    if (file == nullptr) {
        railsys_error_set(error, "cannot open data file: %s", path);
        return -1;
    }

    if (fgets(header, sizeof(header), file) == nullptr) {
        fclose(file);
        railsys_error_set(error, "bad header in %s", path);
        return -1;
    }
    strip_line_end(header);
    if (map_header(header, path, column, &header_fields, error) != 0) {
        fclose(file);
        return -1;
    }

    while (fgets(line, sizeof(line), file) != nullptr) {
        char *values[COL_COUNT] = {nullptr};
        char *token;
        int field_count = 0;
        Train train;

        ++line_no;
        strip_line_end(line);

        token = strtok(line, ",");
        while (token != nullptr) {
            for (i = 0; i < COL_COUNT; ++i) {
                if (column[i] == field_count) {
                    values[i] = token;
                }
            }
            ++field_count;
            token = strtok(nullptr, ",");
        }

        if (field_count != header_fields) {
            fclose(file);
            railsys_error_set(error, "line %d has %d fields",
                              line_no, field_count);
            return -1;
        }

        if (*count >= max) {
            fclose(file);
            railsys_error_set(error, "too many trains in %s", path);
            return -1;
        }

        copy_field(train.id, sizeof(train.id), values[COL_ID]);
        copy_field(train.from, sizeof(train.from), values[COL_FROM]);
        copy_field(train.to, sizeof(train.to), values[COL_TO]);
        copy_field(train.depart, sizeof(train.depart), values[COL_DEPART]);
        copy_field(train.arrive, sizeof(train.arrive), values[COL_ARRIVE]);
        copy_field(train.current_station,
                   sizeof(train.current_station), values[COL_CURRENT]);

        out[*count] = train;
        ++(*count);
    }

    fclose(file);
    return 0;
}

// 初始化数据加载模块；本阶段保留空实现。
void loader_init(void)
{
}
// 从 CSV 文件装载站点总表，成功返回 0。
int load_stations(const char *path, StationList *out, RailsysError *error)
{
    FILE *file;
    char line[256];
    int line_no = 0;

    out->length = 0;
    file = fopen(path, "r");
    if (file == nullptr) {
        railsys_error_set(error, "cannot open data file: %s", path);
        return -1;
    }
    if (fgets(line, sizeof(line), file) == nullptr) {
        fclose(file);
        railsys_error_set(error, "bad station header in %s", path);
        return -1;
    }
    while (fgets(line, sizeof(line), file) != nullptr) {
        char *city;
        char *station;
        char *grade;

        ++line_no;
        city = strtok(line, ",\r\n");
        station = strtok(nullptr, ",\r\n");
        grade = strtok(nullptr, ",\r\n");
        if (city == nullptr || station == nullptr) {
            fclose(file);
            railsys_error_set(error, "bad station line %d in %s",
                              line_no + 1, path);
            return -1;
        }
        if (out->length >= MAX_STATIONS) {
            fclose(file);
            railsys_error_set(error, "too many stations in %s", path);
            return -1;
        }
        copy_field(out->data[out->length].city,
                   sizeof(out->data[out->length].city), city);
        copy_field(out->data[out->length].station,
                   sizeof(out->data[out->length].station), station);
        copy_field(out->data[out->length].grade,
                   sizeof(out->data[out->length].grade),
                   grade != nullptr ? grade : "二等站");
        ++out->length;
    }
    fclose(file);
    return 0;
}

// 按站点名称查找，找不到返回 nullptr。
const Station *station_find(const StationList *stations,
                            const char *station_name)
{
    int i;

    for (i = 0; i < stations->length; ++i) {
        if (strcmp(stations->data[i].station, station_name) == 0) {
            return &stations->data[i];
        }
    }
    return nullptr;
}

// 装载只有编号和当前站的车次模板。
int load_train_templates(const char *path, Train *out, int max,
                         int *count, RailsysError *error)
{
    FILE *file;
    char line[256];
    int line_no = 0;

    *count = 0;
    file = fopen(path, "r");
    if (file == nullptr) {
        railsys_error_set(error, "cannot open data file: %s", path);
        return -1;
    }
    if (fgets(line, sizeof(line), file) == nullptr) {
        fclose(file);
        railsys_error_set(error, "bad train template header in %s", path);
        return -1;
    }
    while (fgets(line, sizeof(line), file) != nullptr) {
        char *id;
        char *station;
        char *extra;
        Train train;

        ++line_no;
        id = strtok(line, ",\r\n");
        station = strtok(nullptr, ",\r\n");
        extra = strtok(nullptr, ",\r\n");
        if (id == nullptr || station == nullptr || extra != nullptr) {
            fclose(file);
            railsys_error_set(error, "bad train template line %d in %s",
                              line_no + 1, path);
            return -1;
        }
        if (*count >= max) {
            fclose(file);
            railsys_error_set(error, "too many train templates in %s",
                              path);
            return -1;
        }
        memset(&train, 0, sizeof(train));
        copy_field(train.id, sizeof(train.id), id);
        copy_field(train.current_station, sizeof(train.current_station),
                   station);
        out[*count] = train;
        ++*count;
    }
    fclose(file);
    return 0;
}


// 从 CSV 装载车厢类型定义。
int coach_types_load(CoachTypeList *types, RailsysError *error)
{
    FILE *file;
    char line[256];
    int line_no = 0;

    types->length = 0;
    file = fopen("data/coach_types.csv", "r");
    if (file == nullptr) {
        railsys_error_set(error, "cannot open data file: %s",
                          "data/coach_types.csv");
        return -1;
    }
    if (fgets(line, sizeof(line), file) == nullptr) {
        fclose(file);
        railsys_error_set(error, "bad coach type header");
        return -1;
    }
    while (fgets(line, sizeof(line), file) != nullptr) {
        char *fields[11];
        int field_count = 0;
        char *token = strtok(line, ",\r\n");
        CoachType type;

        ++line_no;
        while (token != nullptr && field_count < 11) {
            fields[field_count++] = token;
            token = strtok(nullptr, ",\r\n");
        }
        if (field_count != 11 || types->length >= MAX_COACH_TYPES) {
            fclose(file);
            railsys_error_set(error, "bad coach type at line %d",
                              line_no + 1);
            return -1;
        }
        memset(&type, 0, sizeof(type));
        copy_field(type.id, sizeof(type.id), fields[0]);
        copy_field(type.name, sizeof(type.name), fields[1]);
        type.is_sleeper = atoi(fields[3]);
        type.min_per_row = atoi(fields[4]);
        type.max_per_row = atoi(fields[5]);
        type.rows = atoi(fields[6]);
        type.capacity = atoi(fields[8]);
        type.aisle_after = atoi(fields[9]);
        type.row_separator = atoi(fields[10]);
        type.columns = type.max_per_row;
        type.is_dining = (strcmp(type.id, "dining") == 0) ? 1 : 0;
        if (type.capacity < 0 || type.capacity > SEAT_TOTAL ||
            type.rows < 0 || type.columns < 0) {
            fclose(file);
            railsys_error_set(error, "bad coach type at line %d",
                              line_no + 1);
            return -1;
        }
        types->data[types->length++] = type;
    }
    fclose(file);
    return 0;
}

// 按类型编号查找。
const CoachType *coach_type_find(const CoachTypeList *types,
                                 const char *type_id)
{
    int i;

    for (i = 0; i < types->length; ++i) {
        if (strcmp(types->data[i].id, type_id) == 0) {
            return &types->data[i];
        }
    }
    return nullptr;
}

// 从 CSV 装载编组模板；文件不存在或只有表头时为空模板表。
int formation_templates_load(FormationTemplateList *templates,
                             const CoachTypeList *types,
                             RailsysError *error)
{
    FILE *file;
    char line[512];
    int line_no = 0;

    templates->length = 0;
    file = fopen("data/formation_templates.csv", "r");
    if (file == nullptr) {
        if (errno == ENOENT) {
            return 0;
        }
        railsys_error_set(error, "cannot open formation templates");
        return -1;
    }
    if (fgets(line, sizeof(line), file) == nullptr) {
        fclose(file);
        railsys_error_set(error, "bad formation template header");
        return -1;
    }
    while (fgets(line, sizeof(line), file) != nullptr) {
        char *id;
        char *name;
        char *types_text;
        char *extra;
        char *token;
        FormationTemplate *tmpl;

        ++line_no;
        id = strtok(line, ",\r\n");
        name = strtok(nullptr, ",\r\n");
        types_text = strtok(nullptr, "\r\n");
        extra = strtok(nullptr, "\r\n");
        if (id == nullptr || name == nullptr || types_text == nullptr ||
            extra != nullptr ||
            templates->length >= MAX_FORMATION_TEMPLATES) {
            fclose(file);
            railsys_error_set(error, "bad formation template at line %d",
                              line_no + 1);
            return -1;
        }
        tmpl = &templates->data[templates->length];
        memset(tmpl, 0, sizeof(*tmpl));
        copy_field(tmpl->id, sizeof(tmpl->id), id);
        copy_field(tmpl->name, sizeof(tmpl->name), name);
        token = strtok(types_text, "|");
        while (token != nullptr) {
            if (tmpl->coach_count >= MAX_TEMPLATE_COACHES ||
                coach_type_find(types, token) == nullptr) {
                fclose(file);
                railsys_error_set(error,
                                  "bad formation template at line %d",
                                  line_no + 1);
                return -1;
            }
            copy_field(tmpl->type_ids[tmpl->coach_count],
                       sizeof(tmpl->type_ids[0]), token);
            ++tmpl->coach_count;
            token = strtok(nullptr, "|");
        }
        if (tmpl->coach_count == 0) {
            fclose(file);
            railsys_error_set(error, "empty formation template");
            return -1;
        }
        ++templates->length;
    }
    fclose(file);
    return 0;
}

// 装载指定日期的乘客名单；文件不存在时为空。
int passenger_state_load(PassengerList *passengers, const char *date,
                         RailsysError *error)
{
    char path[160];
    FILE *file;
    char line[320];
    int line_no = 0;

    passengers->length = 0;
    snprintf(path, sizeof(path), "data/state/passengers/%s.csv", date);
    file = fopen(path, "r");
    if (file == nullptr) {
        if (errno == ENOENT) {
            return 0;
        }
        railsys_error_set(error, "cannot open passenger file: %s", path);
        return -1;
    }
    if (fgets(line, sizeof(line), file) == nullptr) {
        fclose(file);
        railsys_error_set(error, "bad passenger header in %s", path);
        return -1;
    }
    while (fgets(line, sizeof(line), file) != nullptr) {
        char *fields[9];
        int count = 0;
        char *cursor = line;
        size_t len;

        ++line_no;
        len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' ||
                           line[len - 1] == '\r')) {
            line[--len] = '\0';
        }
        fields[count++] = cursor;
        while (*cursor != '\0' && count < 9) {
            if (*cursor == ',') {
                *cursor = '\0';
                fields[count++] = cursor + 1;
            }
            ++cursor;
        }
        if ((count != 6 && count != 7 && count != 9) ||
            passengers->length >= MAX_PASSENGERS) {
            fclose(file);
            railsys_error_set(error, "bad passenger at %s line %d",
                              path, line_no + 1);
            return -1;
        }
        memset(&passengers->data[passengers->length], 0,
               sizeof(passengers->data[0]));
        copy_field(passengers->data[passengers->length].train_id, 16,
                   fields[0]);
        copy_field(passengers->data[passengers->length].coach_id, 16,
                   fields[1]);
        copy_field(passengers->data[passengers->length].seat_id, 8,
                   fields[2]);
        copy_field(passengers->data[passengers->length].name, 32,
                   fields[3]);
        copy_field(passengers->data[passengers->length].id_number, 24,
                   fields[4]);
        if (count >= 7) {
            copy_field(passengers->data[passengers->length].phone, 16,
                       fields[5]);
            copy_field(passengers->data[passengers->length].email, 64,
                       fields[6]);
            if (count == 9) {
                copy_field(passengers->data[passengers->length].board, 32,
                           fields[7]);
                copy_field(passengers->data[passengers->length].alight, 32,
                           fields[8]);
            }
        } else if (strchr(fields[5], '@') != nullptr) {
            copy_field(passengers->data[passengers->length].email, 64,
                       fields[5]);
        } else {
            copy_field(passengers->data[passengers->length].phone, 16,
                       fields[5]);
        }
        ++passengers->length;
    }
    fclose(file);
    return 0;
}

// 将乘客名单写回指定日期文件。
int passenger_state_save(const PassengerList *passengers,
                         const char *date, RailsysError *error)
{
    char path[160];
    char dir[] = "data/state/passengers";
    FILE *file;
    int i;

    (void)mkdir(dir, 0755);
    snprintf(path, sizeof(path), "%s/%s.csv", dir, date);
    file = fopen(path, "w");
    if (file == nullptr) {
        railsys_error_set(error, "cannot write passenger file: %s", path);
        return -1;
    }
    if (fprintf(file,
                "train_id,coach_id,seat_id,name,id_number,phone,email,board,alight\n") < 0) {
        fclose(file);
        railsys_error_set(error, "cannot write passenger file: %s", path);
        return -1;
    }
    for (i = 0; i < passengers->length; ++i) {
        const Passenger *p = &passengers->data[i];

        if (fprintf(file, "%s,%s,%s,%s,%s,%s,%s,%s,%s\n",
                    p->train_id, p->coach_id, p->seat_id, p->name,
                    p->id_number, p->phone, p->email, p->board,
                    p->alight) < 0) {
            fclose(file);
            railsys_error_set(error,
                              "cannot write passenger file: %s", path);
            return -1;
        }
    }
    if (fclose(file) != 0) {
        railsys_error_set(error, "cannot write passenger file: %s", path);
        return -1;
    }
    return 0;
}


// 装载铁路线路表；文件不存在时为空。
int load_rail_lines(const char *path, RailLineList *out, RailsysError *error)
{
    FILE *file;
    char line[256];
    char *save = nullptr;

    out->length = 0;
    file = fopen(path, "r");
    if (file == nullptr) {
        if (errno == ENOENT) {
            return 0;
        }
        railsys_error_set(error, "cannot open rail line file: %s", path);
        return -1;
    }
    if (fgets(line, sizeof(line), file) == nullptr) {
        fclose(file);
        railsys_error_set(error, "bad rail line header in %s", path);
        return -1;
    }
    while (fgets(line, sizeof(line), file) != nullptr) {
        char *lid;
        char *lname;
        char *seq_text;
        char *station;
        char *km_text;
        RailLine *target = nullptr;
        int i;

        lid = strtok_r(line, ",\r\n", &save);
        lname = strtok_r(nullptr, ",\r\n", &save);
        seq_text = strtok_r(nullptr, ",\r\n", &save);
        station = strtok_r(nullptr, ",\r\n", &save);
        km_text = strtok_r(nullptr, ",\r\n", &save);
        if (lid == nullptr || lname == nullptr || seq_text == nullptr ||
            station == nullptr || km_text == nullptr) {
            fclose(file);
            railsys_error_set(error, "bad rail line in %s", path);
            return -1;
        }
        for (i = 0; i < out->length; ++i) {
            if (strcmp(out->data[i].id, lid) == 0) {
                target = &out->data[i];
                break;
            }
        }
        if (target == nullptr) {
            if (out->length >= MAX_RAIL_LINES) {
                fclose(file);
                railsys_error_set(error, "too many rail lines in %s", path);
                return -1;
            }
            target = &out->data[out->length++];
            memset(target, 0, sizeof(*target));
            copy_field(target->id, sizeof(target->id), lid);
            copy_field(target->name, sizeof(target->name), lname);
        }
        if (target->stop_count >= MAX_LINE_STOPS) {
            fclose(file);
            railsys_error_set(error, "too many stops on line %s", lid);
            return -1;
        }
        copy_field(target->stops[target->stop_count].station,
                   sizeof(target->stops[0].station), station);
        target->stops[target->stop_count].km = strtod(km_text, nullptr);
        ++target->stop_count;
    }
    fclose(file);
    return 0;
}


// 装载指定日期的区间座席记录。
int booking_state_load(BookingList *bookings, const char *date,
                       RailsysError *error)
{
    char path[256];
    FILE *file;

    bookings->length = 0;
    snprintf(path, sizeof(path), "data/state/bookings/%s.csv", date);
    file = fopen(path, "r");
    if (file == nullptr) {
        if (errno == ENOENT) {
            return 0;
        }
        railsys_error_set(error, "cannot open booking file: %s", path);
        return -1;
    }
    {
        char line[512];

        if (fgets(line, sizeof(line), file) == nullptr) {
            fclose(file);
            return 0;
        }
        while (fgets(line, sizeof(line), file) != nullptr) {
            char *fields[5];
            int count = 0;
            char *cursor = line;
            size_t len = strlen(line);

            while (len > 0 && (line[len - 1] == '\n' ||
                               line[len - 1] == '\r')) {
                line[--len] = '\0';
            }
            fields[count++] = cursor;
            while (*cursor != '\0' && count < 5) {
                if (*cursor == ',') {
                    *cursor = '\0';
                    fields[count++] = cursor + 1;
                }
                ++cursor;
            }
            if (count != 5 || bookings->length >= MAX_BOOKINGS) {
                fclose(file);
                railsys_error_set(error, "bad booking in %s", path);
                return -1;
            }
            memset(&bookings->data[bookings->length], 0,
                   sizeof(bookings->data[0]));
            copy_field(bookings->data[bookings->length].train_id, 16,
                       fields[0]);
            copy_field(bookings->data[bookings->length].coach_id, 16,
                       fields[1]);
            copy_field(bookings->data[bookings->length].seat_id, 8,
                       fields[2]);
            copy_field(bookings->data[bookings->length].board, 32,
                       fields[3]);
            copy_field(bookings->data[bookings->length].alight, 32,
                       fields[4]);
            ++bookings->length;
        }
    }
    fclose(file);
    return 0;
}

// 保存指定日期的区间座席记录。
int booking_state_save(const BookingList *bookings, const char *date,
                       RailsysError *error)
{
    char path[256];
    FILE *file;
    int i;

    (void)mkdir("data/state/bookings", 0755);
    snprintf(path, sizeof(path), "data/state/bookings/%s.csv", date);
    file = fopen(path, "w");
    if (file == nullptr) {
        railsys_error_set(error, "cannot write booking file: %s", path);
        return -1;
    }
    if (fprintf(file, "train_id,coach_id,seat_id,board,alight\n") < 0) {
        fclose(file);
        railsys_error_set(error, "cannot write booking file: %s", path);
        return -1;
    }
    for (i = 0; i < bookings->length; ++i) {
        const SeatBooking *b = &bookings->data[i];

        if (fprintf(file, "%s,%s,%s,%s,%s\n", b->train_id, b->coach_id,
                    b->seat_id, b->board, b->alight) < 0) {
            fclose(file);
            railsys_error_set(error, "cannot write booking file: %s",
                              path);
            return -1;
        }
    }
    if (fclose(file) != 0) {
        railsys_error_set(error, "cannot write booking file: %s", path);
        return -1;
    }
    return 0;
}

// 移除某座席的全部区间占用记录。
void booking_release_seat(BookingList *bookings, const char *train_id,
                          const char *coach_id, const char *seat_id)
{
    int i;
    int kept = 0;

    for (i = 0; i < bookings->length; ++i) {
        const SeatBooking *b = &bookings->data[i];

        if (strcmp(b->train_id, train_id) == 0 &&
            strcmp(b->coach_id, coach_id) == 0 &&
            strcmp(b->seat_id, seat_id) == 0) {
            continue;
        }
        bookings->data[kept++] = bookings->data[i];
    }
    bookings->length = kept;
}


// 装载站点+字头路线池文件。
int load_station_routes(const char *path, StationRoutePoolList *out,
                        RailsysError *error)
{
    FILE *file;
    char line[256];
    char *save = nullptr;

    out->length = 0;
    file = fopen(path, "r");
    if (file == nullptr) {
        if (errno == ENOENT) {
            return 0;
        }
        railsys_error_set(error, "cannot open station route file: %s",
                          path);
        return -1;
    }
    if (fgets(line, sizeof(line), file) == nullptr) {
        fclose(file);
        railsys_error_set(error, "bad station route header in %s", path);
        return -1;
    }
    while (fgets(line, sizeof(line), file) != nullptr) {
        char *station;
        char *prefix;
        char *seq_text;
        char *dest;
        StationRoutePool *pool = nullptr;
        int i;

        station = strtok_r(line, ",\r\n", &save);
        prefix = strtok_r(nullptr, ",\r\n", &save);
        seq_text = strtok_r(nullptr, ",\r\n", &save);
        dest = strtok_r(nullptr, ",\r\n", &save);
        if (station == nullptr || prefix == nullptr ||
            seq_text == nullptr || dest == nullptr) {
            fclose(file);
            railsys_error_set(error, "bad station route in %s", path);
            return -1;
        }
        (void)seq_text;
        for (i = 0; i < out->length; ++i) {
            if (out->data[i].prefix == prefix[0] &&
                strcmp(out->data[i].station, station) == 0) {
                pool = &out->data[i];
                break;
            }
        }
        if (pool == nullptr) {
            if (out->length >= MAX_STATION_ROUTE_POOLS) {
                fclose(file);
                railsys_error_set(error,
                                  "too many station route pools in %s",
                                  path);
                return -1;
            }
            pool = &out->data[out->length++];
            memset(pool, 0, sizeof(*pool));
            copy_field(pool->station, sizeof(pool->station), station);
            pool->prefix = prefix[0];
        }
        if (pool->count >= MAX_ROUTE_POOL) {
            fclose(file);
            railsys_error_set(error, "route pool is full: %s/%c",
                              station, prefix[0]);
            return -1;
        }
        copy_field(pool->destinations[pool->count],
                   sizeof(pool->destinations[0]), dest);
        ++pool->count;
    }
    fclose(file);
    return 0;
}


// 装载每日列车计划文件。
int load_daily_plan(const char *path, DailyPlanList *out, RailsysError *error)
{
    FILE *file;
    char line[2048];
    char *save_outer = nullptr;
    char *save_inner = nullptr;

    out->length = 0;
    file = fopen(path, "r");
    if (file == nullptr) {
        if (errno == ENOENT) {
            return 0;
        }
        railsys_error_set(error, "cannot open daily plan file: %s", path);
        return -1;
    }
    if (fgets(line, sizeof(line), file) == nullptr) {
        fclose(file);
        railsys_error_set(error, "bad daily plan header in %s", path);
        return -1;
    }
    while (fgets(line, sizeof(line), file) != nullptr) {
        char *id;
        char *from;
        char *to;
        char *depart;
        char *stops;
        DailyPlanService *svc;
        char *token;
        char *cursor;

        id = strtok_r(line, ",\r\n", &save_outer);
        from = strtok_r(nullptr, ",\r\n", &save_outer);
        to = strtok_r(nullptr, ",\r\n", &save_outer);
        depart = strtok_r(nullptr, ",\r\n", &save_outer);
        stops = strtok_r(nullptr, ",\r\n", &save_outer);
        if (id == nullptr || from == nullptr || to == nullptr ||
            depart == nullptr || stops == nullptr) {
            fclose(file);
            railsys_error_set(error, "bad daily plan line in %s", path);
            return -1;
        }
        if (out->length >= MAX_TRAINS) {
            fclose(file);
            railsys_error_set(error, "too many daily plan entries");
            return -1;
        }
        svc = &out->data[out->length];
        memset(svc, 0, sizeof(*svc));
        copy_field(svc->id, sizeof(svc->id), id);
        copy_field(svc->from, sizeof(svc->from), from);
        copy_field(svc->to, sizeof(svc->to), to);
        copy_field(svc->depart, sizeof(svc->depart), depart);
        cursor = stops;
        while ((token = strtok_r(cursor, "|", &save_inner)) != nullptr) {
            cursor = nullptr;
            if (svc->stop_count >= MAX_ROUTE_STOPS) {
                fclose(file);
                railsys_error_set(error, "too many stops in daily plan");
                return -1;
            }
            copy_field(svc->stops[svc->stop_count],
                       sizeof(svc->stops[0]), token);
            ++svc->stop_count;
        }
        ++out->length;
    }
    fclose(file);
    return 0;
}


// 保存列车模板库。
int train_templates_save(const RailsysState *state, RailsysError *error)
{
    FILE *file = fopen("data/trains.csv", "w");
    int i;

    if (file == nullptr) {
        railsys_error_set(error, "cannot write train templates: %s",
                          "data/trains.csv");
        return -1;
    }
    if (fprintf(file, "id,current_station\n") < 0) {
        fclose(file);
        railsys_error_set(error, "cannot write train templates");
        return -1;
    }
    for (i = 0; i < state->templates.length; ++i) {
        const Train *t = &state->templates.data[i];

        if (fprintf(file, "%s,%s\n", t->id, t->current_station) < 0) {
            fclose(file);
            railsys_error_set(error, "cannot write train templates");
            return -1;
        }
    }
    if (fclose(file) != 0) {
        railsys_error_set(error, "cannot save train templates");
        return -1;
    }
    return 0;
}


// 装载路线库。
int load_routes(const char *path, RouteLibrary *out, RailsysError *error)
{
    FILE *file;
    char line[4096];

    out->length = 0;
    file = fopen(path, "r");
    if (file == nullptr) {
        if (errno == ENOENT) {
            return 0;
        }
        railsys_error_set(error, "cannot open routes file: %s", path);
        return -1;
    }
    if (fgets(line, sizeof(line), file) == nullptr) {
        fclose(file);
        railsys_error_set(error, "bad routes header in %s", path);
        return -1;
    }
    while (fgets(line, sizeof(line), file) != nullptr) {
        char *save = nullptr;
        char *id = strtok_r(line, ",\r\n", &save);
        char *name = strtok_r(nullptr, ",\r\n", &save);
        char *daily = strtok_r(nullptr, ",\r\n", &save);
        char *from = strtok_r(nullptr, ",\r\n", &save);
        char *to = strtok_r(nullptr, ",\r\n", &save);
        char *depart = strtok_r(nullptr, ",\r\n", &save);
        char *stops = strtok_r(nullptr, ",\r\n", &save);
        RouteDef *route;

        if (id == nullptr || name == nullptr || daily == nullptr ||
            from == nullptr || to == nullptr || depart == nullptr ||
            stops == nullptr) {
            fclose(file);
            railsys_error_set(error, "bad route line in %s", path);
            return -1;
        }
        if (out->length >= MAX_ROUTES) {
            fclose(file);
            railsys_error_set(error, "too many routes");
            return -1;
        }
        route = &out->data[out->length];
        memset(route, 0, sizeof(*route));
        copy_field(route->id, sizeof(route->id), id);
        copy_field(route->name, sizeof(route->name), name);
        route->is_daily = atoi(daily) != 0 ? 1 : 0;
        copy_field(route->from, sizeof(route->from), from);
        copy_field(route->to, sizeof(route->to), to);
        copy_field(route->depart, sizeof(route->depart), depart);
        {
            char *cursor = stops;
            char *token;
            char *inner = nullptr;

            while ((token = strtok_r(cursor, "|", &inner)) != nullptr) {
                cursor = nullptr;
                if (route->stop_count >= MAX_ROUTE_STOPS) {
                    fclose(file);
                    railsys_error_set(error, "too many stops in route");
                    return -1;
                }
                copy_field(route->stops[route->stop_count],
                           sizeof(route->stops[0]), token);
                ++route->stop_count;
            }
        }
        ++out->length;
    }
    fclose(file);
    return 0;
}

// 保存路线库。
int routes_save(const RailsysState *state, RailsysError *error)
{
    FILE *file = fopen("data/routes.csv", "w");
    int i;

    if (file == nullptr) {
        railsys_error_set(error, "cannot write routes file");
        return -1;
    }
    if (fprintf(file, "route_id,route_name,is_daily,from,to,depart,stops\n") <
        0) {
        fclose(file);
        railsys_error_set(error, "cannot write routes file");
        return -1;
    }
    for (i = 0; i < state->routes.length; ++i) {
        const RouteDef *r = &state->routes.data[i];
        int k;

        if (fprintf(file, "%s,%s,%d,%s,%s,%s,", r->id, r->name,
                    r->is_daily, r->from, r->to, r->depart) < 0) {
            fclose(file);
            railsys_error_set(error, "cannot write routes file");
            return -1;
        }
        for (k = 0; k < r->stop_count; ++k) {
            if (fprintf(file, "%s%s", k == 0 ? "" : "|",
                        r->stops[k]) < 0) {
                fclose(file);
                railsys_error_set(error, "cannot write routes file");
                return -1;
            }
        }
        if (fprintf(file, "\n") < 0) {
            fclose(file);
            railsys_error_set(error, "cannot write routes file");
            return -1;
        }
    }
    if (fclose(file) != 0) {
        railsys_error_set(error, "cannot save routes file");
        return -1;
    }
    return 0;
}
