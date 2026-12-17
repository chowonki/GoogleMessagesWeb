#include "toast.h"

// 알림은 WinToast 라이브러리로 띄운다 (third_party/wintoast)
#include "wintoastlib.h"

#include <deque>
#include <vector>

using namespace WinToastLib;

namespace gm {
namespace {

class ClickHandler : public IWinToastHandler {
 public:
  ClickHandler(HWND window, UINT message, WPARAM tag)
      : window_(window), message_(message), tag_(tag) {}

  // 알림은 다른 스레드에서 알려 오므로 창에 메시지로 넘긴다
  void toastActivated() const override { ::PostMessageW(window_, message_, tag_, 0); }
  void toastActivated(int) const override { ::PostMessageW(window_, message_, tag_, 0); }
  void toastDismissed(WinToastDismissalReason) const override {}
  void toastFailed() const override {}

 private:
  HWND window_;
  UINT message_;
  WPARAM tag_;
};

std::wstring ProgramsFolder() {
  WCHAR appdata[MAX_PATH] = {};
  const DWORD n = ::GetEnvironmentVariableW(L"APPDATA", appdata, MAX_PATH);
  if (n == 0 || n >= MAX_PATH) return L"";
  return std::wstring(appdata) + L"\\Microsoft\\Windows\\Start Menu\\Programs\\";
}

const wchar_t* FileName(const wchar_t* path) {
  const wchar_t* slash = wcsrchr(path, L'\\');
  return slash ? slash + 1 : path;
}

// 알림 바로 가기(<앱 이름>.lnk)가 지금 실행 중인 이 파일을 가리키게 한다.
// 포터블 폴더를 옮겼거나 예전(Flutter) 앱이 만든 바로 가기가 남아 있으면 다른 곳을 가리키는데,
// 그러면 알림과 작업 표시줄의 아이콘이 비거나 시작 메뉴에서 예전 앱이 열린다.
void PointShortcutHere(const std::wstring& app_name, const std::wstring& exe) {
  const std::wstring folder = ProgramsFolder();
  if (folder.empty()) return;
  const std::wstring link = folder + app_name + L".lnk";
  if (::GetFileAttributesW(link.c_str()) == INVALID_FILE_ATTRIBUTES) return;

  ComPtr<IShellLinkW> shell_link;
  if (FAILED(::CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                IID_PPV_ARGS(&shell_link)))) {
    return;
  }
  ComPtr<IPersistFile> file;
  if (FAILED(shell_link.As(&file))) return;
  if (FAILED(file->Load(link.c_str(), STGM_READWRITE))) return;
  WCHAR target[MAX_PATH] = {};
  shell_link->GetPath(target, MAX_PATH, nullptr, SLGP_RAWPATH);
  if (_wcsicmp(target, exe.c_str()) == 0) return;

  const std::wstring dir = exe.substr(0, exe.find_last_of(L'\\'));
  if (FAILED(shell_link->SetPath(exe.c_str()))) return;
  shell_link->SetArguments(L"");
  shell_link->SetWorkingDirectory(dir.c_str());
  shell_link->SetIconLocation(exe.c_str(), 0);
  file->Save(link.c_str(), TRUE);
}

// 지워진 예전 앱을 가리키는 시작 메뉴 바로 가기를 지운다. Windows 가 그것을 우리 바로 가기와
// 한데 묶어, 작업 표시줄과 알림에 빈 아이콘이 보이게 되기 때문이다.
// 시작 메뉴 프로그램 폴더의 맨 위만 보고, 이 앱의 실행 파일 이름인데 없는 파일을 가리키는 것만 지운다.
void RemoveDeadShortcuts(const std::wstring& exe) {
  const std::wstring folder = ProgramsFolder();
  if (folder.empty()) return;
  const wchar_t* const names[] = {FileName(exe.c_str()),
                                  L"google_messages_web.exe"};

  std::vector<std::wstring> dead;
  WIN32_FIND_DATAW found;
  HANDLE find = ::FindFirstFileW((folder + L"*.lnk").c_str(), &found);
  if (find == INVALID_HANDLE_VALUE) return;
  do {
    if (found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) continue;
    const std::wstring link = folder + found.cFileName;
    ComPtr<IShellLinkW> shell_link;
    if (FAILED(::CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&shell_link)))) {
      continue;
    }
    ComPtr<IPersistFile> file;
    if (FAILED(shell_link.As(&file))) continue;
    if (FAILED(file->Load(link.c_str(), STGM_READ))) continue;
    WCHAR target[MAX_PATH] = {};
    if (FAILED(shell_link->GetPath(target, MAX_PATH, nullptr, SLGP_RAWPATH)) ||
        target[0] == L'\0') {
      continue;
    }
    bool ours = false;
    for (const wchar_t* name : names) {
      if (_wcsicmp(FileName(target), name) == 0) ours = true;
    }
    if (!ours) continue;
    if (::GetFileAttributesW(target) != INVALID_FILE_ATTRIBUTES) continue;
    dead.push_back(link);
  } while (::FindNextFileW(find, &found));
  ::FindClose(find);

  for (const auto& link : dead) ::DeleteFileW(link.c_str());
}

}  // namespace

bool ToastInit(const std::wstring& app_name) {
  if (!WinToast::isCompatible()) return false;
  WCHAR exe[MAX_PATH] = {};
  const DWORD n = ::GetModuleFileNameW(nullptr, exe, MAX_PATH);
  if (n > 0 && n < MAX_PATH) PointShortcutHere(app_name, exe);

  // 앱 이름을 앱 ID 로 쓴다 (Flutter 앱과 같다: 알림 설정과 바로 가기가 이어진다)
  WinToast::instance()->setAppName(app_name);
  WinToast::instance()->setAppUserModelId(app_name);
  // 바로 가기가 없으면 만든다
  WinToast::instance()->setShortcutPolicy(WinToast::SHORTCUT_POLICY_REQUIRE_CREATE);
  const bool ok = WinToast::instance()->initialize();
  if (n > 0 && n < MAX_PATH) RemoveDeadShortcuts(exe);
  return ok;
}

void ToastShow(const std::wstring& title, const std::wstring& body, HWND window,
               UINT click_message, WPARAM tag) {
  if (!WinToast::instance()->isInitialized()) return;
  WinToastTemplate toast(WinToastTemplate::Text02);
  toast.setTextField(title, WinToastTemplate::FirstLine);
  toast.setTextField(body, WinToastTemplate::SecondLine);
  // 알림을 띄우면 WinToast 가 handler 를 맡아 지운다
  const INT64 id =
      WinToast::instance()->showToast(toast, new ClickHandler(window, click_message, tag));
  if (id < 0) return;
  // WinToast 는 띄운 알림을 모두 붙잡아 둔다: 오래 켜 두면 끝없이 쌓이므로 최근 것만 둔다.
  // (페이지도 최근 알림 50개만 기억해, 그보다 오래된 알림은 눌러도 그 대화를 열 수 없다)
  static std::deque<INT64> recent;
  recent.push_back(id);
  while (recent.size() > 50) {
    WinToast::instance()->forget(recent.front());
    recent.pop_front();
  }
}

}  // namespace gm
