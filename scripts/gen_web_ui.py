#!/usr/bin/env python3
"""Generate src/web_ui.h (C string) from src/web_ui.html."""
import os
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
src = os.path.join(root, "src", "web_ui.html")
dst = os.path.join(root, "src", "web_ui.h")
html = open(src, encoding="utf-8").read()
lines = html.split("\n")
out = ["/* Auto-generated from web_ui.html by scripts/gen_web_ui.py; do not edit. */",
       "#ifndef WEB_UI_H", "#define WEB_UI_H", "",
       "static const char s_index_html[] ="]
for i, line in enumerate(lines):
    esc = line.replace("\\", "\\\\").replace('"', '\\"')
    out.append('"' + esc + ("\\n" if i < len(lines) - 1 else "") + '"')
out += [";", "", "#endif /* WEB_UI_H */", ""]
open(dst, "w", encoding="utf-8", newline="\n").write("\n".join(out))
print(f"generated {dst} ({len(html.encode('utf-8'))} bytes HTML)")
