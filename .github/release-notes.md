## 바뀐 점

- **Windows 앱을 새로 만들었습니다.** Flutter 대신 C++(Win32 + WebView2)로 다시 만들어, 실행 파일 하나(약 0.6 MB)로 되어 있습니다. 기능은 이전과 같습니다(트레이, 알림, 작업 표시줄 배지, 우클릭 메뉴, 라이브 텍스트, 연락처 번호, 이미지 확대 보기, 창 단추).
- **Windows 는 포터블 버전만 제공합니다.** 설치 파일(exe)과 MSI 는 더 만들지 않습니다.
- macOS 앱은 기능이 바뀌지 않았습니다.

## 설치

- **Windows (x64):** `GoogleMessagesWeb-Portable-1.6.0.zip`의 압축을 모두 푼 뒤 `GoogleMessagesWeb.exe`를 실행하세요. 설정과 로그인 정보는 그 옆의 `Data` 폴더에 저장되며, 폴더째 옮기면 로그인 상태도 함께 옮겨집니다. Microsoft Edge WebView2 런타임이 필요합니다(Windows 11 에는 들어 있습니다).
  - 이전 포터블 버전을 쓰셨다면, 이전 폴더의 `Data` 폴더를 새 폴더로 옮기면 로그인 상태가 유지됩니다.
  - 이전에 설치 파일(exe·MSI)로 설치하셨다면 자동으로 바뀌지 않습니다. 이전 버전을 제거한 뒤 포터블 버전을 쓰세요. 휴대폰과 다시 연결(QR 코드)해야 합니다.
  - 트레이 메뉴에서 자동 실행을 켜면 그 설정은 PC에 남습니다.
- **macOS (Apple Silicon 및 Intel):** `GoogleMessagesWeb-1.6.0.dmg`를 사용하세요.
