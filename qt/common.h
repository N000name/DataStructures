#ifndef RAILSYS_QT_COMMON_H
#define RAILSYS_QT_COMMON_H

#include "railsys.hpp"

#include <QColor>
#include <QString>
#include <QTableWidget>
#include <QTableWidgetItem>

#include <ctime>
#include <cstring>
#include <string>

static inline QString qs(const char *text)
{
    return QString::fromUtf8(text != nullptr ? text : "");
}

static inline QString planDayName(const QString &date)
{
    int day = date_plan_day(date.toUtf8().constData());

    if (day == 1) {
        return QStringLiteral("B日");
    }
    if (day == 0) {
        return QStringLiteral("A日");
    }
    return QString();
}

static inline bool trainIsCrossDay(const Train *t)
{
    return strcmp(t->depart, t->arrive) > 0;
}

static inline int hmToMinutes(const char *text)
{
    if (text == nullptr || strlen(text) < 5 || text[2] != ':') {
        return -1;
    }
    return ((text[0] - '0') * 10 + (text[1] - '0')) * 60 +
           (text[3] - '0') * 10 + (text[4] - '0');
}

static inline QTableWidgetItem *readOnlyItem(const QString &text)
{
    QTableWidgetItem *item = new QTableWidgetItem(text);
    item->setFlags(item->flags() & ~Qt::ItemIsEditable);
    return item;
}

static inline const Station *findStation(const RailsysState *state,
                                         const char *name)
{
    const Station *found = station_hash_find(state, name);

    if (found == nullptr) {
        found = station_find(&state->stations, name);
    }
    return found;
}

static inline QString stationGrade(const RailsysState *state,
                                   const char *name)
{
    const Station *s = findStation(state, name);
    return s != nullptr ? qs(s->grade) : QString();
}

// 站点等级排序权重
static inline int stationRank(const RailsysState *state, const char *name)
{
    const Station *s = findStation(state, name);
    if (s == nullptr) {
        return 9;
    }
    if (strstr(s->grade, "特等") != nullptr) {
        return 0;
    }
    if (strstr(s->grade, "一等") != nullptr) {
        return 1;
    }
    if (strstr(s->grade, "二等") != nullptr) {
        return 2;
    }
    if (strstr(s->grade, "三等") != nullptr) {
        return 3;
    }
    if (strstr(s->grade, "四等") != nullptr) {
        return 4;
    }
    if (strstr(s->grade, "五等") != nullptr) {
        return 5;
    }
    return 6;
}

static inline int routeStopIndex(const Train *t, const char *station)
{
    for (int i = 0; i < t->stop_count; ++i) {
        if (strcmp(t->stop_station[i], station) == 0) {
            return i;
        }
    }
    return -1;
}

// 车次在指定区间的上车站发车/下车站预计到达时刻。
static inline void segmentTimes(const Train *t, const char *from,
                                const char *to, QString *depOut,
                                QString *arrOut, int *durationOut)
{
    int fi;
    int ti;
    int depMin = -1;
    int arrMin = -1;
    int dayOffset = 0;

    if (t->stop_count > 0) {
        fi = routeStopIndex(t, from);
        ti = routeStopIndex(t, to);
        if (fi >= 0 && ti >= 0 && fi < ti) {
            depMin = hmToMinutes(t->stop_depart[fi]);
            arrMin = hmToMinutes(t->stop_arrive[ti]);
        }
    }
    if (depMin < 0 || arrMin < 0) {
        depMin = hmToMinutes(t->depart);
        arrMin = hmToMinutes(t->arrive);
    }
    if (depMin < 0) {
        depMin = 0;
    }
    if (arrMin < 0) {
        arrMin = depMin;
    }
    if (arrMin < depMin) {
        arrMin += 24 * 60;
        dayOffset = 1;
    }
    if (depOut != nullptr) {
        *depOut = QStringLiteral("%1:%2")
                      .arg(depMin / 60, 2, 10, QLatin1Char('0'))
                      .arg(depMin % 60, 2, 10, QLatin1Char('0'));
    }
    if (arrOut != nullptr) {
        *arrOut = QStringLiteral("%1:%2%3")
                      .arg((arrMin % (24 * 60)) / 60, 2, 10,
                           QLatin1Char('0'))
                      .arg(arrMin % 60, 2, 10, QLatin1Char('0'))
                      .arg(dayOffset != 0 ? QStringLiteral(" 次日")
                                          : QString());
    }
    if (durationOut != nullptr) {
        *durationOut = arrMin - depMin;
    }
}

