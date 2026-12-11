param(
    [string]$ModelDir = (Join-Path $PSScriptRoot 'models'),
    [string]$HashSet = (Join-Path $PSScriptRoot 'checksums.sha256'),
    [string]$Endpoint = 'https://hf-mirror.com,https://huggingface.co',
    [string]$Repo = 'weiraing/imagetool',
    [string]$Revision = 'main',
    [string[]]$Only = @(),
    [switch]$Force
)

$ErrorActionPreference = 'Stop'

$bases = @($Endpoint -split ',' | Where-Object { $_.Trim() } | ForEach-Object { $_.Trim().TrimEnd('/') })
if ($bases.Count -eq 0) { $bases = @('https://huggingface.co') }

if (-not (Get-Command curl.exe -ErrorAction SilentlyContinue)) {
    throw '缺少 curl.exe（Windows 10 1803 以上自带）'
}

function Get-ChecksumEntries([string]$path) {
    if (-not (Test-Path -LiteralPath $path)) {
        $downloaded = $false
        foreach ($base in $bases) {
            $url = "$base/$Repo/resolve/$Revision/checksums.sha256"
            & curl.exe -fsSL --retry 3 --max-time 60 -o $path $url
            if ($LASTEXITCODE -eq 0) { $downloaded = $true; break }
        }
        if (-not $downloaded) {
            throw "无法下载 checksums.sha256，请检查网络后重试：$path"
        }
    }
    $entries = @()
    foreach ($line in (Get-Content -LiteralPath $path)) {
        $m = [regex]::Match($line, '^\s*([0-9a-fA-F]{64})\s+\*?(\S+)\s*$')
        if (-not $m.Success) { continue }
        $rel = $m.Groups[2].Value -replace '^\./', ''
        if (-not $rel -or $rel -match '^\.\./') { continue }
        $entries += [pscustomobject]@{
            Path = $rel
            Sha256 = $m.Groups[1].Value.ToLowerInvariant()
        }
    }
    if ($entries.Count -eq 0) { throw "checksums.sha256 没有有效条目：$path" }
    return $entries
}

function Test-ModelHash([string]$file, [string]$expected) {
    if (-not (Test-Path -LiteralPath $file)) { return $false }
    try {
        $actual = (Get-FileHash -LiteralPath $file -Algorithm SHA256).Hash.ToLowerInvariant()
        return ($actual -eq $expected)
    } catch {
        return $false
    }
}

function Try-Fetch([string]$url, [string]$part) {
    $curlArgs = @('-fL', '--retry', '3', '--retry-delay', '2', '--connect-timeout', '30',
                  '--speed-time', '60', '--speed-limit', '1024', '-o', $part)
    $resume = (Test-Path -LiteralPath $part) -and ((Get-Item -LiteralPath $part).Length -gt 0)
    if ($resume) { $curlArgs = @('-C', '-') + $curlArgs }
    & curl.exe @curlArgs $url
    if ($LASTEXITCODE -eq 0) { return $true }
    if ($resume) {
        Remove-Item -LiteralPath $part -Force -ErrorAction SilentlyContinue
        & curl.exe -fL --retry 3 --retry-delay 2 --connect-timeout 30 `
                   --speed-time 60 --speed-limit 1024 -o $part $url
        if ($LASTEXITCODE -eq 0) { return $true }
    }
    return $false
}

$entries = @(Get-ChecksumEntries $HashSet)

if ($Only.Count -gt 0) {
    $entries = @($entries | Where-Object {
        $p = $_.Path
        @($Only | Where-Object { $p.StartsWith($_, [StringComparison]::OrdinalIgnoreCase) }).Count -gt 0
    })
    if ($entries.Count -eq 0) { throw "-Only 没有匹配任何模型：$($Only -join ', ')" }
}

$total = $entries.Count
$downloaded = 0
$skipped = 0
$failed = @()

Write-Host "模型根: $ModelDir"
Write-Host "共 $total 个文件，来源: $($bases -join ' -> ')"
Write-Host ''

for ($i = 0; $i -lt $total; $i++) {
    $item = $entries[$i]
    $rel = $item.Path -replace '/', [IO.Path]::DirectorySeparatorChar
    $dest = Join-Path $ModelDir $rel
    $dir = Split-Path -Parent $dest
    if (-not (Test-Path -LiteralPath $dir)) {
        New-Item -ItemType Directory -Force -Path $dir | Out-Null
    }

    Write-Host "[$($i + 1)/$total] $($item.Path)"
    if (-not $Force -and (Test-ModelHash $dest $item.Sha256)) {
        Write-Host '  已存在且校验通过，跳过'
        $skipped++
        continue
    }

    $part = "$dest.part"
    $ok = $false
    foreach ($base in $bases) {
        $url = "$base/$Repo/resolve/$Revision/$($item.Path)"
        if (-not (Try-Fetch $url $part)) { continue }
        if (Test-ModelHash $part $item.Sha256) {
            Move-Item -LiteralPath $part -Destination $dest -Force
            $ok = $true
            $downloaded++
            Write-Host '  下载并校验通过'
            break
        }
        Write-Host '  哈希不符，换源重试'
        Remove-Item -LiteralPath $part -Force -ErrorAction SilentlyContinue
    }
    if (-not $ok) {
        Write-Warning "  失败：$($item.Path)"
        $failed += $item.Path
    }
}

Write-Host ''
Write-Host "完成：下载 $downloaded，跳过 $skipped，失败 $($failed.Count)"
if ($failed.Count -gt 0) {
    Write-Host "失败清单：$($failed -join ', ')"
    exit 1
}
