# railsys 项目架构说明

## 分层结构

```text
数据层 data/
  静态数据：stations.csv / rail_lines.csv / routes.csv / daily_plan.csv
            trains.csv(330列=每日计划220×1.5) / coach_types.csv / formation_templates.csv
  运行状态：state/{trains,routes,groups,seats,bookings,passengers}/...
        │
核心层 include/railsys.hpp + src/{loader,seqlist,slist,static_list,date,state,route,services,kmp,bst,hash,btree,index}.cpp
  手工数据结构（顺序表、单链表、静态链表、栈）
  kmp       自求 next 数组的中文关键词 KMP 匹配
  bst       普通二叉搜索树（车次编号）
  hash      自写 FNV-1a 哈希 + 线性探测开放寻址
  btree     固定 4 阶 B 树（插入/分裂/查找/销毁）
  index     当前日期车次的三种索引统一封装（内存，不落盘）
  loader    CSV 装载与保存
  route     线路最短路、车次经停时刻计算、按路线库生成车次
  state     按日期装载/切换状态；无车次时自动开行每日计划
  services  业务服务：车次/编组/座席/购票/中转/模板/路线/运行状态
        │
前端层
  CLI/TUI：src/main.cpp、src/cmds.cpp、src/tui.cpp
  Qt GUI ：qt/
    main.cpp       入口选择窗口、全局主题初始化、中文输入准备
    theme.h        全局 QSS 主题、字体、窗口图标
    common.h       Qt 侧公共工具（区间余票、时刻、座席可用性等）
    adminwindow.*  管理员窗口：车次/列车/路线/运行图/站点/编组/乘客
    ticketwindow.* 购票窗口：直达/中转五步向导
    diagram.*      图形化列车运行图自定义控件
        │
验证层 tests/test_core.cpp、verify.sh
```

## 日常计划 A/B 日交替运行

- 每个双向区间（110 个）对应两条相反方向的每日计划路线与两列基础列车（如 `G1001`/`G1002`）；两列列车按日期交替交换方向运行，避免每天固定走同一路线；
- `date_plan_day(date)`（`src/date.cpp`）：以 2026-12-30 为 A 日（0），按日期序号奇偶逐日交替返回 0/1；
- `daily_plan_expected_train`（`src/services.cpp`）：A 日路线由 `plan.id` 执行；B 日由同区间反向计划路线的列车执行；
- `daily_template_station`（`src/services.cpp`）：A 日模板有效当前站为模板当前站；B 日为原路线终点（反向行程出发站）；非每日计划模板保持自身当前站；
- `dispatch_daily_routes`/`choose_template_for_route` 优先选择当日有效站匹配且已完成编组的基础列车，其次才从同字头/任意空闲备用列车中替补；手动发车、行程修改换车、自动开行、一键开行均校验每日有效当前站；
- Qt 列车页、管理员顶栏与购票窗口日期标签显示当日 A/B 类型；发车/换车按有效当前站校验。

## 一键开行调度策略

`service_create_all_trains`（以及空白日期自动开行）逐条处理每日计划路线：

1. 若当天已有车次的经停序列与该路线一致 → 计入 skipped；
2. 否则从列车模板中选择**该日期有效当前站**等于路线出发站且当天未使用的列车：
   - 优先 A/B 日对应的基础列车（A 日 `plan.id`，B 日同区间反向计划列车）；
   - 其次同字头空闲备用列车（非每日计划模板）；
   - 再次同字头空闲列车 / 任意空闲备用列车 / 任意位于出发站的空闲列车；
3. 选中后要求列车已完成编组（手动发车/一键开行）后按路线经停站生成当日车次；首次空白日期自动开行时会先按首字母自动生成基础编组；
4. 出发站没有任何可用列车 → 计入 missing，不强行开行。

## 数据流

1. `railsys_state_load_date` 装载静态数据与指定日期状态；
2. 若当天没有车次，调用 `service_ensure_daily_trains` 按 `daily_plan.csv` 自动开行 220 趟列车并生成编组；
3. 所有修改通过 `service_*` 接口完成并立即保存到 `data/state/YYYY-MM-DD` 对应文件；
4. 前端只读状态或调用服务接口，不直接修改核心结构体；
5. `RailsysState` 内嵌 `TrainIndex train_index` 与 `HashTable station_index`：日期装载/新增/删除/换车时同步维护三种索引，核心服务按车次编号查找统一走哈希索引（O(1) 定位下标），站点校验走站点哈希；B 树索引持久化到 `data/state/btree_index.idx`（路线库编号 + 当日车次编号）；`index query/bench` 也可独立构建临时索引；`search station`/`search train` 用 KMP 匹配站名/车次关键词。

## 核心模块职责

| 模块 | 职责 |
| --- | --- |
| `loader.cpp` | 站点、线路、路线库、每日计划、列车模板、编组模板、座席/乘客/区间状态读写 |
| `route.cpp` | 线路最短路、显式经停路线时刻、每日计划/路线库开局、轮换池兼容 |
| `state.cpp` | 日期装载、日期切换、自动开行、按日期隔离 |
| `services.cpp` | 车次生命周期、每日行程修改（更换现有列车/路线/时间）、编组与座席、购票（自动/指定座位）、候选中转计算与多关键字排序、模板与路线管理、当前站实时计算；所有按车次编号的查找通过内嵌 `TrainIndex` 索引完成，增删改车次时同步维护索引 |
| `tui.cpp` | 全屏终端界面（管理员 + 购票） |
| `kmp.cpp` | KMP 字符串匹配：求 next 数组、中文 UTF-8 关键词站名/车次搜索 |
| `bst.cpp` | 普通二叉搜索树：按车次编号插入/查找/销毁；`bst_range_collect` 支持闭区间有序范围查询 |
| `hash.cpp` | 自写 FNV-1a 哈希，开放寻址线性探测，容量 1024，值域保存车次/站点下标，冲突探测 |
| `btree.cpp` | 固定 4 阶 B 树（最多 3 关键字），预分裂插入、查找、销毁；`btree_save`/`btree_load` 全树持久化 |
| `index.cpp` | 统一索引封装及状态内嵌索引维护：构建/新增/重建/按编号查找（哈希表 O(1) 定位）；站点哈希索引；路线+车次持久化 B 树索引 |
| `cmds.cpp` | CLI 子命令（车次、编组、座席、购票、中转、站名/车次搜索、站点查询、索引查询/范围/基准） |

