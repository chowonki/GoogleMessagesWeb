# 자동 실행(--hidden)으로 켠 뒤 창을 열 때 검은 화면이 되는지 (Actions 에서 실행, 임시)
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
    [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h);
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
function Set-Pref([string]$key, $value) {
    $j = if (Test-Path $prefs) { Get-Content $prefs -Raw | ConvertFrom-Json } else { [pscustomobject]@{} }
    $j | Add-Member -NotePropertyName "flutter.$key" -NotePropertyValue $value -Force
    $j | ConvertTo-Json -Compress | Set-Content $prefs -Encoding utf8
}
function Hidden-Then-Show([string]$label, [int]$waitSeconds, [string]$url = '') {
    Write-Host "=== $label (hidden for ${waitSeconds}s)"
    Remove-Item $traceFile -ErrorAction SilentlyContinue
    if ($url) { $env:GM_TRACE_URL = $url } else { Remove-Item Env:GM_TRACE_URL -ErrorAction SilentlyContinue }
    $p = Start-Process $exe -ArgumentList '--hidden' -PassThru
    Wait-Until { (Trace-Lines) -match 'navigation completed' } 60 | Out-Null
    Start-Sleep -Seconds $waitSeconds
    $sw = [Diagnostics.Stopwatch]::StartNew()
    Start-Process $exe -Wait            # 트레이 아이콘을 누른 것과 같다 (창 보이기)
    Wait-Until { [D]::IsWindowVisible((Win)) } 10 | Out-Null
    Start-Sleep -Milliseconds 500
    $c1 = Colors "$label-0.5s"
    Start-Sleep -Seconds 3
    $c2 = Colors "$label-3.5s"
    Start-Sleep -Seconds 10
    $c3 = Colors "$label-13s"
    Write-Host ("RESULT {0,-20} colors 0.5s={1} 3.5s={2} 13s={3} zoomed={4}" -f $label, $c1, $c2, $c3, [D]::IsZoomed((Win)))
    Trace-Lines | ForEach-Object { Write-Host "   $_" }
    Copy-Item $traceFile (Join-Path $out "$label.log") -Force -ErrorAction SilentlyContinue
    Start-Process $exe -ArgumentList '--quit' -Wait
    Wait-Until { $p.HasExited } 15 | Out-Null
    if (-not $p.HasExited) { $p.Kill() }
    Start-Sleep -Seconds 3
}

$env:GM_TRACE = '1'
Remove-Item (Join-Path $root 'Data') -Recurse -Force -ErrorAction SilentlyContinue
New-Item -ItemType Directory -Force (Join-Path $root 'Data') | Out-Null

Hidden-Then-Show 'a-normal' 10
Set-Pref 'maximized' $true
Hidden-Then-Show 'b-maximized' 10
Set-Pref 'maximized' $false
Hidden-Then-Show 'c-long' 120
Set-Pref 'pageChrome' @('4279440148', '64.0')   # 어두운 머리말 (다크 모드)
Hidden-Then-Show 'd-dark' 10
Hidden-Then-Show 'e-error' 10 'https://gm-smoke-test-no-such-host.google.com/'
Write-Host 'diag done'
