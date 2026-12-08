## 바뀐 점

- **Windows 검은 화면 수정:** 화면을 그리는 WebView2 가 도중에 끝나면(그래픽 드라이버 문제, 절전 뒤 등) 다시 시작할 때까지 빈 화면(다크 모드에서는 검은 화면)에서 멈추던 문제를 고쳤습니다. 이제 스스로 화면을 다시 띄웁니다. 짧은 시간에 계속 되풀이되면 트레이 메뉴의 '하드웨어 가속 사용'을 꺼 보라고 알려 드립니다.
- **Windows 페이지 멈춤:** 페이지가 응답하지 않으면 다시 불러옵니다.

## 설치

- **Windows (x64):** `GoogleMessagesWeb-Portable-1.6.1.zip`의 압축을 푼 뒤 `GoogleMessagesWeb.exe`를 실행하세요. 이전 버전을 쓰고 계셨다면 앱을 종료하고 이전 폴더의 `GoogleMessagesWeb.exe`만 새 파일로 바꾸면 됩니다(`Data` 폴더는 그대로 두세요). Microsoft Edge WebView2 런타임이 필요합니다(Windows 11 에는 들어 있습니다).
- **macOS (Apple Silicon 및 Intel):** `GoogleMessagesWeb-1.6.1.dmg`를 사용하세요. (macOS 는 바뀐 점이 없습니다)
