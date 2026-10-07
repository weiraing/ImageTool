$out = "C:\Users\rain\Documents\ImageTool\docs\_shots_after.log"
"--- shots after ---" | Out-File -Encoding utf8 $out
$shot = "C:\Users\rain\Documents\ImageTool\docs\uishot.ps1"
$base = "C:\Users\rain\Documents\ImageTool\docs\"
$ErrorActionPreference = "Continue"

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

Shot "a_doc1.png" "文档漂白矫正" "调整矫正"
Shot "a_doc2.png" "文档漂白矫正" "后处理与输出"
Shot "a_cmp.png"  "批量压缩"     "压缩设置"
Shot "a_mos1.png" "马赛克拼图"   "画布与镶元"
Shot "a_hw1.png"  "手写模拟"     "字体与纸张"
Shot "a_hw2.png"  "手写模拟"     "排版与笔迹"

Get-Process ImageTool -ErrorAction SilentlyContinue | Stop-Process -Force
"done" | Out-File -Encoding utf8 -Append $out
