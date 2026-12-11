# 打包安裝檔：dist\RuoRuoIME-<版本>.zip（解壓後執行 安裝.bat）
# 先執行 build.bat，再執行：powershell -ExecutionPolicy Bypass -File tools\package.ps1
$ErrorActionPreference = 'Stop'
$root = Split-Path $PSScriptRoot -Parent
$ver = [regex]::Match((Get-Content (Join-Path $root 'src\Version.h') -Raw), 'RUORUO_VERSION L"([^"]+)"').Groups[1].Value
if (-not $ver) { throw '讀不到 src\Version.h 的版本號' }

$name = "RuoRuoIME-$ver"
$dist = Join-Path $root 'dist'
$stage = Join-Path $dist $name
if (Test-Path $stage) { Remove-Item $stage -Recurse -Force }
New-Item -ItemType Directory -Force $stage | Out-Null

$files = @(
    'out\x64\RuoRuoIME.dll', 'out\x64\RuoRuoSettings.exe', 'out\x86\RuoRuoIME.dll',
    'data\ruoruo.dict', 'data\ts.txt',
    'install.ps1', '安裝.bat', '移除.bat', '檢查版本.bat', 'tools\check_version.ps1',
    'LICENSES.txt', 'README.md',
    'licenses\MIT-McBopomofo.txt', 'licenses\LGPL-2.1.txt', 'licenses\Apache-2.0.txt'
)
foreach ($f in $files) {
    $src = Join-Path $root $f
    if (-not (Test-Path $src)) { throw "找不到 $f，請先執行 build.bat" }
    $dst = Join-Path $stage $f
    New-Item -ItemType Directory -Force (Split-Path $dst -Parent) | Out-Null
    Copy-Item $src $dst
}

$zip = Join-Path $dist "$name.zip"
if (Test-Path $zip) { Remove-Item $zip -Force }
Compress-Archive -Path $stage -DestinationPath $zip
Remove-Item $stage -Recurse -Force
Write-Host "完成：$zip"
