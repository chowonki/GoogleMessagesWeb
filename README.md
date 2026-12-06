# Google 메시지 웹 (데스크톱 앱)

[Google 메시지 웹 버전](https://messages.google.com/web/)을 Windows·macOS 데스크톱 앱으로 감싼 프로그램입니다.

| 경로 | 내용 |
|---|---|
| [`native/`](native/) | Windows 앱 (C++, Win32 + WebView2). 설치 없이 쓰는 포터블 버전. [native/README.md](native/README.md) 참고 |
| [`webview/`](webview/) | macOS 앱 (Flutter). 기능 설명과 릴리스 방법도 여기에: [webview/README.md](webview/README.md) |
| `packages/local_notifier` | 알림 패키지 사본. macOS 앱이 쓰고, Windows 앱은 그 안의 WinToast 를 쓴다 |

libgm(Go) 기반이던 이전 앱(v1.0.14 까지)은 저장소 기록에 남아 있습니다.
