#!/bin/bash
# 节点一验收脚本
cd "$(dirname "$0")" || exit 1
pass=0; fail=0
ok()  { echo "  PASS  $1"; pass=$((pass+1)); }
bad() { echo "  FAIL  $1"; fail=$((fail+1)); }

today=$(date +%F)
tomorrow=$(date -d "$today +1 day" +%F)
yesterday=$(date -d "$today -1 day" +%F)
old_date=$(date -d "$today -8 day" +%F)
edge_date=$(date -d "$today -7 day" +%F)

echo "== 0. 清理运行时状态 =="
rm -f data/state/groups/groups.csv
rm -f data/state/seats/*.csv data/state/trains/*.csv
mkdir -p data/state/groups data/state/seats data/state/trains
touch data/state/.gitkeep data/state/groups/.gitkeep       data/state/seats/.gitkeep data/state/trains/.gitkeep
echo "  已重置 data/state/，today=$today"

echo "== 1. 编译 =="
make clean >/dev/null 2>&1
if make 2>&1 | grep -qi "warning"; then bad "编译有警告"; else ok "编译零警告"; fi
[ -x ./railsys ] && ok "生成可执行文件 railsys" || { bad "没有生成 railsys"; exit 1; }
[ -f librailsys_core.a ] && ok "生成核心静态库 librailsys_core.a" || bad "缺少核心静态库"

echo "== 1b. 核心测试 =="
if test_output=$(make test 2>&1); then
  ok "make test 通过"
else
  bad "make test 失败"
  echo "$test_output" | tail -20
fi

echo "== 2. 帮助与版本 =="
./railsys --help >/dev/null 2>&1 && ok "--help 退出码 0" || bad "--help 退出码非 0"
./railsys --help 2>/dev/null | grep -q "分配当前选中"   && ok "--help 包含 TUI 选中座席说明"   || bad "--help 缺少 TUI 选中座席说明"
[ "$(./railsys --version 2>/dev/null)" = "2.0" ] && ok "--version 输出 2.0" || bad "--version 输出不对"
./railsys >/dev/null 2>&1 && ok "无参数打印帮助" || bad "无参数未正常退出"

echo "== 3. 车次：空日期与模板库 =="
n=$(./railsys train list 2>/dev/null | wc -l)
[ "$n" = "0" ] && ok "初始车次列表为空" || bad "初始车次是 $n 行，期望 0"
templates=$(tail -n +2 data/trains.csv | wc -l)
[ "$templates" = "40" ] && ok "车次模板库有 40 条" || bad "车次模板是 $templates 条，期望 40"
stations=$(tail -n +2 data/stations.csv | wc -l)
[ "$stations" = "83" ] && ok "站点库有 83 个浙江站点" || bad "站点数是 $stations，期望 83"
[ -f "data/state/trains/$today.csv" ] && ok "生成当天空车次文件" || bad "缺少当天车次文件"

echo "== 4. 车次：手动新增与删除（跨进程） =="
./railsys train add --id G9 --from 杭州东 --to 宁波 --depart 09:00 --arrive 10:00 >/dev/null 2>&1
n=$(./railsys train list 2>/dev/null | wc -l)
[ "$n" = "1" ] && ok "add 后变成 1 行（状态已持久化）" || bad "add 后是 $n 行，期望 1"
cols=$(./railsys train list 2>/dev/null | head -n 1 | awk -F'\t' '{print NF}')
[ "$cols" = "9" ] && ok "train list 输出 9 列" || bad "train list 输出 $cols 列，期望 9"
./railsys train del --id G9 >/dev/null 2>&1
n=$(./railsys train list 2>/dev/null | wc -l)
[ "$n" = "0" ] && ok "del 后恢复 0 行" || bad "del 后是 $n 行，期望 0"
./railsys train add --id G1 --from 杭州西 --to 湖州南浔 --depart 09:00 --arrive 09:31 >/dev/null 2>&1
m=$(./railsys train list --from 杭州西 2>/dev/null | wc -l)
[ "$m" -ge 1 ] && ok "按起点筛选有结果（$m 行）" || bad "按起点筛选无结果"

echo "== 5. 编组：自动 1号车、入栈与出栈 =="
./railsys group add --train G1 >/dev/null 2>&1
./railsys group add --train G1 >/dev/null 2>&1
g=$(./railsys group list --train G1 2>/dev/null)
echo "$g" | grep -q "1号车" && echo "$g" | grep -q "2号车" && ok "编组保留 1号车、2号车" || bad "编组内容缺失"
grep -q '^G1,1号车,second_seat$' data/state/groups/groups.csv && ok "1号车保存二等座类型" || bad "1号车类型未保存"
grep -q '^G1,2号车,second_seat$' data/state/groups/groups.csv && ok "2号车保存二等座类型" || bad "2号车类型未保存"
./railsys group del --train G1 --coach 2号车 >/dev/null 2>&1
g=$(./railsys group list --train G1 2>/dev/null)
if echo "$g" | grep -q "2号车"; then bad "2号车删除失败"; else ok "车厢 2号车已删除"; fi

echo "== 6. 座席：按车厢独立管理 =="
./railsys seat alloc --train G1 --coach 1号车 --count 3 >/dev/null 2>&1
s=$(./railsys seat list --train G1 --coach 1号车 2>/dev/null | wc -l)
[ "$s" = "3" ] && ok "1号车分配 3 个座席" || bad "1号车座席数是 $s，期望 3"
./railsys seat free --train G1 --coach 1号车 --id 1B >/dev/null 2>&1
s=$(./railsys seat list --train G1 --coach 1号车 2>/dev/null | wc -l)
[ "$s" = "2" ] && ok "1号车释放后剩 2 个" || bad "1号车释放后是 $s，期望 2"
./railsys seat alloc --train G1 --coach 1号车 --count 93 >/dev/null 2>&1
s=$(./railsys seat list --train G1 --coach 1号车 2>/dev/null | wc -l)
[ "$s" = "95" ] && ok "1号车用满 95 个座席" || bad "1号车满池后是 $s，期望 95"
[ -f "data/state/seats/$today.csv" ] && ok "生成当天座席状态文件" || bad "缺少当天座席状态文件"
grep -q '^G1,1号车,' "data/state/seats/$today.csv" && ok "座席状态包含车厢归属" || bad "座席状态缺少车厢归属"
line=$(./railsys train list 2>/dev/null | awk -F'\t' '$1=="G1" {print; exit}')
stats=$(echo "$line" | awk -F'\t' '{print $7":"$8":"$9}')
[ "$stats" = "95:95:0" ]   && ok "train list 总座/已占/空余正确"   || bad "train list 座位统计为 $stats，期望 95:95:0"
./railsys group del --train G1 --coach 1号车 >/dev/null 2>&1
g=$(./railsys group list --train G1 2>/dev/null)
[ -z "$g" ] && ok "删除最后一节车厢后编组移除" || bad "编组未被移除"

echo "== 6b. 日期窗口、只读与跨日隔离 =="
./railsys train add --date "$tomorrow" --id N9 --from 杭州西 --to 湖州   --depart 09:00 --arrive 10:00 >/dev/null 2>&1
n=$(./railsys train list --date "$tomorrow" 2>/dev/null | wc -l)
[ "$n" = "1" ] && ok "后 15 天窗口内可新增车次" || bad "明日车次是 $n，期望 1"
n=$(./railsys train list --date "$today" 2>/dev/null | wc -l)
[ "$n" = "1" ] && ok "修改明日车次不影响今天" || bad "今日车次是 $n，期望 1"
./railsys train add --date "$yesterday" --id P9 --from A --to B   --depart 09:00 --arrive 10:00 >/dev/null 2>&1
[ "$?" = "1" ] && ok "前 7 天车次只读" || bad "过去日期车次仍可修改"
./railsys train del --date "$tomorrow" --id N9 >/dev/null 2>&1

./railsys group add --train G1 >/dev/null 2>&1
./railsys train add --date "$tomorrow" --id G1 --from 杭州西 --to 湖州南浔 \
  --depart 09:00 --arrive 09:31 >/dev/null 2>&1
./railsys seat alloc --date "$today" --train G1 --coach 1号车 --count 2   >/dev/null 2>&1
./railsys seat alloc --date "$tomorrow" --train G1 --coach 1号车 --count 2   >/dev/null 2>&1
s=$(./railsys seat list --date "$tomorrow" --train G1 --coach 1号车 2>/dev/null | wc -l)
[ "$s" = "2" ] && ok "明日座席独立记录" || bad "明日座席数是 $s，期望 2"
s=$(./railsys seat list --date "$today" --train G1 --coach 1号车 2>/dev/null | wc -l)
[ "$s" = "2" ] && ok "今日座席不受明日影响" || bad "今日座席数是 $s，期望 2"
./railsys seat alloc --date "$yesterday" --train G1 --coach 1号车 --count 1   >/dev/null 2>&1
[ "$?" = "1" ] && ok "前 7 天座席只读" || bad "过去日期座席仍可修改"
./railsys group del --train G1 --coach 1号车 >/dev/null 2>&1
[ ! -s "data/state/seats/$tomorrow.csv" ]   && ok "删除车厢清理所有日期的座席" || bad "明日座席文件未清理"

cp data/trains.csv "data/state/trains/$old_date.csv"
cp data/trains.csv "data/state/trains/$edge_date.csv"
cp data/trains.csv "data/state/seats/$old_date.csv"
./railsys train list >/dev/null 2>&1
[ ! -f "data/state/trains/$old_date.csv" ]   && ok "清理 today-8 车次数据" || bad "today-8 车次未清理"
[ ! -f "data/state/seats/$old_date.csv" ]   && ok "清理 today-8 座席数据" || bad "today-8 座席未清理"
[ -f "data/state/trains/$edge_date.csv" ]   && ok "保留 today-7 边界数据" || bad "today-7 数据被误删"

echo "== 7. 内存检查（AddressSanitizer） =="
make asan >/dev/null 2>&1
BIN=./railsys
[ -x ./railsys_asan ] && BIN=./railsys_asan
rm -f data/state/groups/groups.csv
rm -f data/state/seats/*.csv data/state/trains/*.csv
mkdir -p data/state/groups data/state/seats data/state/trains
touch data/state/.gitkeep data/state/groups/.gitkeep \
      data/state/seats/.gitkeep data/state/trains/.gitkeep
out=$($BIN train add --id G1 --from 杭州西 --to 湖州南浔         --depart 09:00 --arrive 09:31 2>&1;       $BIN group add --train G1 2>&1;       $BIN group list --train G1 2>&1;       $BIN train list 2>&1;       $BIN seat alloc --train G1 --coach 1号车 --count 5 2>&1)
if echo "$out" | grep -qE "ERROR: (Address|Leak)Sanitizer|detected memory leaks"; then
  bad "ASan 报内存错误"; echo "$out" | grep -A3 "ERROR" | head -20
else
  ok "ASan 无内存泄漏/越界"
fi

echo
echo "== 结果：通过 $pass 项，失败 $fail 项 =="
[ "$fail" -eq 0 ] && echo "节点一验收通过" || echo "请先修失败项"