<!-- README.md - railsys 铁路客运实训项目说明 -->

# railsys 铁路客运实训项目

## 简介

`railsys` 是铁路客运实训项目的命令行程序，使用 C++17 编写，编译后生成单个可执行文件，通过 `<noun> <action>` 子命令完成车次、车组和座席相关的操作。

当前已实现车次 CSV 装载、顺序表车次管理、单链表列车编组管理和静态链表座席池。座席池只使用数组下标，不使用 `new`/`malloc`。另外提供基于 ANSI 转义序列和 `termios` 的交互式 TUI，不依赖 ncurses 或其他第三方库。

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
│   ├── tui.cpp
│   └── cmds.cpp
├── data/
│   ├── trains.csv
│   ├── trains.state.csv   # 运行时生成
│   └── state/
│       ├── groups.csv     # 运行时生成
│       └── seats.csv      # 运行时生成
├── docs/
├── Makefile
├── README.md
└── .gitignore
```

## 数据与运行时状态

### 初始数据

`data/trains.csv` 是 UTF-8 编码的 CSV 文件，表头为：

```text
id,from,to,depart,arrive,seats
```

装载器按表头列名定位字段，不依赖列的固定顺序。当前文件包含 8 条初始车次数据。

### 运行时状态

`data/trains.csv` **始终作为只读初始数据，不会被写回**。跨进程状态保存在以下独立文件中：

- `data/trains.state.csv`：完整车次状态快照，由 `train add` / `train update` / `train del` 生成或更新。存在该文件时，train 命令优先从它装载；删除它即可回到 `trains.csv` 的初始数据。
- `data/state/groups.csv`：编组状态，每行格式为 `车次,车厢`。程序启动时若该文件存在则先读入编组表，不存在则从空表开始；`group add` 成功后将整张编组表重写回该文件，`group list` 只读。
- `data/state/seats.csv`：座席状态，每行一个已占用座席号。不存在时座席池全空闲；`seat alloc` 和 `seat free` 成功后重写该文件，`seat list` 只读。

这些文件按需生成，并已加入 `.gitignore`。座席命令只写 `data/state/seats.csv`，不修改其他数据文件。重置全部运行时状态：

```bash
rm -f data/trains.state.csv data/state/groups.csv data/state/seats.csv
```

车次命令使用顺序表，编组命令使用单链表，座席命令使用静态链表。程序退出前由 `group_destroy_all` 释放所有 `Coach` 节点；座席池仅使用数组，不涉及堆分配。

## 编译方法

需要 g++（支持 C++17）与 make，不依赖第三方库。

```bash
make          # 正常构建，启用 -std=c++17 -Wall -Wextra -Werror
make asan     # 使用 AddressSanitizer 和调试信息构建
make clean    # 清理可执行文件与 .o 文件
```

构建产物为当前目录下的 `./railsys`。可执行文件支持 `--help` 查看用法、`--version` 查看版本。

## 交互式 TUI

运行：

```bash
./railsys tui
```

TUI 需要真实交互式终端，建议终端至少为 16 行 × 76 列。界面使用备用屏幕，退出时恢复终端状态；通过管道或重定向运行会返回交互式终端错误。

界面包含三个标签页：

| 标签页 | 按键 | 功能 |
| --- | --- | --- |
| 车次 | `↑` / `↓`、`A`、`E`、`D`、`F`、`T`、`C` | 浏览、新增、修改、删除、按起点/终点筛选、清除筛选 |
| 编组 | `↑` / `↓`、`A` | 浏览编组、添加车次车厢 |
| 座席 | 方向键、`A`、`M`、`F` | 选择座席、分配 1 个、批量分配、释放 |

通用按键：`Tab` 切换标签页，`Q` 退出。新增/编组表单输入留空表示取消；车次编辑表单输入留空表示保留原值；筛选输入留空表示清除。TUI 中的新增、修改、删除、分配和释放会立即写入对应的运行时状态文件。

## 子命令

| 命令 | 说明 | 当前状态 |
| --- | --- | --- |
| `train list [--from 站名] [--to 站名]` | 列出车次，可按出发站和到达站筛选 | 已实现 |
| `train add --id ... --from ... --to ... --depart ... --arrive ... --seats ...` | 在顺序表尾部新增车次并保存状态 | 已实现 |
| `train update --id 编号 [--from ...] [--to ...] [--depart ...] [--arrive ...] [--seats ...]` | 修改已有车次的站点、时间或座席数并保存状态 | 已实现 |
| `train del --id 编号` | 在顺序表中按编号删除车次并保存状态 | 已实现 |
| `group list --train 编号` | 按单链表顺序打印指定车次的全部车厢编号 | 已实现 |
| `group add --train 编号 --coach 编号` | 将车厢尾插到指定车次的单链表编组并保存状态 | 已实现 |
| `seat alloc [--count N]` | 从空闲链表头分配 1 个或最多 N 个座席 | 已实现 |
| `seat free --id 座席号` | 将指定座席挂回空闲链表并保存状态 | 已实现 |
| `seat list` | 打印全部已占用座席 | 已实现 |

命令示例：

```bash
./railsys train list
./railsys train list --from 北京南
./railsys train add --id G9 --from 天津 --to 北京 --depart 09:00 --arrive 10:00 --seats 800
./railsys train update --id G9 --from 天津西 --seats 850
./railsys train del --id G9
./railsys group add --train G1 --coach C1
./railsys group list --train G1
./railsys seat alloc
./railsys seat alloc --count 3
./railsys seat free --id S02
./railsys seat list
```

## 输出与退出码规范

- 成功：使用 `printf` 输出到 stdout，一行一条记录，字段之间用制表符 `\t` 分隔。
- `train list` 按 `id`、`from`、`to`、`depart`、`arrive`、`seats` 的顺序打印每条车次；没有匹配记录时输出为空。
- `group list` 按链表顺序逐行输出车厢编号，每行一个；指定车次没有编组时输出为空。
- `seat alloc` 每成功分配一个座席输出一行 `allocated<TAB>座席号`。`--count` 缺省为 1，最多分配到池满为止。
- `seat list` 按已占用链表顺序逐行输出座席号；没有已占用座席时输出为空。
- `train add`、`train update`、`train del`、`group add`、`seat free` 成功时无 stdout 输出，退出码为 `0`。
- `train update` 至少需要指定一个待修改字段；车次编号本身不允许修改。
- 缺少必需参数、参数值不完整或选项未知：退出码 `2`。
- `train del` 指定编号不存在、`seat free` 指定座席无法释放：退出码 `1`。
- 错误使用 `fprintf(stderr, ...)` 输出，格式为 `error: <说明>`。
- 初始数据装载失败时输出具体提示并以退出码 `1` 结束，例如：
  - `error: cannot open data file: <path>`
  - `error: bad header in <path>`
  - `error: line <n> has <k> fields`
- `railsys` 不带参数或使用 `railsys --help`：输出用法及 9 条命令，退出码为 `0`。
- `railsys tui`：进入交互式界面；未连接交互式终端时输出错误并返回 `1`。
- `railsys --version`：输出 `0.1.0`，退出码为 `0`。
- 未知命令：输出 `error: unknown command: xxx`，退出码为 `2`。

| 退出码 | 含义 |
| --- | --- |
| `0` | 成功 |
| `1` | 业务错误 |
| `2` | 用法错误（如未知命令、缺少必需参数） |