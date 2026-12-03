// src/loader.cpp - 从 CSV 文件装载车次数据

#include "railsys.hpp"

#include <climits>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

#define LINE_SIZE 1024

// CSV 中必需列的逻辑编号，用于按表头建立下标映射。
enum {
    COL_ID,
    COL_FROM,
    COL_TO,
    COL_DEPART,
    COL_ARRIVE,
    COL_SEATS,
    COL_COUNT
};

static const char *const kColumnNames[COL_COUNT] = {
    "id",
    "from",
    "to",
    "depart",
    "arrive",
    "seats"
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
        char *end;
        long seats;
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

        seats = strtol(values[COL_SEATS], &end, 10);
        if (end == values[COL_SEATS] || *end != '\0' ||
            seats < 0 || seats > INT_MAX) {
            fclose(file);
            railsys_error_set(error, "line %d has invalid seats",
                              line_no);
            return -1;
        }

        copy_field(train.id, sizeof(train.id), values[COL_ID]);
        copy_field(train.from, sizeof(train.from), values[COL_FROM]);
        copy_field(train.to, sizeof(train.to), values[COL_TO]);
        copy_field(train.depart, sizeof(train.depart), values[COL_DEPART]);
        copy_field(train.arrive, sizeof(train.arrive), values[COL_ARRIVE]);
        train.seats = (int)seats;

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