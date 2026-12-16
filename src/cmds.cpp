// src/cmds.cpp - CLI 子命令的参数解析、服务调用与结果输出

#include "railsys.hpp"

#include <climits>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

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