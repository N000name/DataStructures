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
static const char kSeatStatePath[] = "data/state/seats.csv";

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

// 处理 group add 子命令，把车厢尾插到指定车次的编组并保存状态。
int cmd_group_add(int argc, char **argv)
{
    const char *train_id = nullptr;
    const char *coach_id = nullptr;
    int new_group;
    int i;

    if (argc != 4) {
        fprintf(stderr, "error: usage: railsys group add --train <train_id> "
                        "--coach <coach_id>\n");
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
        fprintf(stderr, "error: usage: railsys group add --train <train_id> "
                        "--coach <coach_id>\n");
        return 2;
    }

    new_group = group_find(g_groups, g_group_count, train_id) == nullptr;
    if (group_append(g_groups, g_group_count, train_id, coach_id) != 0) {
        fprintf(stderr, "error: group storage is full\n");
        return 1;
    }
    if (new_group) {
        ++g_group_count;
    }
    if (group_save_state(g_groups, g_group_count) != 0) {
        return 1;
    }

    return 0;
}

// 从 data/state/seats.csv 恢复座席池，文件不存在时保持全空闲。
int seat_state_load(SeatPool *pool)
{
    FILE *file;
    char line[32];
    int used_tail = -1;
    int line_no = 0;

    seat_init(pool);
    file = fopen(kSeatStatePath, "r");
    if (file == nullptr) {
        if (errno == ENOENT) {
            return 0;
        }
        fprintf(stderr, "error: cannot open state file: %s\n",
                kSeatStatePath);
        return -1;
    }

    while (fgets(line, sizeof(line), file) != nullptr) {
        char *id;
        char *extra;
        int index = -1;
        int previous = -1;
        int current;
        int i;

        ++line_no;
        id = strtok(line, "\r\n");
        extra = strtok(nullptr, "\r\n");
        if (id == nullptr || extra != nullptr) {
            fclose(file);
            fprintf(stderr, "error: bad seat state in %s at line %d\n",
                    kSeatStatePath, line_no);
            return -1;
        }

        for (i = 0; i < SEAT_TOTAL; ++i) {
            if (strcmp(pool->slots[i].id, id) == 0) {
                index = i;
                break;
            }
        }
        if (index == -1 || pool->slots[index].used != 0) {
            fclose(file);
            fprintf(stderr, "error: bad seat state in %s at line %d\n",
                    kSeatStatePath, line_no);
            return -1;
        }

        current = pool->free_head;
        while (current != -1 && current != index) {
            previous = current;
            current = pool->slots[current].next;
        }
        if (current == -1) {
            fclose(file);
            fprintf(stderr, "error: bad seat state in %s at line %d\n",
                    kSeatStatePath, line_no);
            return -1;
        }

        if (previous == -1) {
            pool->free_head = pool->slots[index].next;
        } else {
            pool->slots[previous].next = pool->slots[index].next;
        }

        pool->slots[index].used = 1;
        pool->slots[index].next = -1;
        if (used_tail == -1) {
            pool->used_head = index;
        } else {
            pool->slots[used_tail].next = index;
        }
        used_tail = index;
    }

    if (ferror(file)) {
        fclose(file);
        fprintf(stderr, "error: cannot read state file: %s\n",
                kSeatStatePath);
        return -1;
    }
    fclose(file);
    return 0;
}

// 将全部已占用座席按链表顺序写入状态文件，成功返回 0。
int seat_state_save(const SeatPool *pool)
{
    FILE *file;
    int index;

    file = fopen(kSeatStatePath, "w");
    if (file == nullptr) {
        fprintf(stderr, "error: cannot write state file: %s\n",
                kSeatStatePath);
        return -1;
    }

    index = pool->used_head;
    while (index != -1) {
        if (fprintf(file, "%s\n", pool->slots[index].id) < 0) {
            fclose(file);
            fprintf(stderr, "error: cannot write state file: %s\n",
                    kSeatStatePath);
            return -1;
        }
        index = pool->slots[index].next;
    }

    if (fclose(file) != 0) {
        fprintf(stderr, "error: cannot write state file: %s\n",
                kSeatStatePath);
        return -1;
    }
    return 0;
}

// 处理 seat alloc 子命令，从空闲链表头连续分配座席。
int cmd_seat_alloc(int argc, char **argv)
{
    SeatPool pool;
    char seat_id[8];
    int count = 1;
    int i;

    if (argc != 0) {
        char *end = nullptr;
        long value;

        if (argc != 2 || strcmp(argv[0], "--count") != 0) {
            fprintf(stderr,
                    "error: usage: railsys seat alloc [--count <n>]\n");
            return 2;
        }

        value = strtol(argv[1], &end, 10);
        if (end == argv[1] || *end != '\0' ||
            value <= 0 || value > INT_MAX) {
            fprintf(stderr, "error: invalid value for --count: %s\n",
                    argv[1]);
            return 2;
        }
        count = (int)value;
    }

    if (seat_state_load(&pool) != 0) {
        return 1;
    }

    for (i = 0; i < count; ++i) {
        if (seat_alloc(&pool, seat_id) != 0) {
            break;
        }
        printf("allocated\t%s\n", seat_id);
    }

    if (seat_state_save(&pool) != 0) {
        return 1;
    }
    return 0;
}

// 处理 seat free 子命令，释放指定座席并保存状态。
int cmd_seat_free(int argc, char **argv)
{
    const char *id;
    SeatPool pool;

    if (argc != 2 || strcmp(argv[0], "--id") != 0) {
        fprintf(stderr,
                "error: usage: railsys seat free --id <seat_id>\n");
        return 2;
    }
    id = argv[1];

    if (seat_state_load(&pool) != 0) {
        return 1;
    }
    if (seat_free(&pool, id) != 0) {
        fprintf(stderr, "error: seat not found: %s\n", id);
        return 1;
    }
    if (seat_state_save(&pool) != 0) {
        return 1;
    }

    return 0;
}

// 处理 seat list 子命令，只读打印全部已占用座席。
int cmd_seat_list(int argc, char **argv)
{
    SeatPool pool;

    (void)argv;

    if (argc != 0) {
        fprintf(stderr, "error: usage: railsys seat list\n");
        return 2;
    }

    if (seat_state_load(&pool) != 0) {
        return 1;
    }
    seat_print(&pool);
    return 0;
}