# 느림·검은 화면 원인 찾기용 (Actions 에서 실행). 결과는 native\dist\diag\ 에.
$ErrorActionPreference = 'Stop'
$native = Split-Path $PSScriptRoot -Parent
$root = Join-Path $native 'dist\GoogleMessagesWeb-Portable'
$exe = Join-Path $root 'GoogleMessagesWeb.exe'
$out = Join-Path $native 'dist\diag'
New-Item -ItemType Directory -Force $out | Out-Null
$traceFile = Join-Path $env:TEMP 'gm_web_trace.log'
$prefs = Join-Path $root 'Data\shared_preferences.json'

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class D {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowW(string cls, IntPtr title);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool PostMessageW(IntPtr h, uint m, IntPtr w, IntPtr l);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
}
'@
[D]::SetProcessDPIAware() | Out-Null

function Win { [D]::FindWindowW('GoogleMessagesWebWindow', [IntPtr]::Zero) }
function Trace-Lines { if (Test-Path $traceFile) { Get-Content $traceFile -Encoding utf8 } else { @() } }
function Wait-Until([scriptblock]$cond, [int]$seconds) {
    $end = (Get-Date).AddSeconds($seconds)
    while ((Get-Date) -lt $end) { if (& $cond) { return $true }; Start-Sleep -Milliseconds 200 }
    return $false
}
# 창 안의 색 가짓수: 1~2 면 바탕색만 보이는 것(빈 화면)
function Colors([string]$name) {
    $h = Win
    $r = New-Object D+RECT; [D]::GetWindowRect($h, [ref]$r) | Out-Null
    $w = $r.R - $r.L; $hh = $r.B - $r.T
    if ($w -le 0 -or $hh -le 0) { return -1 }
    $bmp = New-Object System.Drawing.Bitmap $w, $hh
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($r.L, $r.T, 0, 0, $bmp.Size)
    $bmp.Save((Join-Path $out "$name.png"))
    $set = @{}
    for ($y = 50; $y -lt $hh - 10; $y += 7) { for ($x = 10; $x -lt $w - 10; $x += 7) { $set[$bmp.GetPixel($x, $y).ToArgb()] = 1 } }
    $g.Dispose(); $bmp.Dispose()
    $set.Count
}
function WebViewProcs {
    Get-CimInstance Win32_Process -Filter "Name='msedgewebview2.exe'" |
        ForEach-Object { $t = if ($_.CommandLine -match '--type=([a-z-]+)') { $Matches[1] } else { 'browser' }; "$($_.ProcessId):$t" }
}
function Start-App([string]$label) {
    Remove-Item $traceFile -ErrorAction SilentlyContinue
    $sw = [Diagnostics.Stopwatch]::StartNew()
    $p = Start-Process $exe -PassThru
    $win = Wait-Until { (Win) -ne [IntPtr]::Zero -and [D]::IsWindowVisible((Win)) } 30
    $tWin = $sw.ElapsedMilliseconds
    $ok = Wait-Until { (Trace-Lines) -match 'navigation completed: ok=1|webview unavailable|controller failed' } 60
    $tNav = $sw.ElapsedMilliseconds
    $ready = Wait-Until { (Trace-Lines) -match 'page chrome: .*splash=0' } 30
    $tReady = $sw.ElapsedMilliseconds
    Start-Sleep -Seconds 2
    $c = Colors $label
    Write-Host ("RESULT {0,-22} window={1}ms nav={2}ms ready={3}({4}ms) colors={5} exited={6}" -f $label, $tWin, $tNav, $ready, $tReady, $c, $p.HasExited)
    Trace-Lines | ForEach-Object { Write-Host "   $_" }
    Copy-Item $traceFile (Join-Path $out "$label.log") -Force -ErrorAction SilentlyContinue
    $p
}
function Quit-App($p) {
    Start-Process $exe -ArgumentList '--quit' -Wait
    Wait-Until { $p.HasExited } 15 | Out-Null
    Write-Host ("   after quit, webview processes: " + ((WebViewProcs) -join ' '))
}
function Set-Pref([string]$key, $value) {
    $j = Get-Content $prefs -Raw | ConvertFrom-Json
    $j | Add-Member -NotePropertyName "flutter.$key" -NotePropertyValue $value -Force
    $j | ConvertTo-Json -Compress | Set-Content $prefs -Encoding utf8
}

$env:GM_TRACE = '1'
Remove-Item (Join-Path $root 'Data') -Recurse -Force -ErrorAction SilentlyContinue

Write-Host '=== 1. cold start (empty profile)'
$p = Start-App '1-cold'
Quit-App $p
Start-Sleep -Seconds 5

Write-Host '=== 2. warm start'
$p = Start-App '2-warm'
Quit-App $p

Write-Host '=== 3. relaunch right after quit'
$p = Start-App '3-relaunch'
Quit-App $p

Write-Host '=== 4. relaunch right after quit with hardware acceleration toggled'
Set-Pref 'hardwareAcceleration' $false
$p = Start-App '4-hw-off'
Quit-App $p
Set-Pref 'hardwareAcceleration' $true
$p = Start-App '4b-hw-on'

Write-Host '=== 5. hide to tray 90 s, then show'
[D]::PostMessageW((Win), 0x0010, [IntPtr]::Zero, [IntPtr]::Zero) | Out-Null   # WM_CLOSE
Start-Sleep -Seconds 90
Start-Process $exe -Wait
Start-Sleep -Milliseconds 300
Write-Host ("RESULT 5-shown-300ms colors=" + (Colors '5-shown-300ms'))
Start-Sleep -Seconds 3
Write-Host ("RESULT 5-shown-3s colors=" + (Colors '5-shown-3s'))

Write-Host '=== 6. renderer process killed'
Write-Host ("   processes: " + ((WebViewProcs) -join ' '))
$renderers = Get-CimInstance Win32_Process -Filter "Name='msedgewebview2.exe'" | Where-Object { $_.CommandLine -match '--type=renderer' -and $_.CommandLine -notmatch 'extension' }
$renderers | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
Start-Sleep -Seconds 15
Write-Host ("RESULT 6-renderer-killed colors=" + (Colors '6-renderer-killed'))
Trace-Lines | Select-Object -Last 8 | ForEach-Object { Write-Host "   $_" }

Write-Host '=== 7. gpu process killed'
Get-CimInstance Win32_Process -Filter "Name='msedgewebview2.exe'" | Where-Object { $_.CommandLine -match '--type=gpu-process' } |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
Start-Sleep -Seconds 10
Write-Host ("RESULT 7-gpu-killed colors=" + (Colors '7-gpu-killed'))
Trace-Lines | Select-Object -Last 5 | ForEach-Object { Write-Host "   $_" }

Write-Host '=== 8. browser process killed'
Get-CimInstance Win32_Process -Filter "Name='msedgewebview2.exe'" | Where-Object { $_.CommandLine -notmatch '--type=' } |
    ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
Start-Sleep -Seconds 15
Write-Host ("RESULT 8-browser-killed colors=" + (Colors '8-browser-killed') + " app exited=" + $p.HasExited)
Trace-Lines | Select-Object -Last 8 | ForEach-Object { Write-Host "   $_" }
if (-not $p.HasExited) { Quit-App $p }
if (-not $p.HasExited) { $p.Kill() }
Write-Host 'diag done'
