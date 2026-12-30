// src/cmds.cpp - CLI 子命令的参数解析、服务调用与结果输出

#define _POSIX_C_SOURCE 200809L

#include "railsys.hpp"

#include <climits>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <time.h>

// 将字符串复制到定长字段，超长返回 -1。
static int copy_field(char *dest, size_t size, const char *src)
{
    size_t len = strlen(src);

    if (len >= size) {
        return -1;
    }
    memcpy(dest, src, len + 1);
    return 0;
}

// 按统一格式打印车次和当前日期的座位统计。
static void print_train(const Train *train, const TrainSeatStats *stats)
{
    printf("%s\t%s\t%s\t%s\t%s\t%s\t%d\t%d\t%d\n",
           train->id, train->from, train->to,
           train->depart, train->arrive, train->current_station,
           stats->total, stats->occupied, stats->free);
}

// 输出服务层错误并返回业务错误码 1。
static int report_service_error(const RailsysError *error)
{
    if (error->message[0] != '\0') {
        fprintf(stderr, "error: %s\n", error->message);
    } else {
        fprintf(stderr, "error: operation failed\n");
    }
    return 1;
}

// 查找命令行指定的车次和车厢，失败时写入错误文本。
static Coach *find_target_coach(RailsysState *state, const char *train_id,
                                const char *coach_id, RailsysError *error)
{
    Group *group = group_find(state->groups, state->group_count, train_id);
    Coach *coach;

    if (group == nullptr) {
        railsys_error_set(error, "group not found: %s", train_id);
        return nullptr;
    }
    coach = group_find_coach(group, coach_id);
    if (coach == nullptr) {
        railsys_error_set(error, "coach not found: %s", coach_id);
    }
    return coach;
}

// 处理 train list 子命令，可按出发站和到达站筛选。
int cmd_train_list(RailsysState *state, int argc, char **argv)
{
    const char *from = nullptr;
    const char *to = nullptr;
    int i;

    for (i = 0; i < argc; ++i) {
        if (strcmp(argv[i], "--from") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "error: missing value for --from\n");
                return 2;
            }
            from = argv[++i];
        } else if (strcmp(argv[i], "--to") == 0) {
            if (i + 1 >= argc) {
                fprintf(stderr, "error: missing value for --to\n");
                return 2;
            }
            to = argv[++i];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }

    for (i = 0; i < state->trains.length; ++i) {
        if (from != nullptr &&
            strcmp(state->trains.data[i].from, from) != 0) {
            continue;
        }
        if (to != nullptr &&
            strcmp(state->trains.data[i].to, to) != 0) {
            continue;
        }
        {
            TrainSeatStats stats;

            service_train_seat_stats(state, state->trains.data[i].id,
                                     &stats);
            print_train(&state->trains.data[i], &stats);
        }
    }

    return 0;
}

// 处理 train add 子命令，将新车次插入共享顺序表并保存。
int cmd_train_add(RailsysState *state, int argc, char **argv)
{
    const char *id = nullptr;
    const char *from = nullptr;
    const char *to = nullptr;
    const char *depart = nullptr;
    const char *arrive = nullptr;
    const char *current_station = nullptr;
    Train train;
    RailsysError error;
    int i;

    if (argc != 10 && argc != 12) {
        fprintf(stderr, "error: usage: railsys train add --id <id> "
                        "--from <from> --to <to> --depart <HH:MM> "
                        "--arrive <HH:MM> [--current-station <station>]\n");
        return 2;
    }
    for (i = 0; i < argc; i += 2) {
        if (strcmp(argv[i], "--id") == 0) {
            id = argv[i + 1];
        } else if (strcmp(argv[i], "--from") == 0) {
            from = argv[i + 1];
        } else if (strcmp(argv[i], "--to") == 0) {
            to = argv[i + 1];
        } else if (strcmp(argv[i], "--depart") == 0) {
            depart = argv[i + 1];
        } else if (strcmp(argv[i], "--arrive") == 0) {
            arrive = argv[i + 1];
        } else if (strcmp(argv[i], "--current-station") == 0) {
            current_station = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    if (id == nullptr || from == nullptr || to == nullptr ||
        depart == nullptr || arrive == nullptr) {
        fprintf(stderr, "error: usage: railsys train add --id <id> "
                        "--from <from> --to <to> --depart <HH:MM> "
                        "--arrive <HH:MM> [--current-station <station>]\n");
        return 2;
    }
    if (current_station == nullptr) {
        current_station = from;
    }
    if (copy_field(train.id, sizeof(train.id), id) != 0 ||
        copy_field(train.from, sizeof(train.from), from) != 0 ||
        copy_field(train.to, sizeof(train.to), to) != 0 ||
        copy_field(train.depart, sizeof(train.depart), depart) != 0 ||
        copy_field(train.arrive, sizeof(train.arrive), arrive) != 0 ||
        copy_field(train.current_station,
                   sizeof(train.current_station), current_station) != 0) {
        fprintf(stderr, "error: train field is too long\n");
        return 2;
    }
    if (service_train_add(state, &train, &error) != 0) {
        return report_service_error(&error);
    }
    return 0;
}

// 处理 train update 子命令，修改已有车次的非编号字段。
int cmd_train_update(RailsysState *state, int argc, char **argv)
{
    const char *id = nullptr;
    const char *from = nullptr;
    const char *to = nullptr;
    const char *depart = nullptr;
    const char *arrive = nullptr;
    const char *current_station = nullptr;
    Train updated;
    Train *target;
    RailsysError error;
    int has_field = 0;
    int i;

    if (argc < 4 || argc % 2 != 0) {
        fprintf(stderr, "error: usage: railsys train update --id <id> "
                        "[--from <from>] [--to <to>] "
                        "[--depart <HH:MM>] [--arrive <HH:MM>] "
                        "[--current-station <station>]\n");
        return 2;
    }
    for (i = 0; i < argc; i += 2) {
        if (strcmp(argv[i], "--id") == 0) {
            id = argv[i + 1];
        } else if (strcmp(argv[i], "--from") == 0) {
            from = argv[i + 1];
        } else if (strcmp(argv[i], "--to") == 0) {
            to = argv[i + 1];
        } else if (strcmp(argv[i], "--depart") == 0) {
            depart = argv[i + 1];
        } else if (strcmp(argv[i], "--arrive") == 0) {
            arrive = argv[i + 1];
        } else if (strcmp(argv[i], "--current-station") == 0) {
            current_station = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    if (id == nullptr ||
        (from == nullptr && to == nullptr && depart == nullptr &&
         arrive == nullptr && current_station == nullptr)) {
        fprintf(stderr, "error: usage: railsys train update --id <id> "
                        "[--from <from>] [--to <to>] "
                        "[--depart <HH:MM>] [--arrive <HH:MM>] "
                        "[--current-station <station>]\n");
        return 2;
    }

    target = seqlist_find_by_id(&state->trains, id);
    if (target == nullptr) {
        railsys_error_set(&error, "train not found: %s", id);
        return report_service_error(&error);
    }
    updated = *target;

    if (from != nullptr) {
        if (copy_field(updated.from, sizeof(updated.from), from) != 0) {
            fprintf(stderr, "error: train field is too long\n");
            return 2;
        }
        if (current_station == nullptr) {
            if (copy_field(updated.current_station,
                           sizeof(updated.current_station), from) != 0) {
                fprintf(stderr, "error: train field is too long\n");
                return 2;
            }
        }
        has_field = 1;
    }
    if (to != nullptr) {
        if (copy_field(updated.to, sizeof(updated.to), to) != 0) {
            fprintf(stderr, "error: train field is too long\n");
            return 2;
        }
        has_field = 1;
    }
    if (depart != nullptr) {
        if (copy_field(updated.depart, sizeof(updated.depart),
                       depart) != 0) {
            fprintf(stderr, "error: train field is too long\n");
            return 2;
        }
        has_field = 1;
    }
    if (arrive != nullptr) {
        if (copy_field(updated.arrive, sizeof(updated.arrive),
                       arrive) != 0) {
            fprintf(stderr, "error: train field is too long\n");
            return 2;
        }
        has_field = 1;
    }
    if (current_station != nullptr) {
        if (copy_field(updated.current_station,
                       sizeof(updated.current_station),
                       current_station) != 0) {
            fprintf(stderr, "error: train field is too long\n");
            return 2;
        }
        has_field = 1;
    }
    if (!has_field) {
        return 2;
    }
    if (service_train_update(state, id, &updated, &error) != 0) {
        return report_service_error(&error);
    }
    return 0;
}

// 处理 train del 子命令，按编号删除车次并保存状态。
int cmd_train_del(RailsysState *state, int argc, char **argv)
{
    const char *id;
    RailsysError error;

    if (argc != 2 || strcmp(argv[0], "--id") != 0) {
        fprintf(stderr,
                "error: usage: railsys train del --id <id>\n");
        return 2;
    }
    id = argv[1];

    if (service_train_del(state, id, &error) != 0) {
        return report_service_error(&error);
    }
    return 0;
}

// 处理 group list 子命令，只读打印指定车次编组中的车厢。
int cmd_group_list(RailsysState *state, int argc, char **argv)
{
    const char *train_id;

    if (argc != 2 || strcmp(argv[0], "--train") != 0) {
        fprintf(stderr,
                "error: usage: railsys group list --train <train_id>\n");
        return 2;
    }
    train_id = argv[1];

    group_print(state->groups, state->group_count, train_id);
    return 0;
}

// 处理 group add 子命令，新建编组或向已有编组追加车厢。
int cmd_group_add(RailsysState *state, int argc, char **argv)
{
    const char *train_id = nullptr;
    const char *coach_id = nullptr;
    const char *type_id = "second_seat";
    RailsysError error;
    Group *group;
    int i;

    if (argc != 2 && argc != 4 && argc != 6) {
        fprintf(stderr, "error: usage: railsys group add --train <id> "
                        "[--coach <id>] [--type <type_id>]\n");
        return 2;
    }
    for (i = 0; i < argc; i += 2) {
        if (strcmp(argv[i], "--train") == 0) {
            train_id = argv[i + 1];
        } else if (strcmp(argv[i], "--coach") == 0) {
            coach_id = argv[i + 1];
        } else if (strcmp(argv[i], "--type") == 0) {
            type_id = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    if (train_id == nullptr) {
        fprintf(stderr, "error: usage: railsys group add --train <id> "
                        "[--coach <id>] [--type <type_id>]\n");
        return 2;
    }

    group = group_find(state->groups, state->group_count, train_id);
    if (group == nullptr) {
        if (coach_id != nullptr && strcmp(coach_id, "C1") != 0) {
            fprintf(stderr, "error: new group must start with C1\n");
            return 2;
        }
        if (service_group_create(state, train_id, type_id, &error) != 0) {
            return report_service_error(&error);
        }
    } else {
        char auto_id[16];

        if (coach_id == nullptr) {
            group_format_coach_id(group_next_coach_number(group),
                                  auto_id, sizeof(auto_id));
            coach_id = auto_id;
        }
        if (service_group_add_coach(state, train_id, coach_id,
                                    type_id, &error) != 0) {
            return report_service_error(&error);
        }
    }
    return 0;
}

// 处理 group update 子命令，修改已有车厢类型。
int cmd_group_update(RailsysState *state, int argc, char **argv)
{
    const char *train_id = nullptr;
    const char *coach_id = nullptr;
    const char *type_id = nullptr;
    RailsysError error;
    int i;

    if (argc != 6) {
        fprintf(stderr, "error: usage: railsys group update --train <id> "
                        "--coach <id> --type <type_id>\n");
        return 2;
    }
    for (i = 0; i < argc; i += 2) {
        if (strcmp(argv[i], "--train") == 0) {
            train_id = argv[i + 1];
        } else if (strcmp(argv[i], "--coach") == 0) {
            coach_id = argv[i + 1];
        } else if (strcmp(argv[i], "--type") == 0) {
            type_id = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    if (train_id == nullptr || coach_id == nullptr ||
        type_id == nullptr) {
        fprintf(stderr, "error: usage: railsys group update --train <id> "
                        "--coach <id> --type <type_id>\n");
        return 2;
    }
    if (service_group_update_coach_type(state, train_id, coach_id,
                                        type_id, &error) != 0) {
        return report_service_error(&error);
    }
    return 0;
}

// 处理 group del 子命令，删除车厢；删空后删除整个编组。
int cmd_group_del(RailsysState *state, int argc, char **argv)
{
    const char *train_id = nullptr;
    const char *coach_id = nullptr;
    RailsysError error;
    int i;

    if (argc != 4) {
        fprintf(stderr, "error: usage: railsys group del --train <id> "
                        "--coach <id>\n");
        return 2;
    }
    for (i = 0; i < argc; i += 2) {
        if (strcmp(argv[i], "--train") == 0) {
            train_id = argv[i + 1];
        } else if (strcmp(argv[i], "--coach") == 0) {
            coach_id = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    if (train_id == nullptr || coach_id == nullptr) {
        fprintf(stderr, "error: usage: railsys group del --train <id> "
                        "--coach <id>\n");
        return 2;
    }

    if (service_group_del_coach(state, train_id, coach_id,
                                &error) != 0) {
        return report_service_error(&error);
    }
    return 0;
}

// 处理 seat alloc 子命令，从指定车厢的空闲链表分配座席。
int cmd_seat_alloc(RailsysState *state, int argc, char **argv)
{
    const char *train_id = nullptr;
    const char *coach_id = nullptr;
    const char *count_text = nullptr;
    char ids[SEAT_TOTAL][8];
    RailsysError error;
    int count = 1;
    int allocated = 0;
    int i;

    if (argc % 2 != 0) {
        fprintf(stderr, "error: usage: railsys seat alloc --train <id> "
                        "--coach <id> [--count <n>]\n");
        return 2;
    }
    for (i = 0; i < argc; i += 2) {
        if (strcmp(argv[i], "--train") == 0) {
            train_id = argv[i + 1];
        } else if (strcmp(argv[i], "--coach") == 0) {
            coach_id = argv[i + 1];
        } else if (strcmp(argv[i], "--count") == 0) {
            count_text = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    if (train_id == nullptr || coach_id == nullptr) {
        fprintf(stderr, "error: usage: railsys seat alloc --train <id> "
                        "--coach <id> [--count <n>]\n");
        return 2;
    }
    if (count_text != nullptr) {
        char *end = nullptr;
        long value = strtol(count_text, &end, 10);

        if (end == count_text || *end != '\0' ||
            value <= 0 || value > INT_MAX) {
            fprintf(stderr, "error: invalid value for --count: %s\n",
                    count_text);
            return 2;
        }
        count = (int)value;
    }

    if (service_seat_alloc(state, train_id, coach_id, count, ids,
                           SEAT_TOTAL, &allocated, &error) != 0) {
        return report_service_error(&error);
    }
    for (i = 0; i < allocated; ++i) {
        printf("allocated\t%s\n", ids[i]);
    }
    return 0;
}

// 处理 seat free 子命令，释放指定车厢中的座席并保存状态。
int cmd_seat_free(RailsysState *state, int argc, char **argv)
{
    const char *train_id = nullptr;
    const char *coach_id = nullptr;
    const char *seat_id = nullptr;
    RailsysError error;
    int i;

    if (argc != 6) {
        fprintf(stderr, "error: usage: railsys seat free --train <id> "
                        "--coach <id> --id <seat_id>\n");
        return 2;
    }
    for (i = 0; i < argc; i += 2) {
        if (strcmp(argv[i], "--train") == 0) {
            train_id = argv[i + 1];
        } else if (strcmp(argv[i], "--coach") == 0) {
            coach_id = argv[i + 1];
        } else if (strcmp(argv[i], "--id") == 0) {
            seat_id = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    if (train_id == nullptr || coach_id == nullptr || seat_id == nullptr) {
        fprintf(stderr, "error: usage: railsys seat free --train <id> "
                        "--coach <id> --id <seat_id>\n");
        return 2;
    }

    if (service_seat_free(state, train_id, coach_id, seat_id,
                          &error) != 0) {
        return report_service_error(&error);
    }
    return 0;
}

// 处理 seat list 子命令，只读打印指定车厢的已占用座席。
int cmd_seat_list(RailsysState *state, int argc, char **argv)
{
    const char *train_id = nullptr;
    const char *coach_id = nullptr;
    Coach *coach;
    RailsysError error;
    int i;

    if (argc != 4) {
        fprintf(stderr, "error: usage: railsys seat list --train <id> "
                        "--coach <id>\n");
        return 2;
    }
    for (i = 0; i < argc; i += 2) {
        if (strcmp(argv[i], "--train") == 0) {
            train_id = argv[i + 1];
        } else if (strcmp(argv[i], "--coach") == 0) {
            coach_id = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    if (train_id == nullptr || coach_id == nullptr) {
        fprintf(stderr, "error: usage: railsys seat list --train <id> "
                        "--coach <id>\n");
        return 2;
    }

    railsys_error_clear(&error);
    coach = find_target_coach(state, train_id, coach_id, &error);
    if (coach == nullptr) {
        return report_service_error(&error);
    }
    seat_print(&coach->seats);
    return 0;
}

// 处理 train seed：从全部模板开行当天车次。
int cmd_train_seed(RailsysState *state, int argc, char **argv)
{
    RailsysError error;
    int created = 0;
    int skipped = 0;
    int missing = 0;

    (void)argv;
    if (argc != 0) {
        fprintf(stderr, "error: usage: railsys train seed\n");
        return 2;
    }
    if (service_create_all_trains(state, &created, &skipped, &missing,
                                  &error) != 0) {
        fprintf(stderr, "error: %s\n", error.message);
        return 1;
    }
    printf("created\t%d\nskipped\t%d\nmissing\t%d\n", created,
           skipped, missing);
    return 0;
}

// 处理 train route：显示指定车次的经停路线。
int cmd_train_route(RailsysState *state, int argc, char **argv)
{
    const char *id = nullptr;
    Train *train;
    int i;

    for (i = 0; i < argc; i += 2) {
        if (strcmp(argv[i], "--id") == 0 && i + 1 < argc) {
            id = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    if (id == nullptr || argc != 2) {
        fprintf(stderr, "error: usage: railsys train route --id <id>\n");
        return 2;
    }
    train = seqlist_find_by_id(&state->trains, id);
    if (train == nullptr) {
        fprintf(stderr, "error: train not found: %s\n", id);
        return 1;
    }
    for (i = 0; i < train->stop_count; ++i) {
        printf("%s\t%d\t%s\t%s\t%s\n", train->id, i + 1,
               train->stop_station[i], train->stop_arrive[i],
               train->stop_depart[i]);
    }
    return 0;
}


// 处理 ticket buy：按区间购票，未指定车次时自动选择最早可售车次。
int cmd_ticket_buy(RailsysState *state, int argc, char **argv)
{
    const char *from = nullptr;
    const char *to = nullptr;
    const char *name = nullptr;
    const char *id_number = nullptr;
    const char *phone = nullptr;
    const char *email = nullptr;
    const char *type = nullptr;
    const char *train_id = nullptr;
    RailsysError error;
    char coach[16];
    char seat[8];
    int i;

    for (i = 0; i < argc; i += 2) {
        if (i + 1 >= argc) {
            fprintf(stderr, "error: incomplete option: %s\n", argv[i]);
            return 2;
        }
        if (strcmp(argv[i], "--from") == 0) {
            from = argv[i + 1];
        } else if (strcmp(argv[i], "--to") == 0) {
            to = argv[i + 1];
        } else if (strcmp(argv[i], "--name") == 0) {
            name = argv[i + 1];
        } else if (strcmp(argv[i], "--id") == 0) {
            id_number = argv[i + 1];
        } else if (strcmp(argv[i], "--phone") == 0) {
            phone = argv[i + 1];
        } else if (strcmp(argv[i], "--email") == 0) {
            email = argv[i + 1];
        } else if (strcmp(argv[i], "--type") == 0) {
            type = argv[i + 1];
        } else if (strcmp(argv[i], "--train") == 0) {
            train_id = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    if (from == nullptr || to == nullptr || name == nullptr ||
        id_number == nullptr ||
        (phone == nullptr && email == nullptr)) {
        fprintf(stderr,
                "error: usage: railsys ticket buy --from <station> "
                "--to <station> --name <name> --id <id_number> "
                "[--phone <phone>] [--email <email>] "
                "[--type <type_id>] [--train <train_id>]\n");
        return 2;
    }
    if (train_id != nullptr) {
        if (service_passenger_purchase(state, train_id, type, from, to,
                                       name, id_number, phone, email,
                                       coach, sizeof(coach), seat,
                                       sizeof(seat), &error) != 0) {
            fprintf(stderr, "error: %s\n", error.message);
            return 1;
        }
        printf("%s\t%s\t%s\t%s\t%s\n", train_id, from, to, coach, seat);
        return 0;
    }
    {
        int best = -1;

        for (i = 0; i < state->trains.length; ++i) {
            const Train *t = &state->trains.data[i];
            int fi;
            int ti;

            if (t->stop_count > 0) {
                fi = -1;
                ti = -1;
                for (int k = 0; k < t->stop_count; ++k) {
                    if (strcmp(t->stop_station[k], from) == 0) {
                        fi = k;
                    }
                    if (strcmp(t->stop_station[k], to) == 0) {
                        ti = k;
                    }
                }
                if (fi < 0 || ti < 0 || fi >= ti) {
                    continue;
                }
            } else if (strcmp(t->from, from) != 0 ||
                       strcmp(t->to, to) != 0) {
                continue;
            }
            if (best < 0 || strcmp(t->depart,
                                   state->trains.data[best].depart) < 0) {
                best = i;
            }
        }
        if (best < 0) {
            fprintf(stderr, "error: no train available: %s -> %s\n",
                    from, to);
            return 1;
        }
        if (service_passenger_purchase(
                state, state->trains.data[best].id, type, from, to,
                name, id_number, phone, email, coach, sizeof(coach),
                seat, sizeof(seat), &error) != 0) {
            fprintf(stderr, "error: %s\n", error.message);
            return 1;
        }
        printf("%s\t%s\t%s\t%s\t%s\n",
               state->trains.data[best].id, from, to, coach, seat);
    }
    return 0;
}


// 处理 ticket transfer：查询中转优选方案。
int cmd_ticket_transfer(RailsysState *state, int argc, char **argv)
{
    const char *from = nullptr;
    const char *to = nullptr;
    int sort_mode = 0;
    RailsysError error;
    TransferPlan plans[MAX_TRANSFER_PLANS];
    int count = 0;
    int i;

    for (i = 0; i < argc; i += 2) {
        if (i + 1 >= argc) {
            fprintf(stderr, "error: incomplete option: %s\n", argv[i]);
            return 2;
        }
        if (strcmp(argv[i], "--from") == 0) {
            from = argv[i + 1];
        } else if (strcmp(argv[i], "--to") == 0) {
            to = argv[i + 1];
        } else if (strcmp(argv[i], "--sort") == 0) {
            sort_mode = atoi(argv[i + 1]);
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    if (from == nullptr || to == nullptr) {
        fprintf(stderr,
                "error: usage: railsys ticket transfer --from <station> "
                "--to <station> [--sort 0..3]\n");
        return 2;
    }
    if (sort_mode < 0 || sort_mode > 3) {
        fprintf(stderr, "error: invalid sort mode: %d\n", sort_mode);
        return 2;
    }
    if (service_find_transfer_plans(state, from, to, sort_mode, plans,
                                    MAX_TRANSFER_PLANS, &count,
                                    &error) != 0) {
        fprintf(stderr, "error: %s\n", error.message);
        return 1;
    }
    for (i = 0; i < count; ++i) {
        const TransferPlan *p = &plans[i];

        printf("%s\t%s\t%s\t%s\t%s\t%d\t%s\t%s\t%s\t%d\t%d\t%d\t%d\n",
               p->train1, p->from, p->dep1, p->arr1, p->transfer,
               p->wait_minutes, p->train2, p->dep2, p->arr2,
               p->duration_minutes, p->detour_km, p->free_seats1,
               p->free_seats2);
    }
    return 0;
}


// 处理 train reassign：用现有列车修改某天某趟行程。
int cmd_train_reassign(RailsysState *state, int argc, char **argv)
{
    const char *id = nullptr;
    const char *train_id = nullptr;
    const char *route_id = nullptr;
    const char *depart = nullptr;
    const Train *old;
    Train snapshot;
    char depart_buf[8];
    RailsysError error;
    int i;

    for (i = 0; i < argc; i += 2) {
        if (i + 1 >= argc) {
            fprintf(stderr, "error: incomplete option: %s\n", argv[i]);
            return 2;
        }
        if (strcmp(argv[i], "--id") == 0) {
            id = argv[i + 1];
        } else if (strcmp(argv[i], "--train") == 0) {
            train_id = argv[i + 1];
        } else if (strcmp(argv[i], "--route") == 0) {
            route_id = argv[i + 1];
        } else if (strcmp(argv[i], "--depart") == 0) {
            depart = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    if (id == nullptr || train_id == nullptr) {
        fprintf(stderr,
                "error: usage: railsys train reassign --id <old_id> "
                "--train <new_train_id> [--route <route_id>] "
                "[--depart HH:MM]\n");
        return 2;
    }
    old = seqlist_find_by_id(&state->trains, id);
    if (old == nullptr) {
        fprintf(stderr, "error: train not found: %s\n", id);
        return 1;
    }
    snapshot = *old;
    if (depart == nullptr) {
        snprintf(depart_buf, sizeof(depart_buf), "%s", snapshot.depart);
        depart = depart_buf;
    }
    if (service_train_trip_update(state, id, train_id,
                                  route_id != nullptr ? route_id : "",
                                  depart, &error) != 0) {
        fprintf(stderr, "error: %s\n", error.message);
        return 1;
    }
    {
        const Train *updated =
            seqlist_find_by_id(&state->trains, train_id);

        if (updated != nullptr) {
            printf("%s\t%s\t%s\t%s\t%s\n", updated->id, updated->from,
                   updated->to, updated->depart, updated->arrive);
        }
    }
    return 0;
}


// 单调时钟毫秒数，用于索引性能测试。
static double monotonic_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0.0;
    }
    return (double)ts.tv_sec * 1000.0 + (double)ts.tv_nsec / 1000000.0;
}

// 处理 search station：用 KMP 在站点名称中搜索关键词。
int cmd_search_station(RailsysState *state, int argc, char **argv)
{
    const char *keyword = nullptr;
    int i;

    for (i = 0; i < argc; i += 2) {
        if (i + 1 >= argc) {
            fprintf(stderr, "error: incomplete option: %s\n", argv[i]);
            return 2;
        }
        if (strcmp(argv[i], "--keyword") == 0) {
            keyword = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    if (keyword == nullptr) {
        fprintf(stderr,
                "error: usage: railsys search station --keyword <text>\n");
        return 2;
    }
    for (i = 0; i < state->stations.length; ++i) {
        const Station *st = &state->stations.data[i];

        if (kmp_search(st->station, keyword) >= 0) {
            printf("station\t%s\t%s\t%s\n", st->city, st->station,
                   st->grade);
        }
    }
    return 0;
}

// 处理 index query：按 bst/hash/btree 查询当前日期车次。
int cmd_index_query(RailsysState *state, int argc, char **argv)
{
    const char *type_name = nullptr;
    const char *id = nullptr;
    int type;
    int i;
    TrainIndex index;
    const Train *train;

    for (i = 0; i < argc; i += 2) {
        if (i + 1 >= argc) {
            fprintf(stderr, "error: incomplete option: %s\n", argv[i]);
            return 2;
        }
        if (strcmp(argv[i], "--type") == 0) {
            type_name = argv[i + 1];
        } else if (strcmp(argv[i], "--id") == 0) {
            id = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    if (type_name == nullptr || id == nullptr) {
        fprintf(stderr,
                "error: usage: railsys index query --type bst|hash|btree "
                "--id <train_id>\n");
        return 2;
    }
    type = index_type_parse(type_name);
    if (type < 0) {
        fprintf(stderr, "error: invalid index type: %s\n", type_name);
        return 2;
    }
    train_index_init(&index);
    if (train_index_build(&index, state) != 0) {
        train_index_destroy(&index);
        fprintf(stderr, "error: failed to build %s index\n", type_name);
        return 1;
    }
    train = train_index_query(state, &index, type, id);
    if (train == nullptr) {
        train_index_destroy(&index);
        fprintf(stderr, "error: train not found: %s\n", id);
        return 1;
    }
    printf("index\t%s\t%s\t%s\t%s\t%s\t%s\n", index_type_name(type),
           train->id, train->from, train->to, train->depart,
           train->arrive);
    train_index_destroy(&index);
    return 0;
}

// 处理 index bench：同一批车次分别构建三种索引并查询相同次数。
int cmd_index_bench(RailsysState *state, int argc, char **argv)
{
    long long queries = 100000;
    int i;
    int type;
    int train_count = state->trains.length;

    for (i = 0; i < argc; i += 2) {
        if (i + 1 >= argc) {
            fprintf(stderr, "error: incomplete option: %s\n", argv[i]);
            return 2;
        }
        if (strcmp(argv[i], "--queries") == 0) {
            char *end = nullptr;
            long long value = strtoll(argv[i + 1], &end, 10);

            if (end == argv[i + 1] || end == nullptr || *end != '\0' ||
                value <= 0) {
                fprintf(stderr, "error: invalid queries: %s\n",
                        argv[i + 1]);
                return 2;
            }
            queries = value;
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    printf("type\tbuild_ms\tquery_ms\tfound\n");
    for (type = INDEX_TYPE_BST; type <= INDEX_TYPE_BTREE; ++type) {
        TrainIndex index;
        double build_start;
        double build_end;
        double query_start;
        double query_end;
        long long found = 0;
        long long q;

        train_index_init(&index);
        build_start = monotonic_ms();
        if (train_index_build_type(&index, state, type) != 0) {
            train_index_destroy(&index);
            fprintf(stderr, "error: failed to build %s index\n",
                    index_type_name(type));
            return 1;
        }
        build_end = monotonic_ms();
        query_start = monotonic_ms();
        for (q = 0; q < queries; ++q) {
            const char *qid;
            int idx = 0;

            if (train_count > 0) {
                idx = (int)(q % (long long)train_count);
                qid = state->trains.data[idx].id;
            } else {
                qid = "";
            }
            if (train_count > 0 &&
                train_index_find(&index, type, qid) != nullptr) {
                ++found;
            }
        }
        query_end = monotonic_ms();
        printf("%s\t%.3f\t%.3f\t%lld\n", index_type_name(type),
               build_end - build_start, query_end - query_start, found);
        train_index_destroy(&index);
    }
    return 0;
}


// 处理 search train：用 KMP 在车次编号、起终点与经停站中搜索关键词。
int cmd_search_train(RailsysState *state, int argc, char **argv)
{
    const char *keyword = nullptr;
    int i;

    for (i = 0; i < argc; i += 2) {
        if (i + 1 >= argc) {
            fprintf(stderr, "error: incomplete option: %s\n", argv[i]);
            return 2;
        }
        if (strcmp(argv[i], "--keyword") == 0) {
            keyword = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    if (keyword == nullptr) {
        fprintf(stderr,
                "error: usage: railsys search train --keyword <text>\n");
        return 2;
    }
    for (i = 0; i < state->trains.length; ++i) {
        const Train *t = &state->trains.data[i];
        int matched = 0;
        int k;

        if (kmp_search(t->id, keyword) >= 0 ||
            kmp_search(t->from, keyword) >= 0 ||
            kmp_search(t->to, keyword) >= 0) {
            matched = 1;
        }
        for (k = 0; k < t->stop_count && matched == 0; ++k) {
            if (kmp_search(t->stop_station[k], keyword) >= 0) {
                matched = 1;
            }
        }
        if (matched != 0) {
            printf("train\t%s\t%s\t%s\t%s\t%s\n", t->id, t->from, t->to,
                   t->depart, t->arrive);
        }
    }
    return 0;
}

// 处理 station query：用哈希表按站点编号或站名精确查找。
int cmd_station_query(RailsysState *state, int argc, char **argv)
{
    const char *station_id = nullptr;
    const char *station_name = nullptr;
    const Station *st = nullptr;
    int i;

    for (i = 0; i < argc; i += 2) {
        if (i + 1 >= argc) {
            fprintf(stderr, "error: incomplete option: %s\n", argv[i]);
            return 2;
        }
        if (strcmp(argv[i], "--id") == 0) {
            station_id = argv[i + 1];
        } else if (strcmp(argv[i], "--name") == 0) {
            station_name = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    if ((station_id == nullptr && station_name == nullptr) ||
        (station_id != nullptr && station_name != nullptr)) {
        fprintf(stderr,
                "error: usage: railsys station query --id S001 | "
                "--name <station>\n");
        return 2;
    }
    if (station_id != nullptr) {
        st = station_hash_find_by_id(state, station_id);
    } else {
        st = station_hash_find(state, station_name);
    }
    if (st == nullptr) {
        fprintf(stderr, "error: station not found\n");
        return 1;
    }
    {
        char idbuf[8];
        int pos = (int)(st - state->stations.data);

        station_id_format(pos, idbuf);
        printf("station\t%s\t%s\t%s\t%s\n", idbuf, st->city, st->station,
               st->grade);
    }
    return 0;
}

// 处理 index range：用 BST 按车次编号范围查询当前日期车次。
int cmd_index_range(RailsysState *state, int argc, char **argv)
{
    const char *type_name = nullptr;
    const char *low = nullptr;
    const char *high = nullptr;
    char ids[MAX_TRAINS][16];
    int count;
    int i;

    for (i = 0; i < argc; i += 2) {
        if (i + 1 >= argc) {
            fprintf(stderr, "error: incomplete option: %s\n", argv[i]);
            return 2;
        }
        if (strcmp(argv[i], "--type") == 0) {
            type_name = argv[i + 1];
        } else if (strcmp(argv[i], "--low") == 0) {
            low = argv[i + 1];
        } else if (strcmp(argv[i], "--high") == 0) {
            high = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }
    if (type_name != nullptr &&
        index_type_parse(type_name) != INDEX_TYPE_BST) {
        fprintf(stderr, "error: index range only supports bst\n");
        return 2;
    }
    if (low == nullptr && high == nullptr) {
        fprintf(stderr,
                "error: usage: railsys index range [--type bst] "
                "[--low id] [--high id]\n");
        return 2;
    }
    count = bst_range_collect(&state->train_index.bst, low, high, ids,
                              MAX_TRAINS);
    for (i = 0; i < count; ++i) {
        const Train *t = train_index_lookup(state, ids[i]);

        if (t != nullptr) {
            printf("index\tbst\t%s\t%s\t%s\t%s\t%s\n", t->id, t->from,
                   t->to, t->depart, t->arrive);
        }
    }
    return 0;
}
