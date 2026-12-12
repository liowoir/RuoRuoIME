# 若若輸入法 安裝／移除
#   安裝: 在檔案總管對 install.ps1 按右鍵「用 PowerShell 執行」，或執行 安裝.bat
#   移除: powershell -ExecutionPolicy Bypass -File install.ps1 -Uninstall
param([switch]$Uninstall, [switch]$NoLanguageList, [switch]$NoPause)
$ErrorActionPreference = 'Stop'

$principal = New-Object Security.Principal.WindowsPrincipal([Security.Principal.WindowsIdentity]::GetCurrent())
if (-not $principal.IsInRole([Security.Principal.WindowsBuiltInRole]::Administrator)) {
    $argList = @('-NoProfile', '-ExecutionPolicy', 'Bypass', '-File', "`"$PSCommandPath`"")
    if ($Uninstall) { $argList += '-Uninstall' }
    if ($NoLanguageList) { $argList += '-NoLanguageList' }
    if ($NoPause) { $argList += '-NoPause' }
    Start-Process powershell.exe -Verb RunAs -ArgumentList $argList -Wait
    exit
}

$root = $PSScriptRoot
Start-Transcript -Path (Join-Path $root 'install.log') -Force | Out-Null
$tip = '0404:{135359BF-477F-42C3-B8E5-ACCE48B00DB5}{0F27F21F-C366-4B28-866C-45FE6F10812E}'
$shortcut = Join-Path $env:ProgramData 'Microsoft\Windows\Start Menu\Programs\若若輸入法設定.lnk'
$targets = @(
    @{ Arch = 'x64'; Dir = Join-Path $env:ProgramFiles 'RuoRuoIME'; RegSvr = Join-Path $env:windir 'System32\regsvr32.exe' },
    @{ Arch = 'x86'; Dir = Join-Path ${env:ProgramFiles(x86)} 'RuoRuoIME'; RegSvr = Join-Path $env:windir 'SysWOW64\regsvr32.exe' }
)

# 已經被其他程式載入的 DLL / 詞庫不能覆蓋，但可以改名，改名後再放新檔
function Replace-File($src, $dst) {
    if (Test-Path $dst) {
        try { Remove-Item $dst -Force }
        catch { Rename-Item $dst ("{0}.old{1}" -f (Split-Path $dst -Leaf), [DateTime]::Now.Ticks) -Force }
    }
    Copy-Item $src $dst -Force
}
function Remove-OldFiles($dir) {
    Get-ChildItem $dir -Filter '*.old*' -ErrorAction SilentlyContinue | ForEach-Object {
        try { Remove-Item $_.FullName -Force } catch {}
    }
}

# 自動檢查更新：每個使用者登入後、以及每天中午，執行 RuoRuoSettings.exe --check-update
# （程式會看設定裡的「自動檢查更新」，關掉就直接結束）
$taskName = '若若輸入法 檢查更新'
function Register-UpdateTask($exe) {
    $action = New-ScheduledTaskAction -Execute $exe -Argument '--check-update'
    $logon = New-ScheduledTaskTrigger -AtLogOn
    $logon.Delay = 'PT3M'
    $daily = New-ScheduledTaskTrigger -Daily -At '12:30'
    $principal = New-ScheduledTaskPrincipal -GroupId 'S-1-5-32-545' -RunLevel Limited
    $set = New-ScheduledTaskSettingsSet -StartWhenAvailable -AllowStartIfOnBatteries -DontStopIfGoingOnBatteries `
        -MultipleInstances IgnoreNew -ExecutionTimeLimit (New-TimeSpan -Hours 13)
    Register-ScheduledTask -TaskName $taskName -Action $action -Trigger $logon, $daily -Principal $principal `
        -Settings $set -Description '到 GitHub（liowoir/RuoRuoIME）檢查若若輸入法有沒有新版，有的話在右下角通知。' -Force | Out-Null
}
function Unregister-UpdateTask {
    if (Get-ScheduledTask -TaskName $taskName -ErrorAction SilentlyContinue) {
        Unregister-ScheduledTask -TaskName $taskName -Confirm:$false
    }
}

function Set-LanguageList([bool]$add) {
    $list = Get-WinUserLanguageList
    $zh = $list | Where-Object { $_.LanguageTag -eq 'zh-Hant-TW' }
    if (-not $zh) {
        if (-not $add) { return }
        $list.Add('zh-Hant-TW')
        $zh = $list | Where-Object { $_.LanguageTag -eq 'zh-Hant-TW' }
    }
    if ($add -and -not ($zh.InputMethodTips -contains $tip)) { $zh.InputMethodTips.Add($tip) }
    if (-not $add -and ($zh.InputMethodTips -contains $tip)) { [void]$zh.InputMethodTips.Remove($tip) }
    Set-WinUserLanguageList $list -Force
}

try {
    if ($Uninstall) {
        if (-not $NoLanguageList) { Set-LanguageList $false }
        if (Test-Path $shortcut) { Remove-Item $shortcut -Force }
        try { Unregister-UpdateTask } catch { Write-Host ("移除更新檢查排程失敗：" + $_) -ForegroundColor Yellow }
        foreach ($t in $targets) {
            $dll = Join-Path $t.Dir 'RuoRuoIME.dll'
            if (Test-Path $dll) { & $t.RegSvr /s /u $dll | Out-Null }
            if (Test-Path $t.Dir) {
                Get-ChildItem $t.Dir | ForEach-Object {
                    try { Remove-Item $_.FullName -Force } catch { Rename-Item $_.FullName ($_.Name + '.old' + [DateTime]::Now.Ticks) -Force }
                }
                try { Remove-Item $t.Dir -Force -Recurse } catch {}
            }
        }
        Write-Host '若若輸入法已移除。仍在使用中的檔案會在重新開機後可刪除。' -ForegroundColor Green
    } else {
        foreach ($t in $targets) {
            $src = Join-Path $root ("out\" + $t.Arch)
            if (-not (Test-Path (Join-Path $src 'RuoRuoIME.dll'))) { throw "找不到 $src\RuoRuoIME.dll，請先執行 build.bat" }
            New-Item -ItemType Directory -Force $t.Dir | Out-Null
            Remove-OldFiles $t.Dir
            Replace-File (Join-Path $src 'RuoRuoIME.dll') (Join-Path $t.Dir 'RuoRuoIME.dll')
            Replace-File (Join-Path $root 'data\ruoruo.dict') (Join-Path $t.Dir 'ruoruo.dict')
            Replace-File (Join-Path $root 'data\ts.txt') (Join-Path $t.Dir 'ts.txt')
            if ($t.Arch -eq 'x64') { Replace-File (Join-Path $src 'RuoRuoSettings.exe') (Join-Path $t.Dir 'RuoRuoSettings.exe') }
            $p = Start-Process $t.RegSvr -ArgumentList '/s', ("`"" + (Join-Path $t.Dir 'RuoRuoIME.dll') + "`"") -Wait -PassThru
            if ($p.ExitCode -ne 0) { throw "regsvr32 ($($t.Arch)) 失敗，代碼 $($p.ExitCode)" }
        }
        Copy-Item (Join-Path $root 'LICENSES.txt') (Join-Path $targets[0].Dir 'LICENSES.txt') -Force -ErrorAction SilentlyContinue
        $sh = (New-Object -ComObject WScript.Shell).CreateShortcut($shortcut)
        $sh.TargetPath = Join-Path $targets[0].Dir 'RuoRuoSettings.exe'
        $sh.Description = '若若輸入法設定'
        $sh.Save()
        try { Register-UpdateTask (Join-Path $targets[0].Dir 'RuoRuoSettings.exe') }
        catch { Write-Host ("建立更新檢查排程失敗（不影響打字）：" + $_) -ForegroundColor Yellow }
        if (-not $NoLanguageList) { Set-LanguageList $true }
        Write-Host '若若輸入法安裝完成！按 Win+空白鍵 切換到「若若輸入法」即可使用。' -ForegroundColor Green
        & (Join-Path $root 'tools\check_version.ps1')
    }
} catch {
    Write-Host ("失敗：" + $_) -ForegroundColor Red
}
Stop-Transcript | Out-Null
if (-not $NoPause) { Read-Host '按 Enter 關閉' }
