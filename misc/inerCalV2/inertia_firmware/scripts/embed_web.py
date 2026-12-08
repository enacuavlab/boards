"""Deterministically gzip local web assets into flash; no filesystem upload needed."""
from pathlib import Path
import gzip


def embed(root):
    lines = [
        "#pragma once",
        "#include <Arduino.h>",
        "struct WebAsset { const char *path; const char *mime; "
        "const uint8_t *data; size_t size; };",
    ]
    assets = []
    mimes = {
        ".html": "text/html; charset=utf-8",
        ".css": "text/css",
        ".js": "text/javascript",
        ".svg": "image/svg+xml",
    }
    for i, path in enumerate(sorted((root / "web").iterdir())):
        if path.suffix not in mimes:
            continue
        data = gzip.compress(path.read_bytes(), compresslevel=9, mtime=0)
        lines.append(f'const uint8_t web_{i}[] PROGMEM = {{{",".join(map(str, data))}}};')
        assets.append(
            f'{{"/{path.name}","{mimes[path.suffix]}",web_{i},sizeof(web_{i})}}'
        )
    lines.append("const WebAsset webAssets[] = {" + ",".join(assets) + "};")
    output = root / "include" / "web_assets.h"
    content = "\n".join(lines) + "\n"
    if not output.exists() or output.read_text() != content:
        output.write_text(content)


try:
    Import("env")  # SCons / PlatformIO injects Import and env.
    project_root = Path(env.subst("$PROJECT_DIR"))
except NameError:
    project_root = Path(__file__).resolve().parent.parent
embed(project_root)
