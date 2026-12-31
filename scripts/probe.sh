#!/usr/bin/env bash
# Проверка libarkweb_engine.so на стенде без приложения.
# Запускается на машине сборки, откуда виден стенд:
#   oneir/arkweb_wpe/scripts/probe.sh
#
# Берёт собранное деревом (группа //oneir/arkweb_wpe:arkweb_wpe), кладёт
# во временный каталог на стенде, запускает arkweb_probe и показывает
# журнал движка. В /system ничего не пишет.
#
# Нужна системная сторона ArkWeb на стенде: glue «webcore» загружает
# libarkweb_core_loader_glue.z.so и без неё падает (CHECK).
#
# hdc и адрес стенда — из oneir-wpe/config.sh (WPE=…, по умолчанию
# /mnt/ohos/oneir-wpe); дерево — TREE=…, по умолчанию /mnt/ohos/OpenHarmont7.

set -euo pipefail
WPE=${WPE:-/mnt/ohos/oneir-wpe}
. "$WPE/config.sh"

die() { printf '\033[1;31mОШИБКА: %s\033[0m\n' "$*" >&2; exit 1; }
say() { printf '\033[1;36m==> %s\033[0m\n' "$*"; }

OUT=$TREE/out/oneir/oneir/arkweb_wpe
[ -f "$OUT/libarkweb_engine.so" ] || die "нет $OUT/libarkweb_engine.so — соберите группу //oneir/arkweb_wpe:arkweb_wpe"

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
h shell "chmod 755 $D/arkweb_probe"

say "arkweb_probe"
h shell "$D/arkweb_probe $D/libarkweb_engine.so"

say "журнал движка (hilog, ArkWebWPE)"
h shell "hilog -x | grep ArkWebWPE | tail -40" || echo "(пусто)"

h shell "rm -rf $D" >/dev/null
