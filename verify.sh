#!/bin/bash
# railsys 验收脚本：全国站点、每日列车计划、自动开行与核心功能
cd "$(dirname "$0")" || exit 1
pass=0; fail=0
ok()  { echo "  PASS  $1"; pass=$((pass+1)); }
bad() { echo "  FAIL  $1"; fail=$((fail+1)); }

today=$(date +%F)
tomorrow=$(date -d "$today +1 day" +%F)
yesterday=$(date -d "$today -1 day" +%F)
day_type=$(python3 - "$today" <<'PYDAY'
import sys, datetime
print(datetime.date.fromisoformat(sys.argv[1]).toordinal() % 2)
PYDAY
)
if [ "$day_type" = "0" ]; then
  base_train=G1001
else
  base_train=G1002
fi

echo "== 0. 清理运行时状态 =="
for d in trains groups routes bookings passengers seats; do
  rm -f data/state/$d/*.csv
done
rm -f data/state/rotation.csv data/state/btree_index.idx
mkdir -p data/state/groups data/state/seats data/state/trains \
         data/state/passengers data/state/bookings data/state/routes
echo "  已重置 data/state/（当天车次将在首次加载时自动开行），today=$today"

echo "== 1. 编译与核心测试 =="
make clean >/dev/null 2>&1
if make 2>&1 | grep -qi "warning"; then bad "编译有警告"; else ok "编译零警告"; fi
[ -x ./railsys ] && ok "生成可执行文件 railsys" || { bad "没有生成 railsys"; exit 1; }
[ -f librailsys_core.a ] && ok "生成核心静态库 librailsys_core.a" || bad "缺少核心静态库"
if make test >/dev/null 2>&1; then ok "make test 通过"; else bad "make test 失败"; fi
[ "$(./railsys --version 2>/dev/null)" = "2.0" ] && ok "--version 输出 2.0" || bad "--version 输出不对"

echo "== 2. 数据集规模 =="
stations=$(tail -n +2 data/stations.csv | wc -l)
[ "$stations" = "203" ] && ok "全国站点 203 个" || bad "站点数 $stations，期望 203"
daily=$(tail -n +2 data/daily_plan.csv | wc -l)
[ "$daily" = "220" ] && ok "每日计划车次 220 趟" || bad "每日计划 $daily，期望 220"
templates=$(tail -n +2 data/trains.csv | wc -l)
[ "$templates" -ge "330" ] && ok "列车模板 $templates 条（每日计划 220 的 1.5 倍）" || bad "列车模板 $templates，至少 330"
invalid_station=$(awk -F, 'NR==FNR{if(FNR>1)known[$2]=1;next} FNR>1 && !($2 in known){c++} END{print c+0}' data/stations.csv data/trains.csv)
[ "$invalid_station" = "0" ] && ok "列车当前停靠站全部有效" || bad "存在 $invalid_station 条非法停靠站"
lines=$(cut -d, -f1 data/rail_lines.csv | tail -n +2 | sort -u | wc -l)
[ "$lines" = "37" ] && ok "全国线路 37 条" || bad "线路数 $lines，期望 37"
routes=$(tail -n +2 data/routes.csv | wc -l)
[ "$routes" = "225" ] && ok "路线库 225 条（每日计划 220 + 非每日 5）" || bad "路线数 $routes，期望 225"
custom=$(awk -F, 'NR>1 && $3==0' data/routes.csv | wc -l)
[ "$custom" = "5" ] && ok "非每日计划自定义路线 5 条" || bad "自定义路线数 $custom，期望 5"
for g in 特等站 一等站 二等站 三等站 四等站 五等站; do
  n=$(grep -c ",$g\$" data/stations.csv)
  [ "$n" -gt 0 ] && ok "包含 $g $n 个" || bad "缺少 $g"
done

echo "== 3. 每日自动开行与覆盖 =="
n=$(./railsys train list 2>/dev/null | wc -l)
[ "$n" = "220" ] && ok "当天自动开行 220 趟" || bad "当天车次 $n，期望 220"
[ -f "data/state/trains/$today.csv" ] && ok "生成当天车次文件" || bad "缺少当天车次文件"
[ -f "data/state/routes/$today.csv" ] && ok "生成当天路线文件" || bad "缺少当天路线文件"
[ -s data/state/groups/groups.csv ] && ok "自动生成编组" || bad "缺少编组"

python3 - "$today" <<'PY'
import csv, sys
from collections import Counter, defaultdict
today = sys.argv[1]
stations = {r['station']: r['grade'] for r in csv.DictReader(open('data/stations.csv'))}
trains = list(csv.DictReader(open(f'data/state/trains/{today}.csv')))
routes = list(csv.DictReader(open(f'data/state/routes/{today}.csv')))
cnt = Counter(r['station'] for r in routes)
ok = True
bad = []
missing = [s for s in stations if cnt[s] == 0]
if missing: print('  FAIL  未覆盖站点:', missing[:5]); ok = False
else: print('  PASS  203 个站点全部被经过')
pairs = set((t['from'], t['to']) for t in trains)
if any((b, a) not in pairs for a, b in pairs): print('  FAIL  存在单向区间'); ok = False
else: print('  PASS  110 个区间每日双向各一趟')
bad_ep = [(t['id'], t['from'], t['to']) for t in trains
          if not (stations[t['from']].startswith(('特等', '一等')) and
                  stations[t['to']].startswith(('特等', '一等')))]
if bad_ep: print('  FAIL  非特等/一等始发终到:', bad_ep[:3]); ok = False
else: print('  PASS  所有始发终到均为特等/一等站')
avg = {}
for g in ['特等站', '一等站', '二等站', '三等站', '四等站', '五等站']:
    xs = [cnt[s] for s in stations if stations[s] == g]
    avg[g] = sum(xs) / len(xs)
if all(avg[a] > avg[b] for a, b in zip(
        ['特等站', '一等站', '二等站', '三等站', '四等站'],
        ['一等站', '二等站', '三等站', '四等站', '五等站'])):
    print('  PASS  等级频次平均递增:', {k: round(v, 1) for k, v in avg.items()})
else:
    print('  FAIL  等级频次未递增:', avg); ok = False
sys.exit(0 if ok else 1)
PY
[ "$?" = "0" ] && ok "每日覆盖与频次校验通过" || bad "每日覆盖与频次校验失败"

python3 - "$today" <<'PYCHECK'
import csv, sys
today = sys.argv[1]
routes = list(csv.DictReader(open('data/routes.csv')))
custom = [r for r in routes if r['is_daily'] == '0']
cr = list(csv.DictReader(open(f'data/state/routes/{today}.csv')))
by = {}
for x in cr:
    by.setdefault(x['train_id'], []).append(x['station'])
used = 0
for r in custom:
    stops = r['stops'].split('|')
    for t in by.values():
        if t == stops:
            used += 1
if len(custom) == 5 and used == 0:
    print('  PASS  5 条非每日计划路线均为空路线（未添加列车）')
    sys.exit(0)
print(f'  FAIL  自定义空路线校验失败 custom={len(custom)} used={used}')
sys.exit(1)
PYCHECK
[ "$?" = "0" ] && ok "空路线校验通过" || bad "空路线校验失败"

echo "== 4. 路线与购票 =="
stops=$(./railsys train route --id G1001 2>/dev/null | wc -l)
[ "$stops" -ge 10 ] && ok "train route 输出经停站（$stops 站）" || bad "train route 输出异常"
out=$(./railsys ticket buy --from 北京南 --to 上海虹桥 --name 验收乘客 \
      --id 330100199001011234 --phone 13800001234 --type second_seat 2>/dev/null)
[ -n "$out" ] && ok "CLI 购票成功：$(echo "$out" | cut -f1)" || bad "CLI 购票失败"
pax=$(tail -n +2 "data/state/passengers/$today.csv" | wc -l)
[ "$pax" = "1" ] && ok "乘客记录写入" || bad "乘客记录数 $pax"

echo "== 4b. 直达 / 中转方案优选 =="
t_count=$(./railsys ticket transfer --from 拉萨 --to 深圳北 2>/dev/null | wc -l)
[ "$t_count" -ge 1 ] && ok "中转查询返回可行方案（$t_count 条）" || bad "中转查询无方案"
t_cols=$(./railsys ticket transfer --from 拉萨 --to 深圳北 2>/dev/null | head -n 1 | awk -F'\t' '{print NF}')
[ "$t_cols" = "13" ] && ok "中转方案输出 13 列（含时刻/等待/历时/绕行/余票）" || bad "中转输出列数 $t_cols"
if ./railsys ticket transfer --from 拉萨 --to 深圳北 2>/dev/null | awk -F'\t' 'NF!=13 || $6<15 || $6>360 || $12<=0 || $13<=0 {exit 1}'; then
  ok "中转方案满足换乘 15–360 分钟且两程有余票"
else
  bad "中转方案约束校验失败"
fi
if ./railsys ticket transfer --from 拉萨 --to 深圳北 --sort 1 2>/dev/null | awk -F'\t' 'NR==1{p=$10;next} $10<p{exit 1} {p=$10} END{exit 0}'; then
  ok "多关键字排序：总历时最短模式有序"
else
  bad "中转排序校验失败"
fi

echo "== 5. 删除车次级联清理与重开 =="
./railsys train del --id "$base_train" >/dev/null 2>&1
n=$(./railsys train list 2>/dev/null | wc -l)
[ "$n" = "219" ] && ok "删除后 219 趟" || bad "删除后 $n 趟"
pax=$(tail -n +2 "data/state/passengers/$today.csv" | wc -l)
bk=$(tail -n +2 "data/state/bookings/$today.csv" | wc -l)
[ "$pax" = "0" ] && [ "$bk" = "0" ] && ok "乘客与区间记录级联清理" || bad "清理失败 pax=$pax bookings=$bk"
./railsys train seed >/dev/null 2>&1
n=$(./railsys train list 2>/dev/null | wc -l)
[ "$n" = "220" ] && ok "train seed 补齐缺失车次" || bad "补齐后 $n 趟"

echo "== 5b. 先编组后发车与用现有列车修改每日行程 =="
if ./railsys train reassign --id "$base_train" --train G9501 --depart 06:05 >/dev/null 2>&1; then
  bad "未编组的列车未被拒绝发车"
else
  ok "未编组列车不能发车（先编组后发车）"
fi
if ./railsys group add --train G9501 --type second_seat >/dev/null 2>&1; then
  ok "可为尚未发车的备用列车 G9501 预先编组"
else
  bad "为备用列车编组失败"
fi
out=$(./railsys train reassign --id "$base_train" --train G9501 --depart 06:05 2>/dev/null)
echo "$out" | grep -q '^G9501	北京南	上海虹桥	06:05	10:16$' && ok "更换执行列车与出发时间（G1001 或 G1002 → G9501）" || bad "更换执行列车失败：$out"
n=$(./railsys train list 2>/dev/null | wc -l)
[ "$n" = "220" ] && ok "修改行程后当天车次仍为 220 趟" || bad "修改后车次 $n"
stops=$(./railsys train route --id G9501 2>/dev/null | wc -l)
[ "$stops" = "19" ] && ok "更换列车后路线经停保持不变（19 站）" || bad "路线经停数 $stops"
if ./railsys train reassign --id G9501 --train G6001 --depart 06:00 >/dev/null 2>&1; then
  bad "当前站不在出发站的列车未被拒绝"
else
  ok "不在出发站的列车被拒绝（当前站校验）"
fi
out=$(./railsys train reassign --id G9501 --train "$base_train" --route R901 --depart 08:00 2>/dev/null)
echo "$out" | grep -q "^${base_train}	北京南	杭州东	08:00" && ok "更换路线为自定义路线 R901（京杭线）" || bad "更换路线失败：$out"
r=$(./railsys train route --id "$base_train" 2>/dev/null | wc -l)
[ "$r" = "18" ] && ok "新路线经停 18 站" || bad "新路线经停 $r"
if ./railsys train reassign --id "$base_train" --train "$base_train" --route R902 >/dev/null 2>&1; then
  bad "出发站不一致的路线未被拒绝"
else
  ok "路线出发站与行程不一致被拒绝"
fi
./railsys train reassign --id "$base_train" --train "$base_train" --route R001 --depart 06:00 >/dev/null 2>&1
./railsys train list 2>/dev/null | awk -F'\t' -v base="$base_train" '$1==base && $2=="北京南" && $3=="上海虹桥" && $4=="06:00" {found=1} END{exit found?0:1}' \
  && ok "行程恢复为原出发站 北京南→上海虹桥 06:00" || bad "恢复原始行程失败"
./railsys group del --train G9501 --coach 1号车 >/dev/null 2>&1 || true

echo "== 5c. KMP 站点搜索与车次索引 =="
out=$(./railsys search station --keyword 北京 2>/dev/null)
echo "$out" | grep -q '^station	北京	北京南	特等站$' \
  && ok "KMP 中文关键词搜索命中北京南" || bad "KMP 搜索北京南失败"
echo "$out" | grep -q '^station	北京	北京西	特等站$' \
  && ok "KMP 中文关键词搜索命中北京西" || bad "KMP 搜索北京西失败"
if echo "$out" | awk -F'\t' 'NF!=4 || $1!="station" {exit 1}'; then
  ok "站名搜索输出 4 列（station/city/station/grade）"
else
  bad "站名搜索输出格式错误"
fi
empty=$(./railsys search station --keyword 不存在的站名 2>/dev/null | wc -l)
[ "$empty" = "0" ] && ok "KMP 未命中关键词返回空结果" || bad "未命中搜索输出 $empty 行"
line=$(./railsys train list 2>/dev/null | awk -F'\t' '$1=="G1001"{print $1"\t"$2"\t"$3"\t"$4"\t"$5}' | head -n 1)
[ -n "$line" ] && ok "找到真实车次用于索引查询：G1001" || bad "找不到真实车次 G1001"
for idx_type in bst hash btree; do
  out=$(./railsys index query --type "$idx_type" --id G1001 2>/dev/null)
  expected=$(printf 'index\t%s\t%s' "$idx_type" "$line")
  [ "$out" = "$expected" ] \
    && ok "index query $idx_type 命中 G1001" \
    || bad "index query $idx_type 输出错误：$out"
done
if ./railsys index query --type bst --id NO_SUCH_TRAIN >/dev/null 2>&1; then
  bad "索引查询未知车次未返回非 0"
else
  ok "索引查询未知车次返回非 0"
fi
if ./railsys index query --type invalid --id G1001 >/dev/null 2>&1; then
  bad "非法索引类型未返回非 0"
else
  ok "非法索引类型返回非 0"
fi
bench=$(./railsys index bench --queries 100000 2>/dev/null)
header=$(echo "$bench" | head -n 1)
[ "$header" = "$(printf 'type\tbuild_ms\tquery_ms\tfound')" ] \
  && ok "index bench 表头格式正确" || bad "index bench 表头错误：$header"
lines=$(echo "$bench" | tail -n +2 | wc -l)
[ "$lines" = "3" ] && ok "index bench 输出 bst/hash/btree 三行" || bad "index bench 行数 $lines"
for idx_type in bst hash btree; do
  if echo "$bench" | awk -F'\t' -v t="$idx_type" 'NR>1 && $1==t && NF==4 && $2 ~ /^[0-9]+(\.[0-9]+)?$/ && $3 ~ /^[0-9]+(\.[0-9]+)?$/ && $4==100000 {found=1} END{exit found?0:1}'; then
    ok "index bench $idx_type 构建/查询数值有效且 found=100000"
  else
    bad "index bench $idx_type 结果无效"
  fi
done

# KMP 车次关键词搜索
out=$(./railsys search train --keyword 北京 2>/dev/null)
expected_train_line=$(./railsys train list 2>/dev/null | awk -F'\t' -v t="$base_train" '$1==t {printf "train\t%s\t%s\t%s\t%s\t%s",$1,$2,$3,$4,$5}')
[ -n "$expected_train_line" ] && echo "$out" | grep -qx "$expected_train_line" \
  && ok "KMP 车次关键词搜索命中 $base_train" || bad "KMP 车次搜索失败"
if echo "$out" | awk -F'\t' 'NF!=6 || $1!="train" {exit 1}'; then
  ok "车次关键词搜索输出 6 列"
else
  bad "车次关键词搜索输出格式错误"
fi
empty=$(./railsys search train --keyword 不存在的关键词 2>/dev/null | wc -l)
[ "$empty" = "0" ] && ok "KMP 车次搜索未命中返回空结果" || bad "车次搜索未命中输出 $empty 行"

# 哈希表站点编号/站名精确查找
expected_station=$(printf 'station\tS001\t北京\t北京南\t特等站')
out=$(./railsys station query --id S001 2>/dev/null)
[ "$out" = "$expected_station" ] && ok "station query --id S001 精确命中北京南" || bad "站点编号查询失败：$out"
out=$(./railsys station query --name 北京南 2>/dev/null)
[ "$out" = "$expected_station" ] && ok "station query --name 北京南 精确命中" || bad "站名精确查询失败：$out"
if ./railsys station query --id S999 >/dev/null 2>&1; then
  bad "未知站点编号未返回非 0"
else
  ok "未知站点编号查询返回非 0"
fi

# BST 范围查询
range=$(./railsys index range --type bst --low G1001 --high G1005 2>/dev/null)
n=$(echo "$range" | wc -l)
[ "$n" = "5" ] && ok "BST 范围查询 [G1001,G1005] 返回 5 趟" || bad "BST 范围查询返回 $n 行"
if echo "$range" | awk -F'\t' 'NF!=7 || $1!="index" || $2!="bst" || $3<"G1001" || $3>"G1005" || (prev!="" && $3<prev) {exit 1} {prev=$3} END{exit (NR==5)?0:1}'; then
  ok "BST 范围查询结果按编号升序且均在闭区间内"
else
  bad "BST 范围查询结果顺序或范围错误"
fi

# B 树持久化索引文件
if [ -f data/state/btree_index.idx ] && head -n 1 data/state/btree_index.idx | grep -q '^RAILBTR1 4 '; then
  ok "B 树持久化索引文件生成且表头正确"
else
  bad "缺少 B 树持久化索引或表头错误"
fi
if grep -q 'G1001' data/state/btree_index.idx && grep -q 'R001' data/state/btree_index.idx; then
  ok "B 树持久化索引同时包含车次与路线编号"
else
  bad "B 树持久化索引缺少车次/路线编号"
fi

echo "== 6. 日期隔离与只读 =="
m=$(./railsys train list --date "$tomorrow" 2>/dev/null | wc -l)
[ "$m" = "220" ] && ok "次日自动开行 220 趟" || bad "次日车次 $m"
dir_t1=$(./railsys train list 2>/dev/null | awk -F'\t' '$1=="G1001"{print $2">"$3}')
dir_t2=$(./railsys train list 2>/dev/null | awk -F'\t' '$1=="G1002"{print $2">"$3}')
dir_m1=$(./railsys train list --date "$tomorrow" 2>/dev/null | awk -F'\t' '$1=="G1001"{print $2">"$3}')
dir_m2=$(./railsys train list --date "$tomorrow" 2>/dev/null | awk -F'\t' '$1=="G1002"{print $2">"$3}')
[ -n "$dir_t1" ] && [ "$dir_t1" != "$dir_m1" ] \
  && ok "A/B日交替：G1001 次日改跑反向路线（$dir_t1 → $dir_m1）" \
  || bad "A/B日交替失败：G1001 今日 $dir_t1 次日 $dir_m1"
[ "$dir_t2" = "$dir_m1" ] && [ "$dir_t1" = "$dir_m2" ] \
  && ok "A/B日交替：同区间 G1001/G1002 两列列车交换方向" \
  || bad "A/B日交换方向失败：今日 $dir_t1 / $dir_t2，次日 $dir_m1 / $dir_m2"
./railsys train add --date "$yesterday" --id X1 --from 北京南 --to 上海虹桥 \
  --depart 09:00 --arrive 10:00 >/dev/null 2>&1
[ "$?" = "1" ] && ok "过去日期只读" || bad "过去日期可写"
rm -f "data/state/trains/$tomorrow.csv" "data/state/routes/$tomorrow.csv" \
      "data/state/seats/$tomorrow.csv" "data/state/bookings/$tomorrow.csv" \
      "data/state/passengers/$tomorrow.csv" \
      "data/state/trains/$yesterday.csv" "data/state/routes/$yesterday.csv" \
      "data/state/seats/$yesterday.csv" "data/state/bookings/$yesterday.csv" \
      "data/state/passengers/$yesterday.csv"

echo "== 7. Qt 界面（可选） =="
if command -v cmake >/dev/null 2>&1 && [ -f /usr/lib/x86_64-linux-gnu/cmake/Qt5Widgets/Qt5WidgetsConfig.cmake ]; then
  if make qt >/dev/null 2>&1 && [ -x ./build-qt/railsys-qt ]; then
    ok "Qt 界面构建成功"
    QT_QPA_PLATFORM=offscreen RAILSYS_QT_SMOKE=admin timeout 30 ./build-qt/railsys-qt >/dev/null 2>&1 \
      && ok "管理员窗口冒烟测试通过" || bad "管理员窗口启动失败"
    QT_QPA_PLATFORM=offscreen RAILSYS_QT_SMOKE=ticket timeout 30 ./build-qt/railsys-qt >/dev/null 2>&1 \
      && ok "购票窗口冒烟测试通过" || bad "购票窗口启动失败"
    QT_QPA_PLATFORM=offscreen RAILSYS_QT_SMOKE=ticket-date timeout 30 ./build-qt/railsys-qt >/dev/null 2>&1 \
      && ok "购票窗口日期切换冒烟测试通过" || bad "购票窗口日期切换失败"
    rm -f "data/state/trains/$tomorrow.csv" "data/state/routes/$tomorrow.csv" \
          "data/state/seats/$tomorrow.csv" "data/state/bookings/$tomorrow.csv" \
          "data/state/passengers/$tomorrow.csv"
  else
    bad "Qt 界面构建失败"
  fi
else
  echo "  SKIP  未安装 Qt5/CMake"
fi

echo
echo "result: PASS=$pass FAIL=$fail"
[ "$fail" = "0" ]