// 某车次某区间、某类型（可为空表示全部）剩余座位数
static inline int segmentFreeSeats(const RailsysState *state,
                                   const Train *train,
                                   const char *from, const char *to,
                                   const char *typeId)
{
    int fi = 0;
    int ti = 0;
    int freeSeats = 0;

    if (train->stop_count > 0) {
        fi = routeStopIndex(train, from);
        ti = routeStopIndex(train, to);
        if (fi < 0 || ti < 0 || fi >= ti) {
            return 0;
        }
    } else if (strcmp(from, train->from) != 0 ||
               strcmp(to, train->to) != 0) {
        return 0;
    }
    for (int g = 0; g < state->group_count; ++g) {
        const Group *group = &state->groups[g];
        if (strcmp(group->train_id, train->id) != 0) {
            continue;
        }
        for (const Coach *coach = group->head; coach != nullptr;
             coach = coach->next) {
            if (typeId != nullptr && typeId[0] != '\0' &&
                strcmp(coach->type_id, typeId) != 0) {
                continue;
            }
            for (int slot = 0; slot < coach->seats.capacity; ++slot) {
                const SeatPool *pool = &coach->seats;
                const char *seatId = pool->slots[slot].id;
                int available = 1;
                int bookingCount = 0;

                if (pool->slots[slot].used == 0) {
                    ++freeSeats;
                    continue;
                }
                for (int b = 0; b < state->bookings.length; ++b) {
                    const SeatBooking *bk = &state->bookings.data[b];
                    int bi;
                    int ai;

                    if (strcmp(bk->train_id, train->id) != 0 ||
                        strcmp(bk->coach_id, coach->id) != 0 ||
                        strcmp(bk->seat_id, seatId) != 0) {
                        continue;
                    }
                    ++bookingCount;
                    if (train->stop_count == 0) {
                        available = 0;
                        break;
                    }
                    bi = routeStopIndex(train, bk->board);
                    ai = routeStopIndex(train, bk->alight);
                    if (bi < 0 || ai < 0 || (bi < ti && fi < ai)) {
                        available = 0;
                        break;
                    }
                }
                if (bookingCount == 0) {
                    available = 0;
                }
                if (available != 0) {
                    ++freeSeats;
                }
            }
        }
    }
    return freeSeats;
}

// 返回某车次在指定区间的可用（不重叠）座位列表
static inline int segmentFreeSeatList(const RailsysState *state,
                                      const Train *train,
                                      const char *from, const char *to,
                                      const char *typeId,
                                      int *coachIndex, int *slotIndex,
                                      int maxOut)
{
    int fi = 0;
    int ti = 0;
    int out = 0;

    if (train->stop_count > 0) {
        fi = routeStopIndex(train, from);
        ti = routeStopIndex(train, to);
        if (fi < 0 || ti < 0 || fi >= ti) {
            return 0;
        }
    }
    for (int g = 0; g < state->group_count; ++g) {
        const Group *group = &state->groups[g];
        if (strcmp(group->train_id, train->id) != 0) {
            continue;
        }
        for (const Coach *coach = group->head; coach != nullptr;
             coach = coach->next) {
            if (typeId != nullptr && typeId[0] != '\0' &&
                strcmp(coach->type_id, typeId) != 0) {
                continue;
            }
            for (int slot = 0; slot < coach->seats.capacity; ++slot) {
                const SeatPool *pool = &coach->seats;
                const char *seatId = pool->slots[slot].id;
                int available = 1;
                int bookingCount = 0;

                if (pool->slots[slot].used == 0) {
                    if (out < maxOut) {
                        coachIndex[out] = g;
                        slotIndex[out] = slot;
                        ++out;
                    }
                    continue;
                }
                for (int b = 0; b < state->bookings.length; ++b) {
                    const SeatBooking *bk = &state->bookings.data[b];
                    int bi;
                    int ai;

                    if (strcmp(bk->train_id, train->id) != 0 ||
                        strcmp(bk->coach_id, coach->id) != 0 ||
                        strcmp(bk->seat_id, seatId) != 0) {
                        continue;
                    }
                    ++bookingCount;
                    if (train->stop_count == 0) {
                        available = 0;
                        break;
                    }
                    bi = routeStopIndex(train, bk->board);
                    ai = routeStopIndex(train, bk->alight);
                    if (bi < 0 || ai < 0 || (bi < ti && fi < ai)) {
                        available = 0;
                        break;
                    }
                }
                if (bookingCount == 0) {
                    available = 0;
                }
                if (available != 0 && out < maxOut) {
                    coachIndex[out] = g;
                    slotIndex[out] = slot;
                    ++out;
                }
            }
        }
    }
    return out;
}

#endif
