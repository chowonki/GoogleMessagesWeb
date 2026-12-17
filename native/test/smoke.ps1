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
function Double-Click($p) {
    Move-To $p; Start-Sleep -Milliseconds 300
    foreach ($flag in 2, 4, 2, 4) { [W]::mouse_event($flag, 0, 0, 0, [UIntPtr]::Zero); Start-Sleep -Milliseconds 60 }
    Start-Sleep -Milliseconds 300
}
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
        # (왼쪽으로 옮긴다: 오른쪽으로 옮기면 창 단추가 화면 밖으로 나가 누를 수 없다)
        $before = Rect $h
        Drag (At $h ([int](($spans[0] + $spans[1]) / 2)) 20) -60 40
        $after = Rect $h
        Check 'drag header moves window' (($before.L - $after.L) -ge 40 -and ($after.T - $before.T) -ge 25) "dx=$($after.L - $before.L) dy=$($after.T - $before.T)"

        # 머리말을 두 번 누르면 최대화, 다시 두 번 누르면 원래대로
        Double-Click (At $h ([int](($spans[0] + $spans[1]) / 2)) 20)
        Check 'double-click header maximizes' (Wait-Until { [W]::IsZoomed($h) } 5)
        Start-Sleep -Seconds 1
        Double-Click (At $h ([int](($spans[0] + $spans[1]) / 2)) 20)
        Check 'double-click header restores' (Wait-Until { -not [W]::IsZoomed($h) } 5)
        Start-Sleep -Seconds 1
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

    $saved = Rect $h

    # 한 번 더 실행하면 실행 중인 앱의 창이 다시 열린다
    Start-Process $exe -Wait
    Check 'second launch shows the window' (Wait-Until { [W]::IsWindowVisible($h) } 5)
    Start-Sleep -Seconds 1
    Shot '4-reopened'

    # WebView 의 프로세스가 죽어도 빈 화면에 멈추지 않고 페이지가 다시 뜬다
    function Loaded { @(Trace-Lines | Where-Object { $_ -match 'navigation completed: ok=1' }).Count }
    function WebViewProcs([string]$type) {
        Get-CimInstance Win32_Process -Filter "Name='msedgewebview2.exe'" | Where-Object {
            $cmd = "$($_.CommandLine)"
            if ($type) { $cmd -match "--type=$type" } else { $cmd -ne '' -and $cmd -notmatch '--type=' }
        }
    }
    $n = Loaded
    WebViewProcs 'renderer' | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
    Check 'page reloads after renderer dies' (Wait-Until { (Loaded) -gt $n } 30)
    $n = Loaded
    $browsers = @(WebViewProcs '')
    Check 'found the WebView browser process' ($browsers.Count -gt 0)
    $browsers | ForEach-Object { Stop-Process -Id $_.ProcessId -Force -ErrorAction SilentlyContinue }
    Check 'webview recreated after browser process dies' (Wait-Until { (Trace-Lines) -match 'webview: recreate' } 20)
    Check 'page loads again after browser process dies' (Wait-Until { (Loaded) -gt $n } 60)
    Check 'app still running' (-not $app.HasExited)
    Start-Sleep -Seconds 2
    [W]::SetForegroundWindow($h) | Out-Null
    Shot '4b-recovered'

    # --quit 으로 끝내기
    Start-Process $exe -ArgumentList '--quit' -Wait
    Check '--quit ends the app' (Wait-Until { $app.HasExited } 10)
} finally {
    if (-not $app.HasExited) { Shot '9-leftover'; $app.Kill() }
    Write-Host '--- trace'
    Trace-Lines | ForEach-Object { Write-Host $_ }
}

# 다시 실행하면 창이 같은 자리에 뜬다. 페이지를 불러오지 못하면 오류 화면이 뜨고,
# 거기서도 창 단추가 동작한다 (없는 주소로 시작해 본다).
if (Test-Path $traceFile) { Move-Item $traceFile (Join-Path $out 'trace-1.log') -Force }
$env:GM_TRACE_URL = 'https://gm-smoke-test-no-such-host.google.com/'
$app = Start-Process $exe -PassThru
try {
    Check 'window appears again' (Wait-Until { (Win) -ne [IntPtr]::Zero -and [W]::IsWindowVisible((Win)) } 20)
    $h = Win
    $r = Rect $h
    Check 'window position restored' ([Math]::Abs($r.L - $saved.L) -le 2 -and [Math]::Abs($r.T - $saved.T) -le 2 -and [Math]::Abs($r.R - $saved.R) -le 2 -and [Math]::Abs($r.B - $saved.B) -le 2) "$($saved.L),$($saved.T),$($saved.R),$($saved.B) -> $($r.L),$($r.T),$($r.R),$($r.B)"
    Check 'failed load is detected' (Wait-Until { (Trace-Lines) -match 'navigation completed: ok=0' } 60)
    Check 'failed load is retried automatically' (Wait-Until { (Trace-Lines) -match 'load error: retrying' } 15)
    $shown = Wait-Until { ((Trace-Lines) -join "`n") -match '(?s)navigation completed: ok=0.*page chrome: ' } 20
    Check 'error page talks to the app' $shown
    Start-Sleep -Seconds 2
    [W]::SetForegroundWindow($h) | Out-Null
    Move-To (At $h -15 15); Start-Sleep -Seconds 1
    Shot '5-error-page'
    Click (At $h -15 15)
    Check 'close button works on the error page' (Wait-Until { -not [W]::IsWindowVisible($h) } 5)
    Start-Process $exe -ArgumentList '--quit' -Wait
    Check '--quit ends the app again' (Wait-Until { $app.HasExited } 10)
} finally {
    if (-not $app.HasExited) { Shot '9-leftover-2'; $app.Kill() }
    Write-Host '--- trace'
    Trace-Lines | ForEach-Object { Write-Host $_ }
    if (Test-Path $traceFile) { Copy-Item $traceFile (Join-Path $out 'trace-2.log') -Force }
}

# 자동 실행처럼 창을 숨긴 채 시작했다가 트레이에서 열어도 페이지가 그려진다
Remove-Item $traceFile -ErrorAction SilentlyContinue
Remove-Item Env:GM_TRACE_URL -ErrorAction SilentlyContinue
$app = Start-Process $exe -ArgumentList '--hidden' -PassThru
try {
    Check 'hidden start loads the page' (Wait-Until { (Trace-Lines) -match 'navigation completed: ok=1' } 60)
    Check 'hidden start keeps the window hidden' (-not [W]::IsWindowVisible((Win)))
    Start-Sleep -Seconds 3
    Start-Process $exe -Wait
    Check 'window opens from hidden start' (Wait-Until { [W]::IsWindowVisible((Win)) } 5)
    Check 'page draws after opening from hidden start' (Wait-Until { (Trace-Lines) -match 'page chrome: .*splash=0' } 20)
    Start-Sleep -Seconds 2
    Shot '6-opened-from-hidden'
    Start-Process $exe -ArgumentList '--quit' -Wait
    Check '--quit ends the hidden-start app' (Wait-Until { $app.HasExited } 10)
} finally {
    if (-not $app.HasExited) { Shot '9-leftover-3'; $app.Kill() }
    Write-Host '--- trace'
    Trace-Lines | ForEach-Object { Write-Host $_ }
    if (Test-Path $traceFile) { Copy-Item $traceFile (Join-Path $out 'trace-3.log') -Force }
}

# 이미지 글자 인식: 글자를 그린 그림을 만들어 읽혀 본다
$ocrTest = Join-Path $native 'build\x64\Release\ocr_test.exe'
$png = Join-Path $out 'ocr-input.png'
$bmp = New-Object System.Drawing.Bitmap 640, 160
$g = [System.Drawing.Graphics]::FromImage($bmp)
$g.Clear([System.Drawing.Color]::White)
$font = New-Object System.Drawing.Font 'Arial', 40
$g.DrawString('Hello 010-1234-5678', $font, [System.Drawing.Brushes]::Black, 20, 40)
$bmp.Save($png); $g.Dispose(); $bmp.Dispose()
$ocr = (& $ocrTest $png | Out-String).Trim()
$ocrCode = $LASTEXITCODE
Write-Host "ocr: $ocr (exit $ocrCode)"
Check 'ocr returns a result' ($ocr -match '^\{"ok":(true|false)')
# 끝 코드 3 은 이 PC 에 OCR 언어가 없다는 뜻이다. 그 밖의 실패는 글자 인식이 고장 난 것이다.
if ($ocrCode -eq 3) {
    Write-Host 'SKIP  ocr reads the text  (no OCR language on this machine)' -ForegroundColor Yellow
} else {
    $text = ([regex]::Matches($ocr, '"t":"([^"]*)"') | ForEach-Object { $_.Groups[1].Value }) -join ''
    Check 'ocr reads the text' ($ocrCode -eq 0 -and $ocr -match '^\{"ok":true' -and
        $text -match '1234' -and $ocr -match '"w":640,"h":160') $text
}

$prefs = Join-Path $root 'Data\shared_preferences.json'
Check 'settings saved in Data' (Test-Path $prefs)
if (Test-Path $prefs) { Write-Host (Get-Content $prefs -Raw) }
Check 'profile saved in Data' (Test-Path (Join-Path $root 'Data\WebView2'))

if ($script:failed) { throw "$($script:failed) check(s) failed" }
Write-Host 'smoke test passed'
# (마지막으로 실행한 프로그램의 끝 코드(ocr_test 의 3 등)가 이 스크립트의 결과가 되지 않게 한다)
exit 0
