$out = "C:\Users\rain\Documents\ImageTool\docs\_shots.log"
"--- shots ---" | Out-File -Encoding utf8 $out
$shot = "C:\Users\rain\Documents\ImageTool\docs\uishot.ps1"
$base = "C:\Users\rain\Documents\ImageTool\docs\"
$ErrorActionPreference = "Continue"

# 每张之间先杀进程，避免残留进程把整批截图高度搞错（1334x714 vs 1334x638）
function Shot($file, $nav, $tab) {
  Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
  Start-Sleep -Milliseconds 600
  try {
    if ($tab -ne "") {
      & $shot -Out ($base + $file) -Nav $nav -Tab $tab -Wait 7 *>&1 | Out-File -Encoding utf8 -Append $out
    } else {
      & $shot -Out ($base + $file) -Nav $nav -Wait 7 *>&1 | Out-File -Encoding utf8 -Append $out
    }
  } catch {
    ("EXC " + $file + ": " + $_.Exception.Message) | Out-File -Encoding utf8 -Append $out
  }
}

Shot "v_doc1.png" "文档漂白矫正" ""
Shot "v_doc2.png" "文档漂白矫正" "后处理与输出"
Shot "v_cmp.png"  "批量压缩"     ""
Shot "v_mos1.png" "马赛克拼图"   ""
Shot "v_mos5.png" "马赛克拼图"   "性能与高级"
Shot "v_hw1.png"  "手写模拟"     "字体与排版"
Shot "v_hw2.png"  "手写模拟"     "笔迹与预设"

Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
"done" | Out-File -Encoding utf8 -Append $out
