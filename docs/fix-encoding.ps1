$dir = 'C:/Users/rain/Documents/ImageTool/docs'
Get-ChildItem "$dir/*.ps1" | ForEach-Object {
    $c = Get-Content -Raw -Encoding UTF8 $_.FullName
    $c = $c -replace "`r`n", "`n"
    $c = $c -replace "`n", "`r`n"
    [IO.File]::WriteAllText($_.FullName, $c, (New-Object Text.UTF8Encoding $true))
    Write-Output ("bom+crlf: " + $_.Name)
}
