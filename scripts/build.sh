#!/usr/bin/env bash
# Сборка libarkweb_engine.so. Выполняется В КОНТЕЙНЕРЕ oneir-wpe
# (запуск — ./build.sh снаружи). Пишет только в build/.
#
#   1. glue «webcore»: исходники из дерева + порождённые translator.py
#   2. заглушки интерфейсов из заголовков дерева (tools/gen_stubs.py)
#   3. cmake + ninja цепочкой oneir-wpe (clang 18, libc++ 18)

set -euo pipefail

say()  { printf '\033[1;36m==> %s\033[0m\n' "$*"; }
die()  { printf '\033[1;31mОШИБКА: %s\033[0m\n' "$*" >&2; exit 1; }

: "${ARKWEB:?}" "${WPE:?}" "${TREE:?}"
B=$ARKWEB/build
GEN=$B/gen
LOGS=$B/logs
IFACE=$TREE/base/web/webview/ohos_interface
CLANG_FORMAT=$TREE/prebuilts/clang/ohos/linux-x86_64/llvm/bin/clang-format
TOOLCHAIN=$WPE/build/toolchain/ohos.toolchain.cmake
CXX18=$WPE/stage/libcxx18
JOBS=${JOBS:-$(nproc)}

[ -d "$IFACE/ohos_glue" ] || die "нет $IFACE/ohos_glue"
[ -x "$CLANG_FORMAT" ]    || die "нет $CLANG_FORMAT (prebuilts дерева)"
[ -f "$TOOLCHAIN" ]       || die "нет $TOOLCHAIN — в oneir-wpe: ./wpe.sh toolchain"
[ -f "$CXX18/lib/libc++.a" ] || die "нет $CXX18/lib/libc++.a — в oneir-wpe: ./wpe.sh libcxx"
mkdir -p "$GEN" "$LOGS" "$B/out"

# --- 1. glue «webcore» ------------------------------------------------------
# Как prepare.sh develop из дерева, только половина webcore и только ohos_nweb.
# Заново — если нет метки, задан FRESH или в дереве что-то новее метки.
STAMP=$GEN/glue.stamp
if [ -n "${FRESH:-}" ] || [ ! -f "$STAMP" ] || \
   [ -n "$(find "$IFACE/include/ohos_nweb" "$IFACE/ohos_glue" -newer "$STAMP" -print -quit)" ]; then
    say "glue webcore из $IFACE"
    S=$IFACE/ohos_glue
    G=$GEN/glue
    rm -rf "$G" "$GEN/nweb_root"
    mkdir -p "$G/ohos_nweb" "$GEN/nweb_root/include"
    cp -r "$S/base" "$S/scripts" "$G/"
    cp -r "$S/ohos_nweb/include"        "$G/ohos_nweb/include"
    cp -r "$S/ohos_nweb/bridge/webcore" "$G/ohos_nweb/bridge"
    cp -r "$S/ohos_nweb/cpptoc/webcore" "$G/ohos_nweb/cpptoc"
    cp -r "$S/ohos_nweb/ctocpp/webcore" "$G/ohos_nweb/ctocpp"
    cp "$IFACE"/include/ohos_nweb/*.h "$GEN/nweb_root/include/"
    chmod -R u+w "$G" "$GEN/nweb_root"
    # Разборщик translator.py ждёт «Тип *имя» — заголовки сперва приводятся
    # к такому виду (так же делает prepare.sh).
    find "$G/ohos_nweb/include" -name '*.h' -exec "$CLANG_FORMAT" -style="{PointerAlignment: Right}" -i {} +
    if ! (cd "$G" && python3 scripts/translator.py webcore ohos_nweb) > "$LOGS/glue.log" 2>&1; then
        tail -20 "$LOGS/glue.log"
        die "translator.py не прошёл, журнал: build/logs/glue.log"
    fi
    tail -1 "$LOGS/glue.log"
    touch "$STAMP"
fi

# --- 2. заглушки --------------------------------------------------------------
# Файл заменяется, только если изменился, — иначе ninja пересобирал бы всё.
mkdir -p "$GEN/stubs"
python3 "$ARKWEB/tools/gen_stubs.py" "$GEN/nweb_root/include" "$GEN/stubs/nweb_stubs.h.new" \
    NWebEngine:nweb_engine.h \
    NWeb:nweb.h \
    NWebPreference:nweb_preference.h
if cmp -s "$GEN/stubs/nweb_stubs.h.new" "$GEN/stubs/nweb_stubs.h"; then
    rm "$GEN/stubs/nweb_stubs.h.new"
else
    mv "$GEN/stubs/nweb_stubs.h.new" "$GEN/stubs/nweb_stubs.h"
fi

# --- 3. сборка ----------------------------------------------------------------
say "cmake"
# CMAKE_CXX_STANDARD_LIBRARIES пустой: описание цепочки добавляет libc++
# 18 как общую библиотеку, а сюда она входит статически (см. CMakeLists.txt).
if ! cmake -S "$ARKWEB" -B "$B/obj" -G Ninja \
        -DCMAKE_TOOLCHAIN_FILE="$TOOLCHAIN" \
        -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_CXX_STANDARD_LIBRARIES= \
        -DGEN="$GEN" -DCXX18="$CXX18" > "$LOGS/cmake.log" 2>&1; then
    tail -30 "$LOGS/cmake.log"
    die "cmake не прошёл, журнал: build/logs/cmake.log"
fi

say "ninja (-j$JOBS)"
set +e
ninja -C "$B/obj" -j"$JOBS" 2>&1 | tee "$LOGS/ninja.log" | grep -E "FAILED|error:|^\[[0-9]+/[0-9]+\] Linking"
rc=${PIPESTATUS[0]}
set -e
[ "$rc" -eq 0 ] || die "сборка не прошла, журнал: build/logs/ninja.log"

llvm-strip -o "$B/out/libarkweb_engine.so" "$B/obj/libarkweb_engine.so"
llvm-strip -o "$B/out/arkweb_probe" "$B/obj/arkweb_probe"
mkdir -p "$B/out/probe"
llvm-strip -o "$B/out/probe/libarkweb_core_loader_glue.z.so" "$B/obj/libarkweb_core_loader_glue.z.so"

say "готово"
ls -l "$B/out"
echo "внешние зависимости libarkweb_engine.so:"
llvm-readelf -d "$B/out/libarkweb_engine.so" | grep NEEDED || true
echo "точки входа glue:"
llvm-nm -D --defined-only "$B/out/libarkweb_engine.so" | grep -E ' T ark_web_' || true
