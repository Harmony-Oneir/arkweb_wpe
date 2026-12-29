#!/usr/bin/env python3
"""Заглушки для интерфейсов движка ArkWeb.

Читает заголовки base/web/webview/ohos_interface/include/ohos_nweb и для
каждого класса из списка пишет класс <Имя>Stub, в котором все чисто
виртуальные методы (= 0) реализованы: пишут в журнал своё имя (один раз)
и возвращают значение по умолчанию.

Наши настоящие классы наследуются от заглушек и переопределяют только то,
что сделано. Заглушки порождаются при каждой сборке из заголовков дерева,
поэтому изменения интерфейса в дереве не ломают сборку: новый метод сам
появится заглушкой.

    gen_stubs.py <каталог заголовков> <выходной .h> Класс:файл.h ...
"""

import re
import sys


def strip_comments(text):
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    text = re.sub(r"//[^\n]*", " ", text)
    return text


def class_bodies(text):
    """Возвращает {имя класса: тело} для классов верхнего уровня пространства имён."""
    out = {}
    for m in re.finditer(r"\b(class|struct)\s+(?:OHOS_NWEB_EXPORT\s+)?(\w+)\s*(?::[^{;]*)?\{", text):
        name = m.group(2)
        start = m.end()
        depth = 1
        i = start
        while depth and i < len(text):
            if text[i] == "{":
                depth += 1
            elif text[i] == "}":
                depth -= 1
            i += 1
        out.setdefault(name, text[start:i - 1])
    return out


def statements(body):
    """Объявления уровня класса; тела функций и вложенные типы пропускаются."""
    stmt = []
    depth = 0
    for ch in body:
        if depth == 0:
            if ch == ";":
                yield "".join(stmt).strip()
                stmt = []
            elif ch == "{":
                depth = 1
                stmt = []
            else:
                stmt.append(ch)
        else:
            if ch == "{":
                depth += 1
            elif ch == "}":
                depth -= 1
    # хвост без ';' не нужен


def split_name(decl):
    """('тип возврата', 'имя') — по первой '(' вне угловых скобок."""
    angle = 0
    for i, ch in enumerate(decl):
        if ch == "<":
            angle += 1
        elif ch == ">":
            angle -= 1
        elif ch == "(" and angle == 0:
            m = re.search(r"(~?\w+)\s*$", decl[:i])
            if not m:
                return None
            return decl[:m.start()].strip(), m.group(1)
    return None


def pure_methods(body):
    for st in statements(body):
        st = re.sub(r"^(public|protected|private)\s*:\s*", "", st)
        st = " ".join(st.split())
        if not st.startswith("virtual ") or not re.search(r"=\s*0$", st):
            continue
        decl = re.sub(r"\s*=\s*0$", "", st[len("virtual "):])
        parts = split_name(decl)
        if not parts:
            raise SystemExit("не разобрал: " + st)
        ret, name = parts
        yield decl, ret, name


def method_body(cls, ret, name):
    log = f'ARKWEB_STUB("{cls}::{name}");'
    if ret == "void":
        return f"{{ {log} }}"
    if ret.endswith("&"):
        base = ret[:-1].strip()
        if base.startswith("const "):
            base = base[len("const "):]
        return f"{{ {log} static {base} v{{}}; return v; }}"
    return f"{{ {log} return {{}}; }}"


def main():
    if len(sys.argv) < 4:
        raise SystemExit(__doc__)
    inc_dir, out_path, specs = sys.argv[1], sys.argv[2], sys.argv[3:]

    headers = []
    parts = []
    total = 0
    for spec in specs:
        cls, header = spec.split(":")
        headers.append(header)
        text = strip_comments(open(f"{inc_dir}/{header}", encoding="utf-8").read())
        bodies = class_bodies(text)
        if cls not in bodies:
            raise SystemExit(f"нет класса {cls} в {header}")
        methods = list(pure_methods(bodies[cls]))
        total += len(methods)
        lines = [f"// {cls}: {len(methods)} обязательных методов ({header})",
                 f"class {cls}Stub : public {cls} {{", "public:"]
        for decl, ret, name in methods:
            lines.append(f"    {decl} override {method_body(cls, ret, name)}")
        lines.append("};")
        parts.append("\n".join(lines))

    out = ["// Порождено tools/gen_stubs.py — не править.", "#pragma once", ""]
    out += [f'#include "include/{h}"' for h in headers]
    out += ['#include "stub_log.h"', "", "namespace OHOS::NWeb {", ""]
    out += ["\n\n".join(parts), "", "} // namespace OHOS::NWeb", ""]
    with open(out_path, "w", encoding="utf-8") as f:
        f.write("\n".join(out))
    print(f"заглушки: {len(specs)} классов, {total} методов -> {out_path}")


if __name__ == "__main__":
    main()
