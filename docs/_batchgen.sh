#!/bin/sh
# 逐个样式让原版生成全分辨率成品（每次重启进程，因为样式只能靠键盘推进）
cd "C:/Users/rain/Documents/ImageTool/docs"
for t in 4 5 7 8 26 27 9 11 17 0 1 2 3; do
  if [ -f "ref_full_$t.jpg" ]; then echo "skip $t"; continue; fi
  echo "=== target $t"
  powershell -NoProfile -ExecutionPolicy Bypass -File ./_refgen.ps1 -Target $t >/dev/null 2>&1
  grep -E "^selected|^newfile|^stable" _refgen.txt | tr '\n' ' '; echo
done