## 检索结构与复杂度

| 结构 | 设计要点 | 时间复杂度 | 空间 | 适用场景 | 地址 |
| --- | --- | --- | --- | --- | --- |
| KMP | 自求 next 数组，匹配时主串指针不回退，按 UTF-8 字节匹配中文 | O(n+m) | O(m) | 站名关键词搜索、车次编号/起终点/经停站关键词搜索 | `src/kmp.cpp` |
| 普通 BST | 按车次编号字典序，不旋转；中序剪枝区间查询 | 平均 O(log n)，最坏 O(n)；范围 O(log n + k) | O(n) | 车次编号有序检索与范围查询 | `src/bst.cpp` |
| 哈希表 | FNV-1a 32 位自写哈希，开放寻址线性探测，容量 1024，值域存下标 | 平均 O(1)，最坏 O(n) | O(1024) | 车次编号、站点编号/站名精确查找 | `src/hash.cpp` |
| 4 阶 B 树 | 每节点 1~3 关键字，预分裂满子节点，所有叶子同层；全树文本持久化 | O(log_4 n) | O(n) | 大规模路线/车次持久化索引 `data/state/btree_index.idx` | `src/btree.cpp` |
| 统一索引 | `TrainIndex` + 站点哈希 + 持久化 B 树维护，数据源为当前日期状态 | 构建 O(n log n)/O(n) | O(n) | 服务层查找、CLI 查询一致性与性能对比 | `src/index.cpp` |

CLI：
- `railsys search station --keyword 北京` → `station\tcity\tstation\tgrade`
- `railsys search train --keyword 北京` → `train\tid\tfrom\tto\tdepart\tarrive`
- `railsys station query --id S001` / `--name 北京南` → `station\tS001\tcity\tstation\tgrade`
- `railsys index query --type bst|hash|btree --id G1001` → `index\ttype\tid\tfrom\tto\tdepart\tarrive`
- `railsys index range --type bst --low G1001 --high G1005` → 闭区间升序车次
- `railsys index bench --queries 100000` → 表头 `type\tbuild_ms\tquery_ms\tfound` + bst/hash/btree 三行

持久化索引文件：`data/state/btree_index.idx`，格式首行 `RAILBTR1 4 <key_count>`，随后为先序节点记录；内容为路线库编号与当前日期车次编号，装载/保存状态时自动刷新，可用 `btree_load` / `train_index_load_persistent_btree` 重新读取。

验证：`tests/test_core.cpp` 覆盖 KMP/BST 范围查询/哈希冲突与值查找/B 树插入分裂与持久化往返/站点哈希与持久化索引维护；`verify.sh` 覆盖站名/车次搜索、站点精确查找、BST 范围查询、三种索引查询一致性、持久化索引文件与 100000 次基准测试。

## Qt 图形界面结构

- **全局主题 `theme.h`**：深蓝渐变顶栏、卡片、圆角按钮、表格与状态色，窗口图标在程序内绘制；
- **管理员窗口**：顶栏（日历日期选择、摘要、返回主菜单、F5 刷新）、7 个页签；
- **购票窗口**：顶栏 + 步骤条，先选行程再在同一界面用醒目的“直达 / 中转”切换按钮选择模式；
- **运行图控件 `diagram.*`**：
  - 数据：读取 `rail_lines.csv` 选中的线路站序与当天所有车次经停时刻；
  - 计算：解析每趟列车在所选线路上的站序点与绝对时刻，保留站序单调的轨迹；
  - 绘制：横轴 0:00–24:00（及次日 0:00–6:00），纵轴线路站序，斜线为列车运行线；
    G/D/C/K 分色，当前时刻红虚线，特等/一等站高亮，图例与区段统计；
  - 交互：鼠标悬停高亮运行线并显示车次、到发、状态、当前站；点击打开路线详情。

## 中转方案算法

`service_find_transfer_plans`：

1. 基于 `rail_lines.csv` 构建无向加权图，Dijkstra 求出发地/目的地到各站最短里程；
2. 枚举中转站，绕行里程 = dist(A,C)+dist(C,B)-dist(A,B)，过滤 >350 km；
3. 枚举两程车次组合，要求不同车次、等待 15–360 分钟、跨日时刻累加；
4. 计算总历时、等待、绕行、两程余票（复用区间座席逻辑）；
5. 按 4 种排序模式的多关键字比较保留 Top 候选，输出前 64 个可行方案。

## 代码整理说明

- 新增独立模块 `qt/diagram.h/.cpp`，避免继续膨胀 `adminwindow.cpp`；
- 删除历史遗留死代码：旧版 `service_ticket_purchase`/`TicketResult`、Qt 未使用的旧模板创建函数与旧站级标签辅助；
- 新增 `TrainDiagramWidget::setSource` 合并状态与线路更新，避免重复重建；
- `Makefile` 增加 `run-qt` 目标；`CMakeLists.txt` 纳入新模块；
- 统一 Qt 主题与布局规范，数据层与界面层边界保持清晰。
