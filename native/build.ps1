# Windows 네이티브(C++) 앱을 빌드해 포터블 묶음을 만든다.
#   native\dist\GoogleMessagesWeb-Portable\
#     GoogleMessagesWeb.exe   프로그램 (이 파일 하나가 전부다)
#     Data\                   설정·로그인 정보 (처음에는 비어 있다)
#   native\dist\GoogleMessagesWeb-Native-Portable-<버전>.zip
# 필요한 것: Visual Studio 2022 (C++ 데스크톱 개발), CMake 3.20 이상.
#   native\build.ps1            빌드 + 테스트 + zip
#   native\build.ps1 -Arch arm64
param(
    [ValidateSet('x64', 'arm64')][string]$Arch = 'x64'
)
$ErrorActionPreference = 'Stop'
$native = $PSScriptRoot
$repo = Split-Path $native -Parent
$build = Join-Path $native "build\$Arch"

function Invoke-Step([string]$name, [scriptblock]$body) {
    Write-Host "== $name" -ForegroundColor Cyan
    & $body
    if ($LASTEXITCODE -ne 0) { throw "$name 실패 (exit $LASTEXITCODE)" }
}

Invoke-Step 'Configure' { cmake -S $native -B $build -A $Arch }
Invoke-Step 'Build' { cmake --build $build --config Release }
if ($Arch -eq 'x64') {
    Invoke-Step 'Test' { ctest --test-dir $build -C Release --output-on-failure }
}

$exe = Join-Path $build 'Release\GoogleMessagesWeb.exe'
if (-not (Test-Path $exe)) { throw "빌드 결과가 없습니다: $exe" }
$version = (Select-String -Path (Join-Path $repo 'webview\pubspec.yaml') -Pattern '^version:\s*([0-9.]+)').Matches[0].Groups[1].Value

$dist = Join-Path $native 'dist'
$root = Join-Path $dist 'GoogleMessagesWeb-Portable'
if (Test-Path $root) { Remove-Item -Recurse -Force $root }
New-Item -ItemType Directory -Force $root, (Join-Path $root 'Data') | Out-Null
Copy-Item $exe $root

$suffix = if ($Arch -eq 'x64') { '' } else { "-$Arch" }
$zip = Join-Path $dist "GoogleMessagesWeb-Native-Portable-$version$suffix.zip"
if (Test-Path $zip) { Remove-Item -Force $zip }
Add-Type -AssemblyName System.IO.Compression.FileSystem
# 폴더째 넣는다 (빈 Data 폴더도 들어간다)
[System.IO.Compression.ZipFile]::CreateFromDirectory(
    $root, $zip, [System.IO.Compression.CompressionLevel]::Optimal, $true)
Write-Host ("Built {0} ({1:N0} KB)" -f $zip, ((Get-Item $zip).Length / 1KB))
