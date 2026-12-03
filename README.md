<!-- README.md - railsys 铁路客运实训项目说明 -->

# railsys 铁路客运实训项目

## 简介

`railsys` 是铁路客运实训项目，使用 C++17 编写。当前已完成阶段 0 的工程化重构，并加入按日期管理车次和座席的功能。

当前版本：**2.0**。

核心规则：

```text
编组：全局共享，与日期无关
车次：按日期分别管理
座席占用：按日期分别管理
```

新建编组自动生成默认车厢 C1；每节车厢创建时指定座位数（1–60）；删除最后一节车厢时删除整个编组。

## 日期规则

程序以启动时的本地日期为 `today`。

| 范围 | 日期 | 权限 |
| --- | --- | --- |
| 可查看 | `today-7` 到 `today+15` | 只读或可编辑 |
| 可编辑 | `today` 到 `today+15` | 可增删改车次、编组和座席 |
| 前 7 天 | `today-7` 到 `today-1` | 只读，可查看车次和座席 |
| 范围外 | 早于 `today-7` 或晚于 `today+15` | 拒绝访问 |

窗口边界都包含在内。例如今天是 `2026-12-03`：

```text
可查看：2026-11-26 ～ 2026-12-18
可编辑：2026-12-03 ～ 2026-12-18
```

早于 `today-7` 的日期数据会自动清理：

```text
2026-11-25 及更早的车次/座席日期文件 → 删除
2026-11-26 及以后                     → 保留
```

清理在每次装载日期状态时执行，包括 CLI 命令和 TUI 日期切换。

## 阶段 0 工程结构

```text
┌─────────────────────────────────────────────┐
│ 前端层：main.cpp / cmds.cpp / tui.cpp        │
├─────────────────────────────────────────────┤
│ 业务服务层：services.cpp                     │
├─────────────────────────────────────────────┤
│ 核心状态与持久化：state.cpp、slist.cpp       │
├─────────────────────────────────────────────┤
│ 数据结构：seqlist.cpp、slist.cpp、           │
│           static_list.cpp、loader.cpp        │
├─────────────────────────────────────────────┤
│ 日期工具：date.cpp                           │
└─────────────────────────────────────────────┘
```

- `librailsys_core.a`：核心静态库，不包含 `main` 和 TUI，可被 CLI、TUI、测试复用。
- `RailsysState`：统一保存当前日期、车次顺序表、共享编组和编组数量。
- `RailsysError`：统一错误文本；核心层不直接向 stderr 输出业务错误。
- `services.cpp`：车次、编组、车厢、座席的业务操作、日期权限检查和保存入口。
- `state.cpp`：核心状态初始化、日期状态装载、旧数据迁移、过期数据清理。
- `date.cpp`：日期校验、日期加减、今天日期和查看/编辑窗口判断。
- `cmds.cpp`：只负责 CLI 参数解析、调用服务和打印结果。
- `tui.cpp`：只负责终端交互和显示，通过服务层修改状态。
- `tests/test_core.cpp`：核心结构、日期、服务层和持久化测试。

## 目录结构

```text
.
├── include/railsys.hpp
├── src/
│   ├── main.cpp
│   ├── loader.cpp
│   ├── seqlist.cpp
│   ├── slist.cpp
│   ├── static_list.cpp
│   ├── date.cpp
│   ├── state.cpp
│   ├── services.cpp
│   ├── cmds.cpp
│   └── tui.cpp
├── tests/
│   └── test_core.cpp
├── data/
│   ├── trains.csv
│   ├── trains.state.csv          # 旧版兼容状态，可能不存在
│   └── state/
│       ├── .gitkeep
│       ├── groups/
│       │   ├── .gitkeep
│       │   └── groups.csv        # 全局共享编组
│       ├── trains/
│       │   ├── .gitkeep
│       │   └── YYYY-MM-DD.csv    # 按日期生成
│       └── seats/
│           ├── .gitkeep
│           ├── YYYY-MM-DD.csv    # 按日期生成
│           └── seats.csv         # 旧版兼容文件，可能不存在
├── docs/
├── Makefile
├── README.md
├── verify.sh
└── .gitignore
```

## 数据与运行时状态

### 初始车次模板

`data/trains.csv` 是 UTF-8 CSV 文件，表头为：

```text
id,from,to,depart,arrive,seats
```

装载器按表头列名定位字段，不依赖列的固定顺序。当前文件包含 9 条初始车次数据。

### 按日期存放车次

程序首次访问某个日期时，如果该日期的车次文件不存在，会从 `data/trains.csv` 生成：

```text
data/state/trains/2026-12-03.csv
```

文件格式与模板相同：

```csv
id,from,to,depart,arrive,seats
G1,杭州西,湖州南浔,09:00,09:31,900
```

- 今天第一次加载时，如果旧版 `data/trains.state.csv` 存在，会优先用它生成今天的文件。
- 日期文件一旦生成，后续修改只影响该日期。
- 如果日期文件只有表头，表示该日期没有任何车次，不会重新从模板生成。
- 文件中的 `seats` 字段仍然保留，但不再是车次列表显示的座席容量；显示值由编组中的车厢实时计算。

### 共享编组

`data/state/groups/groups.csv` 不带表头，每行三个字段：

```text
车次,车厢,座位数
G1,C1,40
G1,C2,20
```

- 编组按车次编号共享，不属于某个日期。
- 修改编组会影响所有日期。
- 删除车厢时会删除所有日期文件中该车厢的座席记录。
- 编组结构修改也受当前日期权限约束，前 7 天只读。

### 按日期存放座席

`data/state/seats/2026-12-03.csv` 不带表头，每行三个字段：

```text
车次,车厢,座席号
G1,C1,S01
G1,C1,S02
```

- 文件名中的日期决定归属。
- 同一车厢、同一座席号，不同日期可以分别占用。
- 同一天、同一车厢内不能重复占用同一座席。
- 不同车厢可以使用相同的 `Sxx` 编号。
- 只保存已占用座席，空闲座席不落盘。
- 文件不存在表示该日期所有车厢座席全空闲。

旧版 `data/state/seats/seats.csv` 不含日期。若今天还没有座席日期文件，程序会尝试把它迁移为今天的座席文件。

### 车次座位统计

`train list` 显示的座席数据不是车次 CSV 中的静态 `seats`，而是当前日期下由编组计算出的统计值：

```text
总座席数 = 该车次所有车厢座位数之和
已占用数 = 当前日期下这些车厢中已占用座席数之和
空余座席数 = 总座席数 - 已占用数
```

例如：

```text
G1
 ├── C1：40 座，已占 2
 └── C2：20 座，已占 1

总座席 60，已占 3，空余 57
```

- 没有编组时，三项都显示 `0`。
- 切换日期后，总座席数不变，已占和空余按该日期重新计算。
- 编组和座席文件格式不变。

### 状态清理

每次装载日期状态时：

1. 计算 `cutoff = today - 7`；
2. 扫描 `data/state/trains/` 和 `data/state/seats/`；
3. 只处理文件名严格为 `YYYY-MM-DD.csv` 的文件；
4. 删除日期早于 `cutoff` 的文件；
5. 跳过 `.gitkeep`、`groups.csv` 等非日期文件。

日期文件按需生成，并已加入 `.gitignore`。重置全部运行时状态：

```bash
rm -f data/trains.state.csv
rm -f data/state/groups/groups.csv
rm -f data/state/trains/*.csv
rm -f data/state/seats/*.csv
```

## 编译与测试

需要 g++（支持 C++17）与 make，不依赖第三方库。

```bash
make          # 构建 librailsys_core.a 和 railsys
make test     # 构建并运行核心测试
make asan     # 生成 AddressSanitizer 版本 railsys_asan
make clean    # 清理可执行文件、静态库与 .o 文件
```

构建产物：

```text
librailsys_core.a    核心静态库
railsys              CLI/TUI 可执行文件
railsys_asan         AddressSanitizer 构建
tests/test_core      核心测试程序
```

`make test` 覆盖日期校验、窗口边界、跨日座席隔离、只读权限、旧数据清理、顺序表、编组、座席统计和持久化。

## 子命令

`--date YYYY-MM-DD` 是全局选项，可放在命令参数中；不写时默认今天。`main` 会先解析并移除该选项，再按日期装载状态。

| 命令 | 说明 |
| --- | --- |
| `train list [--date 日期] [--from 站名] [--to 站名]` | 列出指定日期的车次，并显示总座席、已占、空余，可按站名筛选 |
| `train add --date 日期 --id ... --from ... --to ... --depart ... --arrive ... --seats ...` | 在可编辑日期新增车次 |
| `train update --date 日期 --id 编号 [--from ...] [--to ...] [--depart ...] [--arrive ...] [--seats ...]` | 修改指定日期的车次 |
| `train del --date 日期 --id 编号` | 删除指定日期的车次 |
| `group list [--date 日期] --train 编号` | 打印指定日期下各车厢的座位数和占用数 |
| `group add --train 编号 [--coach 编号] --seats 数量` | 新建编组（默认 C1）或向已有编组追加车厢 |
| `group del --train 编号 --coach 编号` | 删除车厢；删除最后一节时删除整个编组 |
| `seat alloc --date 日期 --train 编号 --coach 编号 [--count N]` | 从指定日期的车厢分配座席 |
| `seat free --date 日期 --train 编号 --coach 编号 --id 座席号` | 释放指定日期的座席 |
| `seat list [--date 日期] --train 编号 --coach 编号` | 打印指定日期、指定车厢的已占用座席 |

另有交互式界面：

```bash
./railsys tui
./railsys tui --date 2026-12-04
```

命令示例：

```bash
# 查看今天和明天
./railsys train list
./railsys train list --date 2026-12-04

# 输出 8 列：
# id  from  to  depart  arrive  总座席  已占  空余
# G1  杭州西  湖州南浔  09:00  09:31  60      3     57

# 在可编辑日期新增车次
./railsys train add --date 2026-12-04 \
  --id N1 --from 杭州西 --to 上海虹桥 \
  --depart 08:00 --arrive 09:10 --seats 800

# 创建共享编组
./railsys group add --train G1 --seats 40
./railsys group add --train G1 --coach C2 --seats 20

# 不同日期独立分配座席
./railsys seat alloc --date 2026-12-03 --train G1 --coach C1 --count 3
./railsys seat alloc --date 2026-12-04 --train G1 --coach C1 --count 2

# 查看指定日期的占用
./railsys group list --date 2026-12-04 --train G1
./railsys seat list --date 2026-12-04 --train G1 --coach C1

# 前 7 天只读，尝试修改会返回错误
./railsys train add --date 2026-11-30 \
  --id P1 --from A --to B --depart 01:00 --arrive 02:00 --seats 100
```

## TUI 操作

启动：

```bash
./railsys tui
```

顶部显示当前日期和只读状态：

```text
日期：2026-12-03    [只读]
```

使用 `Tab` 在“车次 / 编组 / 座席”之间切换，`Q` 退出。

### 日期切换

| 按键 | 作用 |
| --- | --- |
| `[` / `]` | 前一天 / 后一天 |
| `Y` | 手动输入日期 `YYYY-MM-DD` |
| `H` | 回到今天 |

切换日期后：

- 车次列表重新加载；
- 共享编组保持不变；
- 编组占用数、座席页切换到该日期；
- 前 7 天显示 `[只读]`，新增、修改、删除车次和分配/释放座席会被拒绝。

### 车次页

车次表格显示 `总座 / 已占 / 空余` 三列，数值按当前日期计算。

| 按键 | 作用 |
| --- | --- |
| `↑` / `↓` | 选择车次 |
| `A` | 新增车次 |
| `E` | 修改当前车次 |
| `D` | 删除当前车次 |
| `F` / `T` | 按起点 / 终点筛选 |
| `C` | 清除筛选 |

### 编组页

| 按键 | 作用 |
| --- | --- |
| `↑` / `↓` | 选择车次编组 |
| `←` / `→` | 选择编组中的车厢 |
| `A` | 新建编组：输入车次编号，再输入默认车厢 C1 的座位数 |
| `C` | 向当前编组追加车厢：输入车厢编号和座位数 |
| `D` | 删除当前选中的车厢；删除最后一节时整组删除 |

### 座席页

座席页只显示并操作“编组页当前选中的车厢”在当前日期下的座席。

| 按键 | 作用 |
| --- | --- |
| 方向键 | 在车厢座席网格中选择座席 |
| `A` | 分配 1 个座席 |
| `M` | 批量分配多个座席 |
| `F` | 释放当前选中的座席 |

## 输出与退出码规范

- 成功：使用 `printf` 输出到 stdout，一行一条记录，字段之间用制表符 `\t` 分隔。
- `train list` 按 `id`、`from`、`to`、`depart`、`arrive`、`总座席`、`已占`、`空余` 的顺序打印每条车次，字段之间用制表符分隔。
- `group list` 每行输出 `车厢号<TAB>座位数<TAB>已占用数`，占用数属于 `--date` 对应日期。
- `seat alloc` 每成功分配一个座席输出一行 `allocated<TAB>座席号`。
- `seat list` 按座席链表顺序逐行输出当前日期、当前车厢的已占用座席号。
- `train add`、`train update`、`train del`、`group add`、`group del`、`seat free` 成功时无 stdout 输出，退出码为 `0`。
- 缺少必需参数、参数值不完整、选项未知或日期格式错误：退出码 `2`。
- 日期超出可查看范围、过去日期尝试修改、车次/编组/座席不存在：退出码 `1`。
- 清理过期日期文件失败：返回业务错误。
- 错误使用 `fprintf(stderr, ...)` 输出，格式为 `error: <说明>`。
- `railsys` 不带参数或使用 `railsys --help`：输出用法及 10 条命令，退出码为 `0`。
- `railsys --version`：输出 `2.0`，退出码为 `0`。
- 未知命令：输出 `error: unknown command: xxx`，退出码为 `2`。

| 退出码 | 含义 |
| --- | --- |
| `0` | 成功 |
| `1` | 业务错误，包括只读日期和日期窗口错误 |
| `2` | 用法错误，包括未知命令、缺少参数、非法日期格式 |

## 内存与数据结构

- 车次使用顺序表。
- 编组使用单链表，每个 `Coach` 节点内含一个静态座席池。
- 当前只装载一个日期的车次和座席状态；切换日期时重新装载车次并重置座席池。
- 座席池使用数组下标模拟链表，不使用 `new`/`malloc`。
- `RailsysState` 由 `railsys_state_init` 初始化，由 `railsys_state_destroy` 释放。
- 程序退出前由 `railsys_state_destroy` 调用 `group_destroy_all` 释放所有 `Coach` 节点。
- 核心层与服务层不依赖 CLI/TUI，`make test` 可在临时目录中验证持久化而不污染正式状态。

## 当前限制

- CLI `seat list` 只显示已占用座席，不显示空闲座席和完整网格；完整网格请使用 TUI。
- CLI 没有“列出全部编组”的命令，需要指定车次。
- 编组共享意味着删除车厢会让所有日期都不再显示该车厢。
- 日期窗口以启动进程时的本地日期为准；跨午夜长时间运行时，下一次切换日期会重新计算今天。