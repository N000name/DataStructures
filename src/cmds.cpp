// src/cmds.cpp - 车次筛选、车次增删与列车编组命令

#include "railsys.hpp"

#include <cerrno>
#include <climits>
#include <cstddef>
#include <cstdio>
#include <cstdlib>
#include <cstring>

static const char kTrainDataPath[] = "data/trains.csv";
static const char kTrainStatePath[] = "data/trains.state.csv";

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

// 从 CSV 或已有运行时状态装载全部车次到顺序表，成功返回 0。
int train_state_load(SeqList *list)
{
    FILE *state;
    const char *source = kTrainDataPath;
    int count = 0;

    state = fopen(kTrainStatePath, "r");
    if (state != nullptr) {
        fclose(state);
        source = kTrainStatePath;
    } else if (errno != ENOENT) {
        fprintf(stderr, "error: cannot open state file: %s\n",
                kTrainStatePath);
        return -1;
    }

    seqlist_init(list);
    if (load_trains(source, list->data, MAX_TRAINS, &count) != 0) {
        return -1;
    }
    list->length = count;
    return 0;
}

// 将顺序表中的全部车次保存到运行时状态文件，成功返回 0。
int train_state_save(const SeqList *list)
{
    FILE *file;
    int i;

    file = fopen(kTrainStatePath, "w");
    if (file == nullptr) {
        fprintf(stderr, "error: cannot write state file: %s\n",
                kTrainStatePath);
        return -1;
    }

    if (fprintf(file, "id,from,to,depart,arrive,seats\n") < 0) {
        fclose(file);
        fprintf(stderr, "error: cannot write state file: %s\n",
                kTrainStatePath);
        return -1;
    }

    for (i = 0; i < list->length; ++i) {
        if (fprintf(file, "%s,%s,%s,%s,%s,%d\n",
                    list->data[i].id, list->data[i].from,
                    list->data[i].to, list->data[i].depart,
                    list->data[i].arrive, list->data[i].seats) < 0) {
            fclose(file);
            fprintf(stderr, "error: cannot write state file: %s\n",
                    kTrainStatePath);
            return -1;
        }
    }

    if (fclose(file) != 0) {
        fprintf(stderr, "error: cannot write state file: %s\n",
                kTrainStatePath);
        return -1;
    }
    return 0;
}

// 按统一的六字段格式打印一条车次。
static void print_train(const Train *train)
{
    printf("%s\t%s\t%s\t%s\t%s\t%d\n",
           train->id, train->from, train->to,
           train->depart, train->arrive, train->seats);
}

// 处理 train list 子命令，可按出发站和到达站筛选。
int cmd_train_list(int argc, char **argv)
{
    const char *from = nullptr;
    const char *to = nullptr;
    SeqList list;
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

    if (train_state_load(&list) != 0) {
        return 1;
    }

    for (i = 0; i < list.length; ++i) {
        if (from != nullptr && strcmp(list.data[i].from, from) != 0) {
            continue;
        }
        if (to != nullptr && strcmp(list.data[i].to, to) != 0) {
            continue;
        }
        print_train(&list.data[i]);
    }

    return 0;
}

// 处理 train add 子命令，将新车次插入本次进程的顺序表。
int cmd_train_add(int argc, char **argv)
{
    const char *id = nullptr;
    const char *from = nullptr;
    const char *to = nullptr;
    const char *depart = nullptr;
    const char *arrive = nullptr;
    const char *seats_text = nullptr;
    Train train;
    SeqList list;
    char *end = nullptr;
    long seats;
    int i;

    if (argc % 2 != 0) {
        fprintf(stderr, "error: usage: railsys train add --id <id> "
                        "--from <from> --to <to> --depart <HH:MM> "
                        "--arrive <HH:MM> --seats <n>\n");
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
        } else if (strcmp(argv[i], "--seats") == 0) {
            seats_text = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }

    if (id == nullptr || from == nullptr || to == nullptr ||
        depart == nullptr || arrive == nullptr || seats_text == nullptr) {
        fprintf(stderr, "error: usage: railsys train add --id <id> "
                        "--from <from> --to <to> --depart <HH:MM> "
                        "--arrive <HH:MM> --seats <n>\n");
        return 2;
    }

    seats = strtol(seats_text, &end, 10);
    if (end == seats_text || *end != '\0' ||
        seats <= 0 || seats > INT_MAX) {
        fprintf(stderr, "error: invalid value for --seats: %s\n", seats_text);
        return 2;
    }

    if (copy_field(train.id, sizeof(train.id), id) != 0 ||
        copy_field(train.from, sizeof(train.from), from) != 0 ||
        copy_field(train.to, sizeof(train.to), to) != 0 ||
        copy_field(train.depart, sizeof(train.depart), depart) != 0 ||
        copy_field(train.arrive, sizeof(train.arrive), arrive) != 0) {
        fprintf(stderr, "error: train field is too long\n");
        return 2;
    }
    train.seats = (int)seats;

    if (train_state_load(&list) != 0) {
        return 1;
    }
    if (seqlist_add(&list, &train) != 0) {
        fprintf(stderr, "error: train storage is full\n");
        return 1;
    }
    if (train_state_save(&list) != 0) {
        return 1;
    }

    return 0;
}

// 处理 train update 子命令，修改已有车次的非编号字段。
int cmd_train_update(int argc, char **argv)
{
    const char *id = nullptr;
    const char *from = nullptr;
    const char *to = nullptr;
    const char *depart = nullptr;
    const char *arrive = nullptr;
    const char *seats_text = nullptr;
    SeqList list;
    Train updated;
    Train *target;
    char *end = nullptr;
    long seats = 0;
    int has_field = 0;
    int i;

    if (argc < 4 || argc % 2 != 0) {
        fprintf(stderr, "error: usage: railsys train update --id <id> "
                        "[--from <from>] [--to <to>] "
                        "[--depart <HH:MM>] [--arrive <HH:MM>] "
                        "[--seats <n>]\n");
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
        } else if (strcmp(argv[i], "--seats") == 0) {
            seats_text = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }

    if (id == nullptr ||
        (from == nullptr && to == nullptr && depart == nullptr &&
         arrive == nullptr && seats_text == nullptr)) {
        fprintf(stderr, "error: usage: railsys train update --id <id> "
                        "[--from <from>] [--to <to>] "
                        "[--depart <HH:MM>] [--arrive <HH:MM>] "
                        "[--seats <n>]\n");
        return 2;
    }

    if (train_state_load(&list) != 0) {
        return 1;
    }
    target = seqlist_find_by_id(&list, id);
    if (target == nullptr) {
        fprintf(stderr, "error: train not found: %s\n", id);
        return 1;
    }
    updated = *target;

    if (from != nullptr) {
        if (copy_field(updated.from, sizeof(updated.from), from) != 0) {
            fprintf(stderr, "error: train field is too long\n");
            return 2;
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
    if (seats_text != nullptr) {
        seats = strtol(seats_text, &end, 10);
        if (end == seats_text || *end != '\0' ||
            seats <= 0 || seats > INT_MAX) {
            fprintf(stderr, "error: invalid value for --seats: %s\n",
                    seats_text);
            return 2;
        }
        updated.seats = (int)seats;
        has_field = 1;
    }
    if (!has_field) {
        return 2;
    }

    *target = updated;
    if (train_state_save(&list) != 0) {
        return 1;
    }
    return 0;
}

// 处理 train del 子命令，按编号删除车次并保存状态。
int cmd_train_del(int argc, char **argv)
{
    const char *id;
    SeqList list;

    if (argc != 2 || strcmp(argv[0], "--id") != 0) {
        fprintf(stderr,
                "error: usage: railsys train del --id <id>\n");
        return 2;
    }
    id = argv[1];

    if (train_state_load(&list) != 0) {
        return 1;
    }
    if (seqlist_del_by_id(&list, id) != 0) {
        fprintf(stderr, "error: train not found: %s\n", id);
        return 1;
    }
    if (train_state_save(&list) != 0) {
        return 1;
    }

    return 0;
}

// 同时保存编组定义和座席占用状态，成功返回 0。
static int save_group_all(void)
{
    if (group_save_state(g_groups, g_group_count) != 0) {
        return -1;
    }
    if (seat_state_save(g_groups, g_group_count) != 0) {
        return -1;
    }
    return 0;
}

// 处理 group list 子命令，只读打印指定车次编组中的车厢。
int cmd_group_list(int argc, char **argv)
{
    const char *train_id;

    if (argc != 2 || strcmp(argv[0], "--train") != 0) {
        fprintf(stderr,
                "error: usage: railsys group list --train <train_id>\n");
        return 2;
    }
    train_id = argv[1];

    group_print(g_groups, g_group_count, train_id);
    return 0;
}

// 处理 group add 子命令，新建编组或向已有编组追加车厢。
int cmd_group_add(int argc, char **argv)
{
    const char *train_id = nullptr;
    const char *coach_id = nullptr;
    const char *seats_text = nullptr;
    char *end = nullptr;
    long seats_value;
    Group *group;
    int i;

    if (argc % 2 != 0) {
        fprintf(stderr, "error: usage: railsys group add --train <id> "
                        "[--coach <id>] --seats <1-60>\n");
        return 2;
    }

    for (i = 0; i < argc; i += 2) {
        if (strcmp(argv[i], "--train") == 0) {
            train_id = argv[i + 1];
        } else if (strcmp(argv[i], "--coach") == 0) {
            coach_id = argv[i + 1];
        } else if (strcmp(argv[i], "--seats") == 0) {
            seats_text = argv[i + 1];
        } else {
            fprintf(stderr, "error: unknown option: %s\n", argv[i]);
            return 2;
        }
    }

    if (train_id == nullptr || seats_text == nullptr) {
        fprintf(stderr, "error: usage: railsys group add --train <id> "
                        "[--coach <id>] --seats <1-60>\n");
        return 2;
    }

    seats_value = strtol(seats_text, &end, 10);
    if (end == seats_text || *end != '\0' ||
        seats_value < 1 || seats_value > SEAT_TOTAL) {
        fprintf(stderr, "error: invalid value for --seats: %s\n",
                seats_text);
        return 2;
    }

    group = group_find(g_groups, g_group_count, train_id);
    if (group == nullptr) {
        if (coach_id != nullptr && strcmp(coach_id, "C1") != 0) {
            fprintf(stderr, "error: new group must start with C1\n");
            return 2;
        }
        if (group_create_train(g_groups, &g_group_count, train_id,
                               (int)seats_value) != 0) {
            fprintf(stderr, "error: cannot create group: %s\n", train_id);
            return 1;
        }
    } else {
        if (coach_id == nullptr) {
            fprintf(stderr, "error: group already exists; --coach required\n");
            return 2;
        }
        if (group_add_coach(g_groups, &g_group_count, train_id,
                            coach_id, (int)seats_value) != 0) {
            fprintf(stderr, "error: cannot add coach: %s\n", coach_id);
            return 1;
        }
    }

    if (save_group_all() != 0) {
        return 1;
    }
    return 0;
}

// 处理 group del 子命令，删除车厢；删空后删除整个编组。
int cmd_group_del(int argc, char **argv)
{
    const char *train_id = nullptr;
    const char *coach_id = nullptr;
    Group *group;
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

    group = group_find(g_groups, g_group_count, train_id);
    if (group == nullptr) {
        fprintf(stderr, "error: group not found: %s\n", train_id);
        return 1;
    }
    if (group_find_coach(group, coach_id) == nullptr) {
        fprintf(stderr, "error: coach not found: %s\n", coach_id);
        return 1;
    }
    if (group_del_coach(g_groups, &g_group_count, train_id, coach_id) != 0) {
        fprintf(stderr, "error: cannot delete coach: %s\n", coach_id);
        return 1;
    }
    if (save_group_all() != 0) {
        return 1;
    }
    return 0;
}

// 查找命令行指定的车次和车厢，失败时输出错误并返回 nullptr。
static Coach *find_target_coach(const char *train_id, const char *coach_id)
{
    Group *group = group_find(g_groups, g_group_count, train_id);
    Coach *coach;

    if (group == nullptr) {
        fprintf(stderr, "error: group not found: %s\n", train_id);
        return nullptr;
    }
    coach = group_find_coach(group, coach_id);
    if (coach == nullptr) {
        fprintf(stderr, "error: coach not found: %s\n", coach_id);
    }
    return coach;
}

// 处理 seat alloc 子命令，从指定车厢的空闲链表分配座席。
int cmd_seat_alloc(int argc, char **argv)
{
    const char *train_id = nullptr;
    const char *coach_id = nullptr;
    const char *count_text = nullptr;
    char seat_id[8];
    Coach *coach;
    int count = 1;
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

    coach = find_target_coach(train_id, coach_id);
    if (coach == nullptr) {
        return 1;
    }

    for (i = 0; i < count; ++i) {
        if (seat_alloc(&coach->seats, seat_id) != 0) {
            break;
        }
        printf("allocated\t%s\n", seat_id);
    }

    if (seat_state_save(g_groups, g_group_count) != 0) {
        return 1;
    }
    return 0;
}

// 处理 seat free 子命令，释放指定车厢中的座席并保存状态。
int cmd_seat_free(int argc, char **argv)
{
    const char *train_id = nullptr;
    const char *coach_id = nullptr;
    const char *seat_id = nullptr;
    Coach *coach;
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

    coach = find_target_coach(train_id, coach_id);
    if (coach == nullptr) {
        return 1;
    }
    if (seat_free(&coach->seats, seat_id) != 0) {
        fprintf(stderr, "error: seat not found: %s\n", seat_id);
        return 1;
    }
    if (seat_state_save(g_groups, g_group_count) != 0) {
        return 1;
    }
    return 0;
}

// 处理 seat list 子命令，只读打印指定车厢的已占用座席。
int cmd_seat_list(int argc, char **argv)
{
    const char *train_id = nullptr;
    const char *coach_id = nullptr;
    Coach *coach;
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

    coach = find_target_coach(train_id, coach_id);
    if (coach == nullptr) {
        return 1;
    }
    seat_print(&coach->seats);
    return 0;
}