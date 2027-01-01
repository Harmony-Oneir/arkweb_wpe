#!/usr/bin/env python3
"""Порождение исходников для BUILD.gn (вызывается через exec_script при gn gen).

1. glue «webcore»: копия base/web/webview/ohos_interface/ohos_glue дерева +
   cpptoc/ctocpp/capi, которые пишет translator.py (как prepare.sh develop
   у Huawei, только половина webcore и только ohos_nweb);
2. заголовки интерфейсов ohos_nweb/*.h — в <out>/nweb_root/include;
3. заглушки интерфейсов — <out>/stubs/nweb_stubs.h (tools/gen_stubs.py).

Файл переписывается, только если изменился, — иначе ninja пересобирал бы
всё после каждого gn gen. Печатает на stdout пути .cpp glue (по одному в
строке) — их BUILD.gn берёт в sources. Всё остальное — в <out>/gen_glue.log.

    gen_glue.py --iface <ohos_interface> --clang-format <clang-format>
                --out <каталог> --stubs Класс:файл.h ...
"""

import argparse
import filecmp
import os
import shutil
import subprocess
import sys
import tempfile

HERE = os.path.dirname(os.path.abspath(__file__))


def sync_tree(src, dst):
    """Делает dst копией src; неизменённые файлы не трогает."""
    for root, dirs, files in os.walk(src):
        rel = os.path.relpath(root, src)
        out_dir = os.path.normpath(os.path.join(dst, rel))
        os.makedirs(out_dir, exist_ok=True)
        for name in files:
            s = os.path.join(root, name)
            d = os.path.join(out_dir, name)
            if not os.path.exists(d) or not filecmp.cmp(s, d, shallow=False):
                shutil.copyfile(s, d)
    # лишнее в dst — убрать
    for root, dirs, files in os.walk(dst, topdown=False):
        rel = os.path.relpath(root, dst)
        src_dir = os.path.normpath(os.path.join(src, rel))
        for name in files:
            if not os.path.exists(os.path.join(src_dir, name)):
                os.remove(os.path.join(root, name))
        if not os.path.isdir(src_dir):
            shutil.rmtree(root, ignore_errors=True)


def copy_dir(src, dst):
    shutil.copytree(src, dst)
    for root, dirs, files in os.walk(dst):
        for name in files:
            os.chmod(os.path.join(root, name), 0o644)


def main():
    p = argparse.ArgumentParser()
    p.add_argument("--iface", required=True)
    p.add_argument("--clang-format", required=True)
    p.add_argument("--out", required=True)
    p.add_argument("--stubs", nargs="+", required=True)
    a = p.parse_args()

    iface = os.path.abspath(a.iface)
    out = os.path.abspath(a.out)
    src = os.path.join(iface, "ohos_glue")
    os.makedirs(out, exist_ok=True)
    log = open(os.path.join(out, "gen_glue.log"), "w", encoding="utf-8")

    with tempfile.TemporaryDirectory(dir=out) as tmp:
        g = os.path.join(tmp, "glue")
        os.makedirs(os.path.join(g, "ohos_nweb"))
        copy_dir(os.path.join(src, "base"), os.path.join(g, "base"))
        copy_dir(os.path.join(src, "scripts"), os.path.join(g, "scripts"))
        for part, dst in (("include", "include"), ("bridge/webcore", "bridge"),
                          ("cpptoc/webcore", "cpptoc"), ("ctocpp/webcore", "ctocpp")):
            copy_dir(os.path.join(src, "ohos_nweb", part), os.path.join(g, "ohos_nweb", dst))

        # Разборщик translator.py ждёт «Тип *имя» — заголовки сперва приводятся
        # к такому виду (так же делает prepare.sh).
        inc = os.path.join(g, "ohos_nweb", "include")
        headers = [os.path.join(inc, f) for f in sorted(os.listdir(inc)) if f.endswith(".h")]
        subprocess.run([a.clang_format, "-style={PointerAlignment: Right}", "-i"] + headers,
                       check=True, stdout=log, stderr=log)
        r = subprocess.run([sys.executable, "scripts/translator.py", "webcore", "ohos_nweb"],
                           cwd=g, stdout=log, stderr=log)
        if r.returncode != 0:
            log.close()
            sys.stderr.write("translator.py не прошёл, журнал: %s\n" % os.path.join(out, "gen_glue.log"))
            sys.exit(1)

        n = os.path.join(tmp, "nweb_root", "include")
        os.makedirs(n)
        nweb_src = os.path.join(iface, "include", "ohos_nweb")
        for f in os.listdir(nweb_src):
            if f.endswith(".h"):
                shutil.copyfile(os.path.join(nweb_src, f), os.path.join(n, f))

        s = os.path.join(tmp, "stubs")
        os.makedirs(s)
        subprocess.run([sys.executable, os.path.join(HERE, "gen_stubs.py"), n,
                        os.path.join(s, "nweb_stubs.h")] + a.stubs,
                       check=True, stdout=log, stderr=log)

        for name in ("glue", "nweb_root", "stubs"):
            sync_tree(os.path.join(tmp, name), os.path.join(out, name))

    log.close()
    glue_dir = os.path.join(out, "glue")
    all_glue_path = os.path.join(out, "all_glue.cpp")
    
    cpp_files = []
    for part in ("base", "ohos_nweb"):
        part_dir = os.path.join(glue_dir, part)
        if os.path.exists(part_dir):
            for root, dirs, files in sorted(os.walk(part_dir)):
                for f in sorted(files):
                    if f.endswith(".cpp"):
                        full_path = os.path.join(root, f)
                        # Относительный путь от glue_dir для корректного #include
                        rel_path = os.path.relpath(full_path, glue_dir)
                        cpp_files.append(rel_path)
    
    # Генерируем единый файл, который включает все .cpp
    with open(all_glue_path, "w", encoding="utf-8") as f:
        f.write("// Автогенерированный файл. Не редактировать вручную.\n")
        f.write("// Включает все сгенерированные glue-файлы для ускорения сборки.\n\n")
        for rel_path in cpp_files:
            # Преобразуем разделители путей в прямые слеши для C++
            include_path = rel_path.replace(os.sep, "/")
            f.write(f'#include "{include_path}"\n')

if __name__ == "__main__":
    main()
