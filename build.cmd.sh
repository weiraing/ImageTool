#!/bin/sh
# 关闭占用 exe 的进程后增量构建，只输出关键行
export PATH="/c/Qt/6.9.0/mingw_64/bin:/c/Qt/Tools/mingw1310_64/bin:/d/Develop/miniconda3/Scripts:$PATH"
powershell -NoProfile -Command "Get-Process ImageTool,coretest,thumb -ErrorAction SilentlyContinue | Stop-Process -Force" 2>/dev/null
sleep 1
target="$1"
if [ -n "$target" ]; then
    cmake --build build --target "$target" -j 4 2>&1 | grep -E "error:|FAILED|ninja: |Linking|Building" | head -30
else
    cmake --build build -j 4 2>&1 | grep -E "error:|FAILED|ninja: |Linking|Building" | head -30
fi
