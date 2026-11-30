# PlatformIO pre-build script: gzip web/index.html into src/web_index.h
# Also runnable by hand: python scripts/embed_web.py
import gzip
import os

try:
    Import("env")  # noqa: F821  (provided by PlatformIO)
    ROOT = env["PROJECT_DIR"]  # noqa: F821
except Exception:
    ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))

SRC = os.path.join(ROOT, "web", "index.html")
DST = os.path.join(ROOT, "src", "web_index.h")


def build():
    with open(SRC, "rb") as f:
        raw = f.read()
    gz = gzip.compress(raw, compresslevel=9, mtime=0)
    lines = []
    for i in range(0, len(gz), 20):
        lines.append("  " + ", ".join("0x%02x" % b for b in gz[i:i + 20]) + ",")
    out = (
        "// Generated from web/index.html by scripts/embed_web.py - do not edit\n"
        "#pragma once\n#include <stdint.h>\n#include <stddef.h>\n\n"
        "static const uint8_t INDEX_HTML_GZ[] = {\n" + "\n".join(lines) + "\n};\n"
        "static const size_t INDEX_HTML_GZ_LEN = %d;\n" % len(gz)
    )
    old = None
    if os.path.exists(DST):
        with open(DST, "r") as f:
            old = f.read()
    if old != out:
        with open(DST, "w") as f:
            f.write(out)
        print("embed_web: %s -> %s (%d -> %d bytes gz)" % (SRC, DST, len(raw), len(gz)))


build()
