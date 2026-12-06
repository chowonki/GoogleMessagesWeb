# Google 메시지 웹 — Windows 네이티브(C++) 앱

[`webview/`](../webview/)의 Flutter 앱과 같은 기능을 Win32 + WebView2 로 직접 구현한 Windows 앱입니다.
실행 파일 하나(`GoogleMessagesWeb.exe`)로 되어 있고, 설정과 로그인 정보는 그 옆의 `Data` 폴더에 둡니다(포터블).

```
GoogleMessagesWeb-Portable\
  GoogleMessagesWeb.exe   프로그램
  Data\                   설정(shared_preferences.json)과 로그인 정보(WebView2 프로필)
```

- 설치가 필요 없습니다. 폴더째 옮기면 로그인 상태도 함께 옮겨집니다.
- Microsoft Edge WebView2 런타임이 필요합니다 (Windows 11 과 최신 Windows 10 에는 들어 있습니다).
- `Data` 폴더를 만들 수 없는 곳(읽기 전용 매체 등)에서는 `%APPDATA%\com.chowonki\google_messages_web` 을 씁니다.
- Flutter 포터블 버전을 쓰던 폴더에 그대로 덮어쓰면 설정과 로그인이 이어집니다
  (설정 파일 이름·모양과 WebView2 프로필 위치가 같습니다). 남은 `App` 폴더는 지워도 됩니다.
- Windows 알림을 위한 시작 메뉴 바로 가기와, 트레이 메뉴에서 자동 실행을 켰을 때의 레지스트리 값은 PC 쪽에 남습니다.
- Flutter 앱(설치본·포터블)과 동시에 실행되지는 않습니다(먼저 켠 쪽이 열립니다).

기능은 [webview/README.md](../webview/README.md)의 Windows 항목과 같습니다.

## 구조

| 경로 | 내용 |
|---|---|
| `src/main.cpp` | 창·트레이·배지·자동 실행·한 번만 실행, WebView2 설정과 페이지 연결 |
| `src/core.cpp` | Windows API 를 쓰지 않는 부분: JSON, 주소 판별, 안 읽은 개수 읽기 등 |
| `src/ocr.cpp` | 이미지 글자 인식 (Windows 내장 OCR 을 앱 안에서 직접 부른다) |
| `src/toast.cpp` | Windows 알림과 시작 메뉴 바로 가기 (`packages/local_notifier/windows/wintoastlib` 사용) |
| `js/host.js` | 페이지 ↔ 앱 연결, 창 단추(최소화·최대화·닫기), 머리말을 끌어 창 옮기기, 위쪽 가장자리 크기 조절 |
| `../webview/assets/js/` | 나머지 페이지 스크립트. Flutter(macOS) 앱과 같은 파일을 그대로 넣는다 |
| `test/core_test.cpp` | `core.cpp` 테스트 |
| `test/smoke.ps1` | 빌드한 앱을 띄워 창 단추·끌기·크기 조절·한 번만 실행을 확인 (Actions 에서 실행) |

Flutter 앱과 달라진 점:

- 창 단추와 손잡이를 앱이 페이지 위에 덧그리지 않고, `host.js` 가 페이지 안에 그리고 마우스 위치로 판단합니다.
  실제 동작(최소화, 이동, 크기 조절)만 앱에 요청합니다.
- 페이지 스크립트는 `window.flutter_inappwebview.callHandler(…)` 를 그대로 부릅니다. `host.js` 가 이것을
  WebView2 메시지로 바꿔 줍니다.
- 이미지 글자 인식에 보조 프로그램을 따로 두지 않고 앱 안에서 처리합니다.
- 알림 바로 가기가 다른 곳(옮기기 전의 폴더, 예전 앱)을 가리키면 지금 실행 중인 파일로 고칩니다.

## 빌드

필요한 것: Visual Studio 2022(C++ 데스크톱 개발), CMake 3.20 이상. WebView2 SDK 는 CMake 가 NuGet 에서 받습니다.

```powershell
powershell -ExecutionPolicy Bypass -File native\build.ps1
```

결과는 `native\dist\GoogleMessagesWeb-Portable-<버전>.zip` 입니다. 버전은 `webview/pubspec.yaml` 의 `version` 을 따릅니다.
`native/` 나 페이지 스크립트가 바뀌어 올라오면 `Windows (C++)` 워크플로가 같은 zip 을 만들고 앱을 띄워 확인한 뒤 Actions 화면에 올립니다.
릴리스에 올라가는 Windows 파일도 이 워크플로가 만듭니다 ([릴리스 방법](../webview/README.md#릴리스)).

`core.cpp` 테스트는 Windows 가 아니어도 돌릴 수 있습니다.

```bash
cmake -S native -B native/build && cmake --build native/build && ctest --test-dir native/build
```

## 참고

- 실행 중인 앱은 `GoogleMessagesWeb.exe --quit` 으로 끝낼 수 있습니다.
- 환경 변수 `GM_TRACE=1` 로 실행하면 임시 폴더의 `gm_web_trace.log` 에 단계별 시간(ms)이 남습니다.
  `GM_TRACE_QUIT_AFTER=<초>` 를 함께 주면 그 시간 뒤에 스스로 끝납니다.
