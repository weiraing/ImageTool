#!/usr/bin/env python3
"""找出「include 了但文件里从没用过」的 Qt 头。

判据：`#include <QFileDialog>` → 文件正文里必须出现 `QFileDialog`。
只处理 Qt 头（类名 == 头名，机械可判），项目内头（"..."）跳过 —— 符号在 namespace 里，
按名字匹配会误报。

⚠️ 只是**提示**，不是结论：某些头是为了拿到间接依赖（如 QVariant 的隐式转换）而引入的，
删之前务必重新编译验证。
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent / "src"
QT_INCLUDE = re.compile(r'^\s*#include\s+<(Q[A-Za-z0-9_]+)>\s*$', re.M)


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    text = re.sub(r"//[^\n]*", " ", text)
    return text


def main() -> int:
    total = 0
    unused = 0
    for path in sorted(ROOT.rglob("*")):
        if path.suffix not in (".cpp", ".h"):
            continue
        raw = path.read_text(encoding="utf-8", errors="replace")
        body = strip_comments(raw)
        body_without_includes = QT_INCLUDE.sub("", body)
        hits = []
        for m in QT_INCLUDE.finditer(raw):
            name = m.group(1)
            total += 1
            if not re.search(r"\b" + re.escape(name) + r"\b", body_without_includes):
                hits.append(name)
        if hits:
            unused += len(hits)
            print(f"{path.relative_to(ROOT.parent)}")
            for h in hits:
                print(f"    <{h}>")
    print(f"\n共 {total} 个 Qt include，疑似多余 {unused} 个。")
    return 0


if __name__ == "__main__":
    sys.exit(main())
