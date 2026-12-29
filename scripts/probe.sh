#!/usr/bin/env bash
# Проверка на стенде. Выполняется СНАРУЖИ контейнера: ./build.sh probe
#
# Кладёт libarkweb_engine.so и arkweb_probe во временный каталог на
# стенде, запускает и показывает журнал движка. В /system ничего не пишет.

set -euo pipefail
HERE=$(cd "$(dirname "$0")/.." && pwd)
WPE=${WPE:-/mnt/ohos/oneir-wpe}
. "$WPE/config.sh"

die() { printf '\033[1;31mОШИБКА: %s\033[0m\n' "$*" >&2; exit 1; }
say() { printf '\033[1;36m==> %s\033[0m\n' "$*"; }

OUT=$HERE/build/out
[ -f "$OUT/libarkweb_engine.so" ] || die "нет build/out/libarkweb_engine.so — сначала ./build.sh"

# hdc из дерева и его библиотеки — как в oneir-wpe (пути от TREE).
case "$HDC" in /*) ;; */*) HDC=$TREE/$HDC ;; esac
command -v "$HDC" >/dev/null || die "нет hdc: $HDC"
HDC_LIBS=""
IFS=: read -r -a _libs <<< "${LIBS:-}"
for l in ${_libs[@]+"${_libs[@]}"}; do
    [ -n "$l" ] || continue
    case "$l" in /*) ;; *) l=$TREE/$l ;; esac
    HDC_LIBS=${HDC_LIBS:+$HDC_LIBS:}$l
done
h() { LD_LIBRARY_PATH=${HDC_LIBS}${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH} "$HDC" -t "$HDC_TARGET" "$@"; }

D=/data/local/tmp/arkweb-probe
say "стенд $HDC_TARGET"
h shell "rm -rf $D; mkdir -p $D" >/dev/null
h file send "$OUT/libarkweb_engine.so" "$D/libarkweb_engine.so" >/dev/null
h file send "$OUT/arkweb_probe" "$D/arkweb_probe" >/dev/null
# пустышка вместо системной glue «webview» (tools/fake_loader_glue.c)
h file send "$OUT/probe/libarkweb_core_loader_glue.z.so" "$D/libarkweb_core_loader_glue.z.so" >/dev/null
h shell "chmod 755 $D/arkweb_probe"

say "arkweb_probe"
h shell "LD_LIBRARY_PATH=$D $D/arkweb_probe $D/libarkweb_engine.so"

say "журнал движка (hilog, ArkWebWPE)"
h shell "hilog -x | grep ArkWebWPE | tail -40" || echo "(пусто)"

h shell "rm -rf $D" >/dev/null
