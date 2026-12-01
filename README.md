<!-- README.md - railsys 铁路客运实训项目说明 -->

# railsys 铁路客运实训项目

## 简介

`railsys` 是铁路客运实训项目的命令行程序，使用 C++17 编写，编译后生成单个可执行文件，通过 `<noun> <action>` 子命令完成车次、车组和座席相关的操作。

当前版本：**2.0**。

当前已实现车次 CSV 装载、顺序表车次管理、单链表列车编组管理，以及每节车厢独立的静态链表座席池。新建编组自动生成默认车厢 C1；每节车厢创建时指定座席数（1–60）；删除最后一节车厢时会删除整个编组。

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
│   ├── cmds.cpp
│   └── tui.cpp
├── data/
│   ├── trains.csv
│   ├── trains.state.csv   # 运行时生成
│   └── state/
│       ├── .gitkeep
│       ├── groups/
│       │   ├── .gitkeep
│       │   └── groups.csv # 运行时生成
│       └── seats/
│           ├── .gitkeep
│           └── seats.csv  # 运行时生成
├── docs/
├── Makefile
├── README.md
├── verify.sh
└── .gitignore
```

## 数据与运行时状态

### 初始数据

`data/trains.csv` 是 UTF-8 编码的 CSV 文件，表头为：

```text
id,from,to,depart,arrive,seats
```

装载器按表头列名定位字段，不依赖列的固定顺序。当前文件包含 9 条初始车次数据。

### 运行时状态

`data/trains.csv` 始终作为只读初始数据，不会被写回。跨进程状态保存在以下文件中：

- `data/trains.state.csv`：完整车次状态快照，由 `train add` / `train update` / `train del` 生成或更新。
- `data/state/groups/groups.csv`：编组定义，每行格式为 `车次,车厢,座位数`。
- `data/state/seats/seats.csv`：每节车厢的已占用座席，每行格式为 `车次,车厢,座席号`。

程序启动时先读取编组定义，再恢复每节车厢的座席占用状态。编组增删或座席分配/释放后会自动保存。

这些文件按需生成，并已加入 `.gitignore`。重置全部运行时状态：

```bash
rm -f data/trains.state.csv data/state/groups/groups.csv data/state/seats/seats.csv
```

### 手工填写格式

`data/state/groups/groups.csv` 不带表头，每行三个字段：

```text
车次,车厢,座位数
G1,C1,40
G1,C2,20
G2,C1,60
```

- 座位数范围为 1–60。
- 同一车次的多行按顺序组成该车次的单链表编组。
- 文件不存在或为空表示没有任何编组。

`data/state/seats/seats.csv` 不带表头，每行表示一个已占用座席：

```text
车次,车厢,座席号
G1,C1,S01
G1,C2,S01
```

- 座席号必须在对应车厢的座位数范围内。
- 同一节车厢内不能重复占用同一个座席。
- 不同车厢可以使用相同的 `Sxx` 编号。
- 文件不存在或为空表示所有车厢座席全空闲。

状态文件不要添加表头、空行或多余逗号，字段前后不要留空格；文件按 UTF-8 保存。旧版“全局 60 座”状态文件与本格式不兼容，升级时请先删除旧状态文件。

## 编译方法

需要 g++（支持 C++17）与 make，不依赖第三方库。

```bash
make          # 正常构建，启用 -std=c++17 -Wall -Wextra -Werror
make asan     # 使用 AddressSanitizer 和调试信息构建
make clean    # 清理可执行文件与 .o 文件
```

构建产物为当前目录下的 `./railsys`。

## 子命令

| 命令 | 说明 |
| --- | --- |
| `train list [--from 站名] [--to 站名]` | 列出车次，可按出发站和到达站筛选 |
| `train add --id ... --from ... --to ... --depart ... --arrive ... --seats ...` | 新增车次并保存状态 |
| `train update --id 编号 [--from ...] [--to ...] [--depart ...] [--arrive ...] [--seats ...]` | 修改车次信息并保存状态 |
| `train del --id 编号` | 删除车次并保存状态 |
| `group list --train 编号` | 打印指定车次的每个车厢、座位数和占用数 |
| `group add --train 编号 [--coach 编号] --seats 数量` | 新建编组（默认 C1）或向已有编组追加车厢 |
| `group del --train 编号 --coach 编号` | 删除车厢；删除最后一节时删除整个编组 |
| `seat alloc --train 编号 --coach 编号 [--count N]` | 从指定车厢分配 1 个或最多 N 个座席 |
| `seat free --train 编号 --coach 编号 --id 座席号` | 释放指定车厢中的座席 |
| `seat list --train 编号 --coach 编号` | 打印指定车厢的已占用座席 |

另有交互式界面：

```bash
./railsys tui
```

命令示例：

```bash
./railsys train list --from 北京南
./railsys group add --train G1 --seats 40
./railsys group add --train G1 --coach C2 --seats 20
./railsys group list --train G1
./railsys seat alloc --train G1 --coach C1 --count 3
./railsys seat list --train G1 --coach C1
./railsys seat free --train G1 --coach C1 --id S02
./railsys group del --train G1 --coach C2
```

## TUI 操作

启动：

```bash
./railsys tui
```

使用 `Tab` 在“车次 / 编组 / 座席”之间切换，`Q` 退出。

### 编组页

| 按键 | 作用 |
| --- | --- |
| `↑` / `↓` | 选择车次编组 |
| `←` / `→` | 选择编组中的车厢 |
| `A` | 新建编组：输入车次编号，再输入默认车厢 C1 的座位数 |
| `C` | 向当前编组追加车厢：输入车厢编号和座位数 |
| `D` | 删除当前选中的车厢；删除最后一节时整组删除 |

### 座席页

座席页只显示并操作“编组页当前选中的车厢”的座席。

| 按键 | 作用 |
| --- | --- |
| 方向键 | 在车厢座席网格中选择座席 |
| `A` | 分配 1 个座席 |
| `M` | 批量分配多个座席 |
| `F` | 释放当前选中的座席 |

编组和座席变化都会立即保存到运行时状态文件。

## 输出与退出码规范

- 成功：使用 `printf` 输出到 stdout，一行一条记录，字段之间用制表符 `\t` 分隔。
- `train list` 按 `id`、`from`、`to`、`depart`、`arrive`、`seats` 的顺序打印每条车次。
- `group list` 每行输出 `车厢号<TAB>座位数<TAB>已占用数`。
- `seat alloc` 每成功分配一个座席输出一行 `allocated<TAB>座席号`。
- `seat list` 按座席链表顺序逐行输出当前车厢的已占用座席号。
- `train add`、`train update`、`train del`、`group add`、`group del`、`seat free` 成功时无 stdout 输出，退出码为 `0`。
- 缺少必需参数、参数值不完整或选项未知：退出码 `2`。
- `train del` 指定编号不存在、`group`/`coach` 不存在、`seat free` 无法释放：退出码 `1`。
- 错误使用 `fprintf(stderr, ...)` 输出，格式为 `error: <说明>`。
- `railsys` 不带参数或使用 `railsys --help`：输出用法及 10 条命令，退出码为 `0`。
- `railsys --version`：输出 `2.0`，退出码为 `0`。
- 未知命令：输出 `error: unknown command: xxx`，退出码为 `2`。

| 退出码 | 含义 |
| --- | --- |
| `0` | 成功 |
| `1` | 业务错误 |
| `2` | 用法错误（如未知命令、缺少必需参数） |

## 内存与数据结构

- 车次使用顺序表。
- 编组使用单链表，每个 `Coach` 节点内含一个独立的静态座席池。
- 座席池使用数组下标模拟链表，不使用 `new`/`malloc`。
- 程序退出前由 `group_destroy_all` 释放所有 `Coach` 节点。