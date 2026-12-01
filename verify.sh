#!/bin/bash
# 节点一验收脚本
cd "$(dirname "$0")" || exit 1
pass=0; fail=0
ok()  { echo "  PASS  $1"; pass=$((pass+1)); }
bad() { echo "  FAIL  $1"; fail=$((fail+1)); }

echo "== 0. 清理运行时状态 =="
rm -f data/state/groups/groups.csv data/state/seats/seats.csv
mkdir -p data/state/groups data/state/seats
touch data/state/.gitkeep data/state/groups/.gitkeep data/state/seats/.gitkeep
echo "  已重置 data/state/"

echo "== 1. 编译 =="
make clean >/dev/null 2>&1
if make 2>&1 | grep -qi "warning"; then bad "编译有警告"; else ok "编译零警告"; fi
[ -x ./railsys ] && ok "生成可执行文件 railsys" || { bad "没有生成 railsys"; exit 1; }

echo "== 2. 帮助与版本 =="
./railsys --help >/dev/null 2>&1 && ok "--help 退出码 0" || bad "--help 退出码非 0"
[ "$(./railsys --version 2>/dev/null)" = "2.0" ] && ok "--version 输出 2.0" || bad "--version 输出不对"
./railsys >/dev/null 2>&1 && ok "无参数打印帮助" || bad "无参数未正常退出"

echo "== 3. 车次：装载与筛选 =="
n=$(./railsys train list 2>/dev/null | wc -l)
[ "$n" = "9" ] && ok "train list 输出 9 行" || bad "train list 输出 $n 行，期望 9"
m=$(./railsys train list --from 北京南 2>/dev/null | wc -l)
[ "$m" -ge 1 ] && ok "按起点筛选有结果（$m 行）" || bad "按起点筛选无结果"

echo "== 4. 车次：新增与删除（跨进程） =="
./railsys train add --id G9 --from 天津 --to 北京 --depart 09:00 --arrive 10:00 --seats 800 >/dev/null 2>&1
n=$(./railsys train list 2>/dev/null | wc -l)
[ "$n" = "10" ] && ok "add 后变成 10 行（状态已持久化）" || bad "add 后是 $n 行，期望 10"
./railsys train del --id G9 >/dev/null 2>&1
n=$(./railsys train list 2>/dev/null | wc -l)
[ "$n" = "9" ] && ok "del 后恢复 9 行" || bad "del 后是 $n 行，期望 9"

echo "== 5. 编组：自动 C1、追加与删除 =="
./railsys group add --train G1 --seats 40 >/dev/null 2>&1
./railsys group add --train G1 --coach C2 --seats 20 >/dev/null 2>&1
g=$(./railsys group list --train G1 2>/dev/null)
echo "$g" | grep -q "C1" && echo "$g" | grep -q "C2" && ok "编组保留 C1、C2" || bad "编组内容缺失"
grep -q '^G1,C1,40$' data/state/groups/groups.csv && ok "C1 保存 40 个座席" || bad "C1 座位数未保存"
grep -q '^G1,C2,20$' data/state/groups/groups.csv && ok "C2 保存 20 个座席" || bad "C2 座位数未保存"
./railsys group del --train G1 --coach C2 >/dev/null 2>&1
g=$(./railsys group list --train G1 2>/dev/null)
if echo "$g" | grep -q "C2"; then bad "C2 删除失败"; else ok "车厢 C2 已删除"; fi

echo "== 6. 座席：按车厢独立管理 =="
./railsys seat alloc --train G1 --coach C1 --count 3 >/dev/null 2>&1
s=$(./railsys seat list --train G1 --coach C1 2>/dev/null | wc -l)
[ "$s" = "3" ] && ok "C1 分配 3 个座席" || bad "C1 座席数是 $s，期望 3"
./railsys seat free --train G1 --coach C1 --id S02 >/dev/null 2>&1
s=$(./railsys seat list --train G1 --coach C1 2>/dev/null | wc -l)
[ "$s" = "2" ] && ok "C1 释放后剩 2 个" || bad "C1 释放后是 $s，期望 2"
./railsys seat alloc --train G1 --coach C1 --count 38 >/dev/null 2>&1
s=$(./railsys seat list --train G1 --coach C1 2>/dev/null | wc -l)
[ "$s" = "40" ] && ok "C1 用满 40 个座席" || bad "C1 满池后是 $s，期望 40"
[ -f data/state/seats/seats.csv ] && ok "生成 data/state/seats/seats.csv" || bad "缺少座席状态文件"
grep -q '^G1,C1,' data/state/seats/seats.csv && ok "座席状态包含车厢归属" || bad "座席状态缺少车厢归属"
./railsys group del --train G1 --coach C1 >/dev/null 2>&1
g=$(./railsys group list --train G1 2>/dev/null)
[ -z "$g" ] && ok "删除最后一节车厢后编组移除" || bad "编组未被移除"

echo "== 7. 内存检查（AddressSanitizer） =="
make asan >/dev/null 2>&1
BIN=./railsys
[ -x ./railsys_asan ] && BIN=./railsys_asan
rm -f data/state/groups/groups.csv data/state/seats/seats.csv
mkdir -p data/state/groups data/state/seats
touch data/state/.gitkeep data/state/groups/.gitkeep data/state/seats/.gitkeep
out=$($BIN group add --train G1 --seats 30 2>&1; \
      $BIN group list --train G1 2>&1; \
      $BIN train list 2>&1; \
      $BIN seat alloc --train G1 --coach C1 --count 5 2>&1)
if echo "$out" | grep -qE "ERROR: (Address|Leak)Sanitizer|detected memory leaks"; then
  bad "ASan 报内存错误"; echo "$out" | grep -A3 "ERROR" | head -20
else
  ok "ASan 无内存泄漏/越界"
fi

echo
echo "== 结果：通过 $pass 项，失败 $fail 项 =="
[ "$fail" -eq 0 ] && echo "节点一验收通过" || echo "请先修失败项"