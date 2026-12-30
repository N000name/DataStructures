// src/date.cpp - 日期校验、日期运算与运行窗口判断

#include "railsys.hpp"

#include <cctype>
#include <cstdio>
#include <cstring>
#include <ctime>

// 判断年份是否为闰年。
static int is_leap_year(int year)
{
    return (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
}

// 返回指定月份的天数，月份必须已校验。
static int days_in_month(int year, int month)
{
    static const int kDays[12] = {
        31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31
    };

    if (month == 2 && is_leap_year(year)) {
        return 29;
    }
    return kDays[month - 1];
}

// 将 YYYY-MM-DD 拆分为年月日，成功返回 0。
static int parse_date(const char *date, int *year, int *month, int *day)
{
    int i;

    if (date == nullptr || strlen(date) != 10 ||
        date[4] != '-' || date[7] != '-') {
        return -1;
    }
    for (i = 0; i < 10; ++i) {
        if (i == 4 || i == 7) {
            continue;
        }
        if (!isdigit((unsigned char)date[i])) {
            return -1;
        }
    }
    *year = (date[0] - '0') * 1000 + (date[1] - '0') * 100 +
            (date[2] - '0') * 10 + (date[3] - '0');
    *month = (date[5] - '0') * 10 + (date[6] - '0');
    *day = (date[8] - '0') * 10 + (date[9] - '0');
    if (*year < 1 || *year > 9999 ||
        *month < 1 || *month > 12 ||
        *day < 1 || *day > days_in_month(*year, *month)) {
        return -1;
    }
    return 0;
}

// 将公历日期转换为 1970-01-01 起的天数。
static long long days_from_civil(int year, int month, int day)
{
    int adjusted_year = year - (month <= 2 ? 1 : 0);
    long long era = (adjusted_year >= 0 ? adjusted_year
                                        : adjusted_year - 399) / 400;
    unsigned year_of_era = (unsigned)(adjusted_year - era * 400);
    unsigned day_of_year =
        (153u * (unsigned)(month + (month > 2 ? -3 : 9)) + 2u) / 5u +
        (unsigned)day - 1u;
    unsigned day_of_era =
        year_of_era * 365u + year_of_era / 4u - year_of_era / 100u +
        day_of_year;

    return era * 146097LL + (long long)day_of_era - 719468LL;
}

// 将 1970-01-01 起的天数转换为公历日期。
static void civil_from_days(long long days, int *year, int *month, int *day)
{
    long long z = days + 719468LL;
    long long era = (z >= 0 ? z : z - 146096LL) / 146097LL;
    unsigned day_of_era = (unsigned)(z - era * 146097LL);
    unsigned year_of_era =
        (day_of_era - day_of_era / 1460u + day_of_era / 36524u -
         day_of_era / 146096u) / 365u;
    int y = (int)year_of_era + (int)era * 400;
    unsigned day_of_year =
        day_of_era - (365u * year_of_era + year_of_era / 4u -
                      year_of_era / 100u);
    unsigned month_prime = (5u * day_of_year + 2u) / 153u;
    unsigned d = day_of_year - (153u * month_prime + 2u) / 5u + 1u;
    int m = (int)month_prime + (month_prime < 10u ? 3 : -9);

    *year = y + (m <= 2 ? 1 : 0);
    *month = m;
    *day = (int)d;
}

// 校验 YYYY-MM-DD 日期是否合法。
int date_is_valid(const char *date)
{
    int year;
    int month;
    int day;

    return parse_date(date, &year, &month, &day) == 0;
}

// 取得本地今天日期，成功返回 0。
int date_today(char out[DATE_TEXT])
{
    time_t now = time(nullptr);
    struct tm local;
    char buffer[64];

    if (now == (time_t)-1 || localtime_r(&now, &local) == nullptr) {
        out[0] = '\0';
        return -1;
    }
    snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d",
             local.tm_year + 1900, local.tm_mon + 1, local.tm_mday);
    if (strlen(buffer) != 10) {
        out[0] = '\0';
        return -1;
    }
    memcpy(out, buffer, DATE_TEXT);
    return 0;
}

// 日期加减天数，成功返回 0。
int date_add_days(const char *date, int days, char out[DATE_TEXT])
{
    int year;
    int month;
    int day;
    long long total;
    int result_year;
    int result_month;
    int result_day;
    char buffer[64];

    if (parse_date(date, &year, &month, &day) != 0) {
        out[0] = '\0';
        return -1;
    }
    total = days_from_civil(year, month, day) + (long long)days;
    civil_from_days(total, &result_year, &result_month, &result_day);
    if (result_year < 1 || result_year > 9999) {
        out[0] = '\0';
        return -1;
    }
    snprintf(buffer, sizeof(buffer), "%04d-%02d-%02d",
             result_year, result_month, result_day);
    if (strlen(buffer) != 10) {
        out[0] = '\0';
        return -1;
    }
    memcpy(out, buffer, DATE_TEXT);
    return 0;
}

// 按字典顺序比较两个合法日期。
int date_compare(const char *left, const char *right)
{
    return strcmp(left, right);
}

// 日常计划 A/B 日：以 2026-12-30 为 A 日，按日期序号奇偶交替。
int date_plan_day(const char *date)
{
    int year;
    int month;
    int day;
    long long ordinal;
    int parity;

    if (parse_date(date, &year, &month, &day) != 0) {
        return -1;
    }
    ordinal = days_from_civil(year, month, day);
    parity = (int)((ordinal + 1) % 2);
    if (parity < 0) {
        parity += 2;
    }
    return parity;
}

// 判断日期是否在可查看窗口 today-7 .. today+15。
int date_can_view(const char *date, const char *today)
{
    char first[DATE_TEXT];
    char last[DATE_TEXT];

    if (!date_is_valid(date) || !date_is_valid(today)) {
        return 0;
    }
    if (date_add_days(today, -7, first) != 0 ||
        date_add_days(today, 15, last) != 0) {
        return 0;
    }
    return date_compare(date, first) >= 0 &&
           date_compare(date, last) <= 0;
}

// 判断日期是否在可编辑窗口 today .. today+15。
int date_can_edit(const char *date, const char *today)
{
    char last[DATE_TEXT];

    if (!date_is_valid(date) || !date_is_valid(today)) {
        return 0;
    }
    if (date_add_days(today, 15, last) != 0) {
        return 0;
    }
    return date_compare(date, today) >= 0 &&
           date_compare(date, last) <= 0;
}