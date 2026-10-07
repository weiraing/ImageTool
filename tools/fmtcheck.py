# -*- coding: utf-8 -*-
"""TIFF / PSD 的第三方验收 —— 独立于本程序的编码器/解码器。

coretest 里那条「自己写、自己读回来」的往返只能证明**自洽**，证明不了别人读得懂；
而 TIFF / PSD 是发给 Photoshop 和看图软件用的成品，所以这里拿两个独立实现各判一次：

  · Pillow（自己的一套 C 解码器）把 fmt_9.tiff / fmt_10.psd 读出来，和 fmt_ref.png
    逐像素比。带 alpha 的那两份另比一轮 —— TIFF 的 ExtraSamples、PSD 的第 4 通道
    走的是编码器的另一条分支。
  · tiffinfo（libtiff）再读一遍 TIFF 的目录标签：宽高位深要对、一张都不许带告警，
    带 alpha 的那张还必须看到 unassoc-alpha —— 第 4 通道是直 alpha，标成预乘（assoc）
    读方会去反预乘，颜色当场错掉。

用法：先跑 build/coretest.exe 生成 docs/algotest/fmt_*，再 python tools/fmtcheck.py
本机没有 tiffinfo 就设环境变量 TIFFINFO 指过去；不设则跳过那一项，不算失败。
"""
from __future__ import print_function

import io
import os
import subprocess
import sys

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
DIR = os.path.join(ROOT, "docs", "algotest")
# 文件名里的数字 = algo::OutFileFormat 的枚举值（见 src/features/mosaic/Mosaic.h）：
# 无后缀 = 合成探针，A = 带 alpha 的探针（TIFF 的 ExtraSamples / PSD 的第 4 通道走这条
# 分支），P = 真照片（一行上千字节，PackBits 的字面分支才压得满）。第三列是 PNG 基准。
CASES = (("fmt_9.tiff", "TIFF", "fmt_ref.png"),
         ("fmt_10.psd", "PSD", "fmt_ref.png"),
         ("fmt_9A.tiff", "TIFF α", "fmt_ref_argb.png"),
         ("fmt_10A.psd", "PSD α", "fmt_ref_argb.png"),
         ("fmt_9P.tiff", "TIFF 真图", "fmt_photo_ref.png"),
         ("fmt_10P.psd", "PSD 真图", "fmt_photo_ref.png"))


def fail(msg):
    print("  ✗ " + msg)
    return 1


def pixel_diff(got, ref):
    """差异像素数。两边都先转成 RGBA，所以没带 alpha 的那两份比出来 alpha 恒为 255。"""
    a = got.convert("RGBA").tobytes()
    b = ref.tobytes()
    if len(a) != len(b):
        return -1
    return sum(1 for i in range(0, len(b), 4) if a[i:i + 4] != b[i:i + 4])


def main():
    try:
        sys.stdout.reconfigure(encoding="utf-8")
    except Exception:
        pass
    try:
        from PIL import Image
    except ImportError:
        return fail("没装 Pillow，第三方这一侧没法验（conda/pip install pillow）")

    refs = {}
    for _, _, refname in CASES:
        path = os.path.join(DIR, refname)
        if not os.path.exists(path):
            return fail("缺 %s，先跑 build/coretest.exe" % refname)
        if refname not in refs:
            refs[refname] = Image.open(path).convert("RGBA")

    bad = 0
    print("=== TIFF / PSD 第三方验收（Pillow %s）" % Image.__version__)
    for name, label, refname in CASES:
        path = os.path.join(DIR, name)
        ref = refs[refname]
        if not os.path.exists(path):
            bad += 1
            print("  ✗ %-8s 文件不在，编码器没落盘" % label)
            continue
        try:
            img = Image.open(path)
            img.load()
        except Exception as e:
            bad += 1
            print("  ✗ %-8s Pillow 读不出：%s" % (label, e))
            continue
        if img.size != ref.size:
            bad += 1
            print("  ✗ %-8s 尺寸 %dx%d，期望 %dx%d"
                  % (label, img.size[0], img.size[1], ref.size[0], ref.size[1]))
            continue
        diff = pixel_diff(img, ref)
        if diff != 0:
            bad += 1
        print("  %s %-8s %-14s %dx%d  %7d B  模式 %-4s  差异像素 %d/%d"
              % ("✓" if diff == 0 else "✗", label, name, img.size[0], img.size[1],
                 os.path.getsize(path), img.mode, diff, ref.size[0] * ref.size[1]))

    # tiffinfo 这一关管的是「标签写得规不规范」：libtiff 一有意见就往 stderr 打 Warning，
    # 而 Pillow 只挑像素、标签坏了照样画得出来 —— 两道都得有。带 alpha 的那张额外要求
    # 能看到 ExtraSamples，否则第 4 个通道没人解释（这条断言当场抓出过一次 IFD 越界写）。
    w, h = refs["fmt_ref.png"].size
    exe = os.environ.get("TIFFINFO", "tiffinfo")
    try:
        # tiffinfo 那行的前缀数字是「额外通道几个」，所以判的是通道语义的名字
        for name, need in (("fmt_9.tiff", []),
                           ("fmt_9A.tiff", ["unassoc-alpha"])):
            p = subprocess.run([exe, os.path.join(DIR, name)],
                               stdout=subprocess.PIPE, stderr=subprocess.STDOUT)
            text = p.stdout.decode("utf-8", "replace")
            ok = (p.returncode == 0 and "Image Width: %d" % w in text
                  and "Image Length: %d" % h in text and "Bits/Sample: 8" in text
                  and "Warning" not in text and "custom tag" not in text
                  and all(s in text for s in need))
            print("  %s tiffinfo %-12s %s"
                  % ("✓" if ok else "✗", name, "标签规范" if ok else "见下面的输出"))
            if not ok:
                bad += 1
                print(text.rstrip()[:600])
    except (OSError, subprocess.SubprocessError):
        print("  - tiffinfo   本机没有，跳过（设 TIFFINFO 指向可执行文件可一并跑上）")

    print("  异常 %d%s\n" % (bad, "  ✓" if bad == 0 else "  ✗"))
    return 1 if bad else 0


if __name__ == "__main__":
    sys.exit(main())
