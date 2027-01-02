#!/usr/bin/env python3
"""Generate a C table for the Notes editor test fixture."""
import argparse
from pathlib import Path

FILES = (
    ("editor.html", "text/html; charset=utf-8"),
    ("editor_style.css", "text/css; charset=utf-8"),
    ("rich_editor.js", "application/javascript; charset=utf-8"),
    ("cake.png", "image/png"),
    ("shuxue.png", "image/png"),
    ("icon/picture_white.png", "image/png"),
    ("icon/styles.png", "image/png"),
    ("icon/todo1.png", "image/png"),
)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--root", required=True, type=Path)
    parser.add_argument("--output", required=True, type=Path)
    args = parser.parse_args()
    lines = ["/* Generated from Notes rawfile resources. */", "#pragma once",
             "typedef struct { const char *name; const char *mime; const unsigned char *data; size_t size; } NotesRawFile;"]
    for index, (name, _) in enumerate(FILES):
        data = (args.root / name).read_bytes()
        lines.append("static const unsigned char notes_data_%d[] = {" % index)
        for offset in range(0, len(data), 16):
            lines.append("    " + ",".join("0x%02x" % b for b in data[offset:offset + 16]) + ",")
        if not data:
            lines.append("    0,")
        lines.append("};")
    lines.append("static const NotesRawFile notes_rawfiles[] = {")
    for index, (name, mime) in enumerate(FILES):
        size = (args.root / name).stat().st_size
        lines.append('    {"%s", "%s", notes_data_%d, %d},' % (name, mime, index, size))
    lines.append("};")
    args.output.parent.mkdir(parents=True, exist_ok=True)
    args.output.write_text("\n".join(lines) + "\n", encoding="utf-8")


if __name__ == "__main__":
    main()
