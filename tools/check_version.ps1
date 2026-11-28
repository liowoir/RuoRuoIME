# 列出每個程式目前載入的若若輸入法版本，找出需要重開的程式。
# 原理：更新時舊 DLL 會被改名留著，比對各程式載入的 DLL 映像大小就知道是哪一版。
param([switch]$Quiet)
$dirs = @("$env:ProgramFiles\RuoRuoIME", "${env:ProgramFiles(x86)}\RuoRuoIME")

function ImageSize($path) {
    $b = [IO.File]::ReadAllBytes($path)
    $pe = [BitConverter]::ToInt32($b, 0x3c)
    [BitConverter]::ToInt32($b, $pe + 24 + 56)
}

$versions = @{}
$current = $null
foreach ($d in $dirs) {
    Get-ChildItem (Join-Path $d 'RuoRuoIME.dll*') -ErrorAction SilentlyContinue | ForEach-Object {
        $v = $_.VersionInfo.FileVersion
        $versions["$d|$(ImageSize $_.FullName)"] = $v
        if ($_.Name -eq 'RuoRuoIME.dll') { $current = $v }
    }
}

$old = @()
Get-Process | ForEach-Object {
    $p = $_
    try {
        $m = $p.Modules | Where-Object { $_.ModuleName -eq 'RuoRuoIME.dll' } | Select-Object -First 1
        if ($m) {
            $dir = Split-Path $m.FileName
            $v = $versions["$dir|$($m.ModuleMemorySize)"]
            if (-not $v) { $v = '?' }
            if ($v -ne $current) { $old += [pscustomobject]@{ 程式 = $p.Name; PID = $p.Id; 版本 = $v } }
        }
    } catch {}
}

Write-Host "目前安裝的版本：$current"
if ($old.Count -eq 0) {
    Write-Host '所有正在使用若若輸入法的程式都已經是最新版。' -ForegroundColor Green
} else {
    Write-Host '下列程式還在用舊版，關掉重開就會換成新版：' -ForegroundColor Yellow
    $old | Sort-Object 程式 -Unique | Format-Table -AutoSize | Out-String | Write-Host
}
