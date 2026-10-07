param([int]$X=0,[int]$Y=0,[int]$W=200,[int]$H=150,[string]$Src="C:\Users\rain\Documents\ImageTool\docs\auto_shot.png",[string]$Out="C:\Users\rain\Documents\ImageTool\docs\crop.png",[int]$Scale=3)
Add-Type -AssemblyName System.Drawing
$bmp=[System.Drawing.Bitmap]::FromFile($Src)
$rect=New-Object System.Drawing.Rectangle $X,$Y,$W,$H
$sub=New-Object System.Drawing.Bitmap ($W*$Scale),($H*$Scale)
$g=[System.Drawing.Graphics]::FromImage($sub)
$g.InterpolationMode='NearestNeighbor'
$g.PixelOffsetMode='Half'
$g.DrawImage($bmp,(New-Object System.Drawing.Rectangle 0,0,($W*$Scale),($H*$Scale)),$rect,[System.Drawing.GraphicsUnit]::Pixel)
$bmp.Dispose();$g.Dispose()
$sub.Save($Out); Write-Output "saved $Out $($sub.Size)"; $sub.Dispose()
