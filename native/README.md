# Google 메시지 웹 — Windows 앱

[Google 메시지 웹 버전](https://messages.google.com/web/)을 WebView2 로 감싼 Windows 앱입니다(C++, Win32 + WebView2).
Google 계정 로그인은 WebView 안에서 그대로 진행됩니다.
실행 파일 하나(`GoogleMessagesWeb.exe`)로 되어 있고, 설정과 로그인 정보는 그 옆의 `Data` 폴더에 둡니다(포터블).

```
GoogleMessagesWeb-Portable\
  GoogleMessagesWeb.exe   프로그램
  Data\                   설정(shared_preferences.json)과 로그인 정보(WebView2 프로필)
```

- 설치가 필요 없습니다. 폴더째 옮기면 로그인 상태도 함께 옮겨집니다.
- Microsoft Edge WebView2 런타임이 필요합니다 (Windows 11 과 최신 Windows 10 에는 들어 있습니다).
- `Data` 폴더를 만들 수 없는 곳(읽기 전용 매체 등)에서는 `%APPDATA%\com.chowonki\google_messages_web` 을 씁니다.
- 예전(1.5 까지의 Flutter) 포터블 버전을 쓰던 폴더에 그대로 덮어쓰면 설정과 로그인이 이어집니다
  (설정 파일 이름·모양과 WebView2 프로필 위치가 같습니다). 남은 `App` 폴더는 지워도 됩니다.
- Windows 알림을 위한 시작 메뉴 바로 가기와, 트레이 메뉴에서 자동 실행을 켰을 때의 레지스트리 값은 PC 쪽에 남습니다.
- 예전 Flutter 앱(설치본·포터블)과 동시에 실행되지는 않습니다(먼저 켠 쪽이 열립니다).

## 기능

- **트레이**: 닫기 버튼으로 트레이에 숨기기, Windows 시작 시 자동 실행, 항상 위에 표시. 메뉴 맨 아래에 앱 버전 표시
- **부드러운 스크롤**: 휠 스크롤을 미끄러지듯 움직이게 함(`--enable-smooth-scrolling`)
- **알림**: 웹 알림을 Windows 알림으로 표시, 클릭하면 해당 대화 열기
- **작업 표시줄**: 안 읽은 개수 배지, 새 알림 시 깜빡임
- **우클릭 메뉴**: 대화 목록·말풍선·대화 상단 막대를 우클릭하면 그 항목의 ⋮ 메뉴를 마우스 위치에 표시
- **라이브 텍스트**
  - 말풍선 글과 이미지 속 글자에서 전화번호·계좌번호·인증번호·이메일·운송장 번호를 인식해 표시, 클릭하면 복사
  - 이미지 속 글자는 드래그로 선택 가능. 이미지 글자는 확대 보기에서만 읽고, 대화 안의 미리보기 이미지는 읽지 않음
  - 이미지 글자 인식은 Windows 내장 OCR(`Windows.Media.Ocr`)로 이 컴퓨터 안에서만 처리
- **연락처 번호**: 저장된 연락처는 이름 아래에 전화번호를 함께 표시 (대화 목록, 대화 머리말)
- **이미지 확대 보기**: 휠(확대/축소), 더블클릭(2.5배 ↔ 원래 크기), 끌기(이동), `+` `-` `0` 키
  - 아래 막대의 **텍스트 인식** 단추(`T` 키)를 누르면 이미지를 어둡게 하고 글자 줄만 강조 표시. 이때만 글자 선택·번호 복사가 되고, 안 누르면 일반 이미지 보기
- **창 단추**: 제목 표시줄을 따로 두지 않고 최소화·최대화·닫기 단추를 화면 머리말 위에 바로 얹음.
  Google 메시지의 테마(밝게·어둡게·시스템 기본값·고대비)를 따라 단추와 창 테두리 색이 바뀌고, 머리말의 빈 곳을
  끌면 창이 움직이며 두 번 누르면 최대화됨
- **Windows 11**: 다크 모드를 따르는 트레이 메뉴, 링크 주소 미리보기(상태 표시줄) 숨김
- **하드웨어 가속**: 화면을 GPU 로 그린다(기본). 그래픽 드라이버 문제로 화면이 깨지거나 깜빡이면
  트레이 메뉴의 "하드웨어 가속 사용"을 끈다(바꾸면 앱이 다시 시작된다)
- **복구**: WebView2 가 도중에 끝나거나 페이지가 응답하지 않으면 스스로 다시 띄운다

## 구조

| 경로 | 내용 |
|---|---|
| `src/main.cpp` | 창·트레이·배지·자동 실행·한 번만 실행, WebView2 설정과 페이지 연결 |
| `src/core.cpp` | Windows API 를 쓰지 않는 부분: JSON, 주소 판별, 안 읽은 개수 읽기 등 |
| `src/ocr.cpp` | 이미지 글자 인식 (Windows 내장 OCR 을 앱 안에서 직접 부른다) |
| `src/toast.cpp` | Windows 알림과 시작 메뉴 바로 가기 (`third_party/wintoast` 사용) |
| `js/host.js` | 페이지 ↔ 앱 연결, 창 단추(최소화·최대화·닫기), 머리말을 끌어 창 옮기기, 위쪽 가장자리 크기 조절 |
| `js/theme.js` | 머리말 색·높이 → 창 단추, 머리말의 빈 구간 알리기 |
| `js/notification.js` | 웹 알림 → 앱 |
| `js/context_menu.js` | 우클릭 → ⋮ 메뉴 |
| `js/live_text.js` | 라이브 텍스트, 이미지 확대 보기 |
| `js/contact_number.js` | 저장된 연락처 이름 아래에 전화번호 표시 |
| `res/` | 앱·트레이·배지 아이콘 |
| `VERSION` | 앱 버전 |
| `test/core_test.cpp` | `core.cpp` 테스트 |
| `test/smoke.ps1` | 빌드한 앱을 띄워 창 단추·끌기·크기 조절·한 번만 실행을 확인 (Actions 에서 실행) |

- 창 단추와 손잡이는 `host.js` 가 페이지 안에 그리고 마우스 위치로 판단합니다.
  실제 동작(최소화, 이동, 크기 조절)만 앱에 요청합니다.
- 페이지 스크립트는 Flutter 시절의 `window.flutter_inappwebview.callHandler(…)` 를 그대로 부릅니다.
  `host.js` 가 이것을 WebView2 메시지로 바꿔 줍니다.
- 알림 바로 가기가 다른 곳(옮기기 전의 폴더, 예전 앱)을 가리키면 지금 실행 중인 파일로 고칩니다.
- 우클릭 메뉴와 라이브 텍스트는 Google 메시지 웹의 화면 구조(요소 이름)에 기대고 있어, Google 이 화면을
  바꾸면 `js/` 의 선택자를 고쳐야 할 수 있습니다.

## 빌드

필요한 것: Visual Studio 2022(C++ 데스크톱 개발), CMake 3.20 이상. WebView2 SDK 는 CMake 가 NuGet 에서 받습니다.

```powershell
powershell -ExecutionPolicy Bypass -File native\build.ps1
```

결과는 `native\dist\GoogleMessagesWeb-Portable-<버전>.zip` 입니다. 버전은 `native/VERSION` 을 따릅니다.
`native/` 가 바뀌어 올라오면 `Windows (C++)` 워크플로가 같은 zip 을 만들고 앱을 띄워 확인한 뒤 Actions 화면에 올립니다.

`core.cpp` 테스트는 Windows 가 아니어도 돌릴 수 있습니다.

```bash
cmake -S native -B native/build && cmake --build native/build && ctest --test-dir native/build
```

## 릴리스

GitHub Actions 가 빌드·확인·게시까지 합니다. 개발 PC에서 할 일은 없습니다.

1. `native/VERSION` 의 버전을 올린다.
2. `.github/release-notes.md` 에 이번 릴리스 설명을 쓴다.
3. main 에 합친다. `Release` 워크플로가 포터블 zip 을 빌드하고, 앱을 실제로 띄워 확인한 뒤
   `v<버전>` 릴리스로 `GoogleMessagesWeb-Portable-<버전>.zip` 을 게시한다.

이미 게시된 버전이면 건너뛰고, 빌드나 확인이 실패하면 게시하지 않습니다.
Actions 화면에서 `Release` 를 수동으로 실행해도 됩니다. 이때 브랜치는 main 이어야 합니다
(다른 브랜치를 고르면 아무것도 게시하지 않고 끝납니다).

## 참고

- 실행 중인 앱은 `GoogleMessagesWeb.exe --quit` 으로 끝낼 수 있습니다.
- 환경 변수 `GM_TRACE=1` 로 실행하면 임시 폴더의 `gm_web_trace.log` 에 단계별 시간(ms)이 남습니다.
  `GM_TRACE_QUIT_AFTER=<초>` 를 함께 주면 그 시간 뒤에 스스로 끝납니다.
- 안 읽은 개수 배지는 페이지 제목의 `(3)` 같은 표기를 읽습니다.
- 연락처 번호는 Google 메시지가 이 컴퓨터에 저장해 두는 연락처 캐시에서 읽습니다. 캐시에 아직 없는 연락처는
  번호가 표시되지 않습니다.
