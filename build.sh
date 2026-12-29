#!/usr/bin/env bash
# Точка входа. Запускается на Linux-машине сборки.
#
#   ./build.sh          собрать build/out/libarkweb_engine.so
#   ./build.sh probe    проверить на стенде: загрузка и вызовы через glue
#   ./build.sh shell    оболочка в контейнере сборки
#
# Сборка идёт в docker-образе и цепочкой из oneir-wpe (WPE=…, по
# умолчанию /mnt/ohos/oneir-wpe). Оттуда же берутся NDK, TREE и стенд
# (config.sh). Переменные: FRESH=1 — заново породить glue; JOBS=N.

set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
WPE=${WPE:-/mnt/ohos/oneir-wpe}

die() { printf '\033[1;31mОШИБКА: %s\033[0m\n' "$*" >&2; exit 1; }

[ -f "$WPE/config.sh" ] || die "нет oneir-wpe: $WPE (задайте WPE=...)"
. "$WPE/config.sh"

run() {
    command -v docker >/dev/null || die "нет docker"
    docker image inspect "$IMAGE" >/dev/null 2>&1 || die "нет образа $IMAGE — в oneir-wpe: ./wpe.sh image"
    mkdir -p "$HERE/build"
    # Всё — только для чтения, кроме build/ этого репозитория.
    local mounts=(-v "$WPE:$WPE:ro" -v "$NDK:$NDK:ro" -v "$TREE:$TREE:ro"
                  -v "$HERE:$HERE:ro" -v "$HERE/build:$HERE/build")
    local tty=()
    [ -t 0 ] && [ -t 1 ] && tty=(-it)
    docker run --rm ${tty[@]+"${tty[@]}"} "${mounts[@]}" \
        --user "$(id -u):$(id -g)" -e HOME=/tmp \
        -e ARKWEB="$HERE" -e WPE="$WPE" -e TREE="$TREE" -e NDK="$NDK" \
        -e FRESH -e JOBS \
        -w "$HERE" "$IMAGE" "$@"
}

case "${1:-build}" in
    build) run bash scripts/build.sh ;;
    probe) bash "$HERE/scripts/probe.sh" ;;
    shell) run bash ;;
    *)     sed -n '2,11p' "$0"; exit 1 ;;
esac
