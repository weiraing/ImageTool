param(
  [string]$Src,
  [string]$Axis = "y",
  [int]$At = 0,
  [int]$From = 0,
  [int]$To = 600,
  [string]$Out = "C:\Users\rain\Documents\ImageTool\docs\_scan.txt"
)
$log = New-Object System.Collections.Generic.List[string]
try {
  Add-Type -AssemblyName System.Drawing
  $img = [System.Drawing.Image]::FromFile($Src)
  $log.Add(("src={0} {1}x{2} axis={3} at={4} range={5}..{6}" -f $Src, $img.Width, $img.Height, $Axis, $At, $From, $To))
  $bmp = New-Object System.Drawing.Bitmap($img)
  $prev = ""
  for ($i = $From; $i -le $To; $i++) {
    if ($Axis -eq "y") { $c = $bmp.GetPixel($At, $i) } else { $c = $bmp.GetPixel($i, $At) }
    $hex = "#{0:X2}{1:X2}{2:X2}" -f $c.R, $c.G, $c.B
    if ($hex -ne $prev) {
      $log.Add(("{0}={1} {2}" -f $Axis, $i, $hex))
      $prev = $hex
    }
  }
  $bmp.Dispose()
  $img.Dispose()
} catch {
  $log.Add("ERROR: " + $_.Exception.ToString())
}
[System.IO.File]::WriteAllLines($Out, $log)
