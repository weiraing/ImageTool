#!/usr/bin/env python3
"""扫一遍 headers 里声明的成员，在对应 .cpp 里数使用次数，找出「只有声明、从未使用」的成员。"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent / "src"

# 成员声明形态：`    Type *name_ = nullptr;` / `    Type name_;` / `    QList<X *> name_;`
DECL = re.compile(
    r"^\s{4}(?:static\s+)?(?:const\s+)?[A-Za-z_][\w:<>,\s\*&]*?\s[\*&]?(\w+_)\s*(?:=\s*[^;]+)?;"
)
SKIP_NAMES = {"kModule"}


def strip_comments(text: str) -> str:
    text = re.sub(r"/\*.*?\*/", " ", text, flags=re.S)
    text = re.sub(r"//[^\n]*", " ", text)
    return text


def main() -> int:
    findings = []
    checked = 0
    for header in sorted(ROOT.rglob("*.h")):
        cpp = header.with_suffix(".cpp")
        if not cpp.exists():
            continue
        src = strip_comments(cpp.read_text(encoding="utf-8", errors="replace"))
        for lineno, line in enumerate(header.read_text(encoding="utf-8", errors="replace").splitlines(), 1):
            m = DECL.match(line)
            if not m:
                continue
            name = m.group(1)
            if name in SKIP_NAMES:
                continue
            checked += 1
            # 数 .cpp 里的出现次数（成员声明本身在 .h 里，不算）
            uses = len(re.findall(r"\b" + re.escape(name) + r"\b", src))
            if uses == 0:
                findings.append((str(header.relative_to(ROOT.parent)), lineno, name, line.strip()))

    print(f"共检查 {checked} 个成员声明。")
    if not findings:
        print("没有发现未使用的成员。")
        return 0
    print(f"发现 {len(findings)} 个疑似未使用的成员：\n")
    for f, ln, name, decl in findings:
        print(f"{f}:{ln}  {name}")
        print(f"        {decl}")
    return 1


if __name__ == "__main__":
    sys.exit(main())
