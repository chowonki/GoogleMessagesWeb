# 빌드한 앱을 실제로 띄워 보고 마우스로 창 단추·끌기·크기 조절을 해 본다 (Actions 에서 실행).
# 먼저 native\build.ps1 로 native\dist\GoogleMessagesWeb-Portable 을 만들어 두어야 한다.
# 결과: native\dist\smoke\ 에 화면 그림(png)과 기록(trace.log).
$ErrorActionPreference = 'Stop'
$native = Split-Path $PSScriptRoot -Parent
$root = Join-Path $native 'dist\GoogleMessagesWeb-Portable'
$exe = Join-Path $root 'GoogleMessagesWeb.exe'
$out = Join-Path $native 'dist\smoke'
New-Item -ItemType Directory -Force $out | Out-Null
$traceFile = Join-Path $env:TEMP 'gm_web_trace.log'
Remove-Item $traceFile -ErrorAction SilentlyContinue

Add-Type -AssemblyName System.Windows.Forms, System.Drawing
Add-Type @'
using System;
using System.Runtime.InteropServices;
public static class W {
    [StructLayout(LayoutKind.Sequential)] public struct RECT { public int L, T, R, B; }
    [StructLayout(LayoutKind.Sequential)] public struct POINT { public int X, Y; }
    [DllImport("user32.dll", CharSet = CharSet.Unicode)] public static extern IntPtr FindWindowW(string cls, IntPtr title);
    [DllImport("user32.dll")] public static extern bool GetWindowRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool GetClientRect(IntPtr h, out RECT r);
    [DllImport("user32.dll")] public static extern bool ClientToScreen(IntPtr h, ref POINT p);
    [DllImport("user32.dll")] public static extern bool IsZoomed(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsIconic(IntPtr h);
    [DllImport("user32.dll")] public static extern bool IsWindowVisible(IntPtr h);
    [DllImport("user32.dll")] public static extern bool ShowWindow(IntPtr h, int cmd);
    [DllImport("user32.dll")] public static extern bool SetForegroundWindow(IntPtr h);
    [DllImport("user32.dll")] public static extern bool SetCursorPos(int x, int y);
    [DllImport("user32.dll")] public static extern void mouse_event(uint flags, int dx, int dy, uint data, UIntPtr extra);
    [DllImport("user32.dll")] public static extern bool SetProcessDPIAware();
}
'@
[W]::SetProcessDPIAware() | Out-Null

$script:failed = 0
function Check([string]$name, [bool]$ok, [string]$detail = '') {
    if ($ok) { Write-Host "PASS  $name  $detail" -ForegroundColor Green }
    else { Write-Host "FAIL  $name  $detail" -ForegroundColor Red; $script:failed++ }
}
function Shot([string]$name) {
    $b = [System.Windows.Forms.SystemInformation]::VirtualScreen
    $bmp = New-Object System.Drawing.Bitmap $b.Width, $b.Height
    $g = [System.Drawing.Graphics]::FromImage($bmp)
    $g.CopyFromScreen($b.Left, $b.Top, 0, 0, $bmp.Size)
    $bmp.Save((Join-Path $out "$name.png"))
    $g.Dispose(); $bmp.Dispose()
}
function Trace-Lines { if (Test-Path $traceFile) { Get-Content $traceFile -Encoding utf8 } else { @() } }
function Wait-Until([scriptblock]$cond, [int]$seconds) {
    $end = (Get-Date).AddSeconds($seconds)
    while ((Get-Date) -lt $end) { if (& $cond) { return $true }; Start-Sleep -Milliseconds 250 }
    return $false
}
function Win { [W]::FindWindowW('GoogleMessagesWebWindow', [IntPtr]::Zero) }
function Rect($h) { $r = New-Object W+RECT; [W]::GetWindowRect($h, [ref]$r) | Out-Null; $r }
# 창 안의 (x, y). x 가 음수면 오른쪽 끝에서부터 센다.
function At($h, [int]$x, [int]$y) {
    $c = New-Object W+RECT; [W]::GetClientRect($h, [ref]$c) | Out-Null
    $p = New-Object W+POINT
    $p.X = if ($x -lt 0) { $c.R + $x } else { $x }
    $p.Y = $y
    [W]::ClientToScreen($h, [ref]$p) | Out-Null
    $p
}
function Move-To($p) { [W]::SetCursorPos($p.X, $p.Y) | Out-Null; [W]::mouse_event(1, 0, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 120 }
function Down { [W]::mouse_event(2, 0, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 120 }
function Up { [W]::mouse_event(4, 0, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 300 }
function Click($p) { Move-To $p; Start-Sleep -Milliseconds 300; Down; Up }
function Drag($from, [int]$dx, [int]$dy) {
    Move-To $from; Start-Sleep -Milliseconds 300; Down
    for ($i = 1; $i -le 10; $i++) {
        $p = New-Object W+POINT; $p.X = $from.X + [int]($dx * $i / 10); $p.Y = $from.Y + [int]($dy * $i / 10)
        Move-To $p
    }
    Up
}

# WebView2 런타임이 없으면 설치한다
$runtime = 'HKLM:\SOFTWARE\WOW6432Node\Microsoft\EdgeUpdate\Clients\{F3017226-FE2A-4295-8BDF-00C3A9A7E4C5}'
if (-not (Test-Path $runtime)) {
    Write-Host 'Installing WebView2 runtime...'
    $setup = Join-Path $env:TEMP 'MicrosoftEdgeWebview2Setup.exe'
    Invoke-WebRequest 'https://go.microsoft.com/fwlink/p/?LinkId=2124703' -OutFile $setup
    Start-Process $setup -ArgumentList '/silent', '/install' -Wait
}
Write-Host ("WebView2 runtime: " + (Get-ItemProperty $runtime -ErrorAction SilentlyContinue).pv)

$env:GM_TRACE = '1'
$env:GM_TRACE_QUIT_AFTER = '240'
$app = Start-Process $exe -PassThru
try {
    Check 'window appears' (Wait-Until { (Win) -ne [IntPtr]::Zero -and [W]::IsWindowVisible((Win)) } 20)
    $h = Win
    Check 'page loads' (Wait-Until { (Trace-Lines) -match 'navigation completed: ok=1' } 60)
    $ready = Wait-Until { (Trace-Lines) -match 'page chrome: .*splash=0' } 30
    Check 'page reports its header' $ready
    Start-Sleep -Seconds 3   # 창 단추는 조금 뒤에 나타난다
    [W]::SetForegroundWindow($h) | Out-Null
    Shot '1-started'

    # 머리말의 빈 곳을 끌어 창 옮기기
    $chrome = (Trace-Lines | Where-Object { $_ -match 'page chrome: ' } | Select-Object -Last 1)
    Write-Host "last: $chrome"
    $spans = @()
    if ($chrome -match 'spans=([0-9,]+)') { $spans = $Matches[1].Split(',') | ForEach-Object { [int]$_ } }
    if ($spans.Count -ge 2) {
        $before = Rect $h
        Drag (At $h ([int](($spans[0] + $spans[1]) / 2)) 20) 60 40
        $after = Rect $h
        Check 'drag header moves window' (($after.L - $before.L) -ge 40 -and ($after.T - $before.T) -ge 25) "dx=$($after.L - $before.L) dy=$($after.T - $before.T)"
    } else {
        Check 'header has an empty span to drag' $false
    }

    # 맨 위 가장자리로 크기 조절
    $before = Rect $h
    Drag (At $h 300 1) 0 30
    $after = Rect $h
    Check 'top edge resizes window' (($after.T - $before.T) -ge 20 -and $after.B -eq $before.B) "top $($before.T) -> $($after.T)"

    # 창 단추
    Click (At $h -45 15)
    Check 'maximize button' (Wait-Until { [W]::IsZoomed($h) } 5)
    Start-Sleep -Seconds 1
    Shot '2-maximized'
    Click (At $h -45 15)
    Check 'restore button' (Wait-Until { -not [W]::IsZoomed($h) } 5)
    Start-Sleep -Seconds 1
    Move-To (At $h -15 15); Start-Sleep -Seconds 1
    Shot '3-hover-close'
    Click (At $h -75 15)
    Check 'minimize button' (Wait-Until { [W]::IsIconic($h) } 5)
    [W]::ShowWindow($h, 9) | Out-Null   # SW_RESTORE
    Start-Sleep -Seconds 1
    [W]::SetForegroundWindow($h) | Out-Null
    Click (At $h -15 15)
    Check 'close button hides to tray' (Wait-Until { -not [W]::IsWindowVisible($h) } 5)
    Check 'still running in tray' (-not $app.HasExited)

    # 한 번 더 실행하면 실행 중인 앱의 창이 다시 열린다
    Start-Process $exe -Wait
    Check 'second launch shows the window' (Wait-Until { [W]::IsWindowVisible($h) } 5)
    Start-Sleep -Seconds 1
    Shot '4-reopened'

    # --quit 으로 끝내기
    Start-Process $exe -ArgumentList '--quit' -Wait
    Check '--quit ends the app' (Wait-Until { $app.HasExited } 10)
} finally {
    if (-not $app.HasExited) { Shot '9-leftover'; $app.Kill() }
    Write-Host '--- trace'
    Trace-Lines | ForEach-Object { Write-Host $_ }
    if (Test-Path $traceFile) { Copy-Item $traceFile (Join-Path $out 'trace.log') }
}

$prefs = Join-Path $root 'Data\shared_preferences.json'
Check 'settings saved in Data' (Test-Path $prefs)
if (Test-Path $prefs) { Write-Host (Get-Content $prefs -Raw) }
Check 'profile saved in Data' (Test-Path (Join-Path $root 'Data\WebView2'))

if ($script:failed) { throw "$($script:failed) check(s) failed" }
Write-Host 'smoke test passed'
