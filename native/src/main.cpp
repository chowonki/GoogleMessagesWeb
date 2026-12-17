// Google 메시지 웹 버전(https://messages.google.com/web/)을 WebView2 로 감싼 Windows 앱.
// (1.5 까지는 Flutter 로 만들었다. 설정 파일·프로필 위치·앱 ID 는 그때와 같게 둔다)
//
//   창      제목 표시줄 없이 페이지가 창 전체를 덮는다. 창 단추와 창 옮기기는 js/host.js 가
//           페이지 안에서 처리하고, 실제 동작(최소화·이동·크기 조절)만 여기서 한다.
//   데이터  실행 파일 옆의 Data 폴더 (포터블). 만들 수 없으면 %APPDATA% 를 쓴다.
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <windowsx.h>

#include <dwmapi.h>
#include <shellapi.h>
#include <shellscalingapi.h>
#include <shlobj.h>
#include <shobjidl.h>
#include <sddl.h>
#include <wrl.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string>
#include <thread>
#include <vector>

#include "WebView2.h"
#include "WebView2EnvironmentOptions.h"

#include "core.h"
#include "ocr.h"
#include "resource.h"
#include "toast.h"

using Microsoft::WRL::Callback;
using Microsoft::WRL::ComPtr;

namespace {

const wchar_t kAppName[] = L"Google 메시지";
const wchar_t kHomeUrl[] = L"https://messages.google.com/web/";
const wchar_t kWindowClass[] = L"GoogleMessagesWebWindow";
const wchar_t kProgressClass[] = L"GoogleMessagesWebProgress";

// 이미 실행 중인지 알아보는 표시와, 실행 중인 앱에 인자를 넘기는 통로.
// Flutter 앱과 같은 이름을 써서 두 앱이 동시에 뜨지 않게 한다.
const wchar_t kMutexName[] = L"google_messages_web_single_instance.win.mutex";
// 통로 이름에는 로그인 세션 번호를 붙인다 (뮤텍스처럼 사용자마다 따로 쓴다)
const wchar_t kPipePrefix[] = L"\\\\.\\pipe\\google_messages_web_single_instance";

const wchar_t kRunKey[] = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
const wchar_t kRunName[] = L"GoogleMessagesWeb";
// 작업 관리자(시작 앱)에서 켜고 끈 기록. 끄면 Run 값은 그대로 두고 여기에 꺼짐을 적는다.
const wchar_t kStartupApprovedKey[] =
    L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\StartupApproved\\Run";

// 창 단추 세 개의 너비 (host.js 의 BUTTON × 3). 페이지는 머리말 오른쪽 끝을 이만큼 비워 둔다.
const int kCaptionWidth = 90;

enum : UINT {
  WM_APP_TRAY = WM_APP + 1,   // 트레이 아이콘의 마우스 동작
  WM_APP_SECOND_INSTANCE,     // 앱이 한 번 더 실행됐다 (wParam: --quit 였는지)
  WM_APP_TOAST_CLICK,         // 알림을 눌렀다
  WM_APP_POST_JSON,           // 페이지에 보낼 메시지 (lParam: new std::wstring)
  WM_APP_HOST,                // 창 단추·끌기 (wParam: HostCommand)
  WM_APP_NAVIGATE,            // 주소 열기 (lParam: new std::wstring)
  WM_APP_UNAVAILABLE,         // WebView2 를 쓸 수 없다
  WM_APP_RECREATE,            // WebView 를 새로 만든다 (브라우저 프로세스가 끝났다)
};

enum HostCommand : WPARAM {
  kHostMinimize = 1,
  kHostToggleMaximize,
  kHostClose,
  kHostDrag,
  kHostResizeTop,
  kHostResizeTopLeft,
  kHostResizeTopRight,
};

enum : UINT_PTR {
  kTimerSaveBounds = 1,
  kTimerQuit = 2,
  kTimerProgress = 3,
  kTimerRecreate = 4,
  kTimerRetryLoad = 5,
  kTimerTray = 6,
  kTimerCreate = 7,
};

enum : UINT {
  kMenuShow = 1,
  kMenuReload,
  kMenuCloseToTray,
  kMenuAutostart,
  kMenuAlwaysOnTop,
  kMenuHardwareAcceleration,
  kMenuQuit,
};

// ───────── 문자열 · 파일 ─────────
std::wstring Widen(const std::string& s) {
  if (s.empty()) return L"";
  const int n = ::MultiByteToWideChar(CP_UTF8, 0, s.data(),
                                      static_cast<int>(s.size()), nullptr, 0);
  std::wstring w(static_cast<size_t>(n), L'\0');
  ::MultiByteToWideChar(CP_UTF8, 0, s.data(), static_cast<int>(s.size()), &w[0], n);
  return w;
}

std::string Narrow(const std::wstring& w) {
  if (w.empty()) return "";
  const int n = ::WideCharToMultiByte(CP_UTF8, 0, w.data(),
                                      static_cast<int>(w.size()), nullptr, 0,
                                      nullptr, nullptr);
  std::string s(static_cast<size_t>(n), '\0');
  ::WideCharToMultiByte(CP_UTF8, 0, w.data(), static_cast<int>(w.size()), &s[0],
                        n, nullptr, nullptr);
  return s;
}

/// WebView2 가 준 문자열을 받고 메모리를 돌려준다
std::wstring Take(LPWSTR text) {
  std::wstring s = text ? text : L"";
  ::CoTaskMemFree(text);
  return s;
}

bool ReadWholeFile(const std::wstring& path, std::string* out) {
  HANDLE file = ::CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr,
                              OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  out->clear();
  char buf[4096];
  DWORD n = 0;
  bool ok = true;
  for (;;) {
    if (!::ReadFile(file, buf, sizeof buf, &n, nullptr)) {
      ok = false;  // 도중에 읽지 못했다 (백신 검사 등으로 잠김)
      break;
    }
    if (n == 0) break;
    out->append(buf, n);
    if (out->size() > (1u << 20)) break;  // 설정 파일은 이렇게 클 수 없다
  }
  const DWORD error = ::GetLastError();
  ::CloseHandle(file);
  ::SetLastError(ok ? ERROR_SUCCESS : error);
  return ok;
}

/// 옆에 새로 쓴 뒤 바꿔치기한다 (쓰는 도중에 꺼져도 예전 파일이 남는다)
bool WriteWholeFile(const std::wstring& path, const std::string& text) {
  const std::wstring tmp = path + L".tmp";
  HANDLE file = ::CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  DWORD written = 0;
  const BOOL ok = ::WriteFile(file, text.data(), static_cast<DWORD>(text.size()),
                              &written, nullptr) &&
                  ::FlushFileBuffers(file);  // 바꿔치기 전에 디스크에 쓴다 (정전 대비)
  ::CloseHandle(file);
  if (!ok || written != text.size()) {
    ::DeleteFileW(tmp.c_str());
    return false;
  }
  return ::MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
}

std::wstring ExePath() {
  std::wstring path(MAX_PATH, L'\0');
  for (;;) {
    const DWORD n = ::GetModuleFileNameW(nullptr, &path[0],
                                         static_cast<DWORD>(path.size()));
    if (n < path.size()) {
      path.resize(n);
      return path;
    }
    path.resize(path.size() * 2);
  }
}

std::wstring DirName(const std::wstring& path) {
  const size_t slash = path.find_last_of(L"\\/");
  return slash == std::wstring::npos ? L"." : path.substr(0, slash);
}

std::wstring EnvVar(const wchar_t* name) {
  wchar_t buf[512];
  const DWORD n = ::GetEnvironmentVariableW(name, buf, 512);
  return n > 0 && n < 512 ? std::wstring(buf, n) : L"";
}

// ───────── 시간 기록 ─────────
// 시작·종료가 느릴 때 어디서 시간이 가는지 보기 위한 것.
// 환경 변수 GM_TRACE=1 로 실행했을 때만 임시 폴더의 gm_web_trace.log 에 쓴다.
bool g_tracing = false;
ULONGLONG g_trace_start = 0;

void Trace(const std::string& what) {
  if (!g_tracing) return;
  wchar_t temp[MAX_PATH];
  const DWORD n = ::GetTempPathW(MAX_PATH, temp);
  if (n == 0 || n >= MAX_PATH) return;
  HANDLE file = ::CreateFileW((std::wstring(temp) + L"gm_web_trace.log").c_str(),
                              FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_ALWAYS,
                              FILE_ATTRIBUTE_NORMAL, nullptr);
  if (file == INVALID_HANDLE_VALUE) return;
  const std::string line =
      std::to_string(::GetTickCount64() - g_trace_start) + " " + what + "\n";
  DWORD written = 0;
  ::WriteFile(file, line.data(), static_cast<DWORD>(line.size()), &written, nullptr);
  ::CloseHandle(file);
}

// ───────── 설정 ─────────
// Flutter 앱의 설정 파일(shared_preferences.json)을 같은 이름·같은 모양으로 쓴다.
// 그래서 예전 포터블 폴더에 이 앱을 덮어써도 설정이 그대로 이어진다.
class Settings {
 public:
  void Load(const std::wstring& path) {
    path_ = path;
    root_ = gm::Json::Object();
    std::string text;
    if (!ReadWholeFile(path, &text)) {
      const DWORD error = ::GetLastError();
      // 없는 것이 아니라 읽지 못했다(백신 검사 중 등): 덮어써서 설정을 잃지 않게 저장하지 않는다
      if (error != ERROR_FILE_NOT_FOUND && error != ERROR_PATH_NOT_FOUND) read_only_ = true;
      return;
    }
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);  // 메모장이 붙이는 BOM
    gm::Json parsed;
    if (gm::Json::Parse(text, &parsed) && parsed.is_object()) {
      root_ = std::move(parsed);
    } else {
      // 깨진 파일은 옆에 남겨 두고 새로 시작한다
      ::MoveFileExW(path.c_str(), (path + L".bad").c_str(), MOVEFILE_REPLACE_EXISTING);
    }
  }

  bool GetBool(const char* key, bool fallback) const {
    const gm::Json* v = root_.find(Key(key));
    return v ? v->as_bool(fallback) : fallback;
  }

  bool GetNumber(const char* key, double* out) const {
    const gm::Json* v = root_.find(Key(key));
    if (!v || !v->is_number()) return false;
    *out = v->as_number();
    return true;
  }

  const gm::Json* Get(const char* key) const { return root_.find(Key(key)); }

  void Set(const char* key, gm::Json value) {
    const gm::Json* old = root_.find(Key(key));
    if (old && old->Dump() == value.Dump()) return;
    root_.set(Key(key), std::move(value));
    changed_.push_back(key);
    dirty_ = true;
  }

  void Save() {
    if (!dirty_ || path_.empty()) return;
    if (read_only_) {
      // 처음에 읽지 못했던 파일을 다시 읽어 본다. 읽히면 그 위에 이번에 바꾼 값만 얹어 저장한다
      // (읽지 못한 채로 저장하면 파일에 있던 다른 설정을 잃는다)
      std::string text;
      gm::Json file;
      if (!ReadWholeFile(path_, &text)) return;
      if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) text.erase(0, 3);
      if (!gm::Json::Parse(text, &file) || !file.is_object()) return;
      for (const auto& key : changed_) {
        if (const gm::Json* v = root_.find(Key(key.c_str()))) file.set(Key(key.c_str()), *v);
      }
      root_ = std::move(file);
      read_only_ = false;
    }
    if (WriteWholeFile(path_, root_.Dump())) dirty_ = false;
  }

 private:
  static std::string Key(const char* key) { return std::string("flutter.") + key; }

  std::wstring path_;
  gm::Json root_ = gm::Json::Object();
  bool dirty_ = false;
  bool read_only_ = false;
  std::vector<std::string> changed_;  // 이번에 바꾼 설정 이름
};

// ───────── 전역 상태 ─────────
HINSTANCE g_instance = nullptr;
HWND g_hwnd = nullptr;
HWND g_progress = nullptr;
std::wstring g_data_dir;
Settings g_settings;

ComPtr<ICoreWebView2Controller> g_controller;
ComPtr<ICoreWebView2> g_webview;
// WebView 를 한 번이라도 띄웠는지 (그 뒤의 실패는 런타임이 없는 것이 아니라 도중에 멈춘 것)
bool g_webview_started = false;
// 최근에 WebView 를 새로 만든 시각들 (계속 죽으면 그만 만든다)
std::vector<ULONGLONG> g_recreate_times;
ComPtr<ITaskbarList3> g_taskbar;
// 처음 여는 주소 (시험용으로 바꿀 수 있다)
std::wstring g_first_url = kHomeUrl;
// 페이지를 못 불러와 오류 화면을 띄웠으면, 다시 불러올 때까지 기다리는 시간 (ms, 0 이면 없음)
UINT g_retry_delay = 0;
// 부팅 직후처럼 트레이가 아직 준비되지 않았을 때 다시 해 본 횟수
int g_tray_attempts = 0;
// 처음 WebView 를 만들다 실패해 다시 해 본 횟수
int g_create_attempts = 0;
bool g_started_hidden = false;  // --hidden (자동 실행)으로 시작했다

bool g_close_to_tray = true;
bool g_always_on_top = false;
bool g_autostart = false;
bool g_quitting = false;
bool g_maximized = false;
bool g_show_maximized = false;  // 숨긴 채로 시작했다: 처음 보일 때 최대화한다
bool g_tray_added = false;
HMONITOR g_zoom_monitor = nullptr;  // 최대화한 창의 여백(작업 표시줄 자동 숨김)을 맞춘 모니터
int g_unread = 0;               // 안 읽은 개수. 제목이 "(9+)" 이면 10 (9개보다 많다)
std::wstring g_unread_text;     // 사람에게 보이는 개수: "3", "9+"
int g_badge_shown = 0;
uint32_t g_chrome_color = 0xFFFFFF;  // 페이지 머리말의 배경색 (0xRRGGBB)
double g_header_height = 0;
HBRUSH g_background = nullptr;
UINT g_msg_taskbar_created = 0;
UINT g_msg_taskbar_button = 0;
int g_progress_phase = 0;

double Scale(HWND hwnd) { return ::GetDpiForWindow(hwnd) / 96.0; }

bool HardwareAcceleration() {
  return g_settings.GetBool("hardwareAcceleration", true);
}

// ───────── 데이터 폴더 ─────────
bool IsWritableDir(const std::wstring& dir) {
  const std::wstring probe = dir + L"\\.write_test";
  HANDLE file = ::CreateFileW(probe.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS,
                              FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE,
                              nullptr);
  if (file == INVALID_HANDLE_VALUE) return false;
  ::CloseHandle(file);
  return true;
}

/// 설정과 로그인 정보(WebView2 프로필)를 두는 곳: 실행 파일 옆의 Data 폴더.
/// 만들 수 없으면(읽기 전용 매체 등) 설치본처럼 %APPDATA% 를 쓴다.
std::wstring FindDataDir() {
  const std::wstring portable = DirName(ExePath()) + L"\\Data";
  ::CreateDirectoryW(portable.c_str(), nullptr);
  if (IsWritableDir(portable)) return portable;

  std::wstring dir;
  PWSTR roaming = nullptr;
  if (SUCCEEDED(::SHGetKnownFolderPath(FOLDERID_RoamingAppData, 0, nullptr, &roaming))) {
    dir = std::wstring(roaming) + L"\\com.chowonki\\google_messages_web";
  }
  ::CoTaskMemFree(roaming);
  if (dir.empty()) return portable;
  ::SHCreateDirectoryExW(nullptr, dir.c_str(), nullptr);
  return dir;
}

// ───────── 색 ─────────
bool SystemUsesDarkApps() {
  DWORD light = 1, size = sizeof light;
  ::RegGetValueW(HKEY_CURRENT_USER,
                 L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                 L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size);
  return light == 0;
}

/// 마지막으로 본 머리말 색과 높이. 없으면 Windows 설정을 따른다.
void LoadPageChrome() {
  g_chrome_color = SystemUsesDarkApps() ? 0x131314 : 0xFFFFFF;
  const gm::Json* saved = g_settings.Get("pageChrome");
  if (!saved || !saved->is_array() || saved->items().size() != 2) return;
  const std::string& color = saved->at(0).as_string();
  if (color.empty()) return;
  char* end = nullptr;
  const unsigned long long argb = std::strtoull(color.c_str(), &end, 10);
  if (*end != '\0') return;
  g_chrome_color = static_cast<uint32_t>(argb & 0xFFFFFF);
  g_header_height = std::atof(saved->at(1).as_string().c_str());
}

void SavePageChrome() {
  gm::Json list = gm::Json::Array();
  list.push(gm::Json::String(std::to_string(0xFF000000ull | g_chrome_color)));
  list.push(gm::Json::String(gm::Json::Number(g_header_height).Dump()));
  g_settings.Set("pageChrome", std::move(list));
  g_settings.Save();
}

COLORREF ChromeColorRef() {
  return RGB((g_chrome_color >> 16) & 0xFF, (g_chrome_color >> 8) & 0xFF,
             g_chrome_color & 0xFF);
}

/// 창 테두리(Windows 11 의 1픽셀 선)도 화면의 밝기를 따르게 한다
void ApplyFrameBrightness() {
  const BOOL dark = gm::IsDarkColor(g_chrome_color) ? TRUE : FALSE;
  ::DwmSetWindowAttribute(g_hwnd, 20 /* DWMWA_USE_IMMERSIVE_DARK_MODE */, &dark,
                          sizeof dark);
}

/// 페이지가 뜨기 전에 보이는 바탕을 머리말 색으로 맞춘다
void ApplyBackground() {
  if (g_background) ::DeleteObject(g_background);
  g_background = ::CreateSolidBrush(ChromeColorRef());
  if (g_hwnd) ::InvalidateRect(g_hwnd, nullptr, TRUE);
  ComPtr<ICoreWebView2Controller2> controller2;
  if (g_controller && SUCCEEDED(g_controller.As(&controller2))) {
    COREWEBVIEW2_COLOR color;
    color.A = 255;
    color.R = static_cast<BYTE>((g_chrome_color >> 16) & 0xFF);
    color.G = static_cast<BYTE>((g_chrome_color >> 8) & 0xFF);
    color.B = static_cast<BYTE>(g_chrome_color & 0xFF);
    controller2->put_DefaultBackgroundColor(color);
  }
}

/// 트레이 메뉴 같은 기본 팝업 메뉴가 Windows 의 다크 모드를 따르게 한다 (1903 이상).
/// uxtheme 의 이 함수들은 번호로만 내보내져 있다. 없으면 그냥 넘어간다.
void AllowDarkMenus() {
  HMODULE ux = ::LoadLibraryExW(L"uxtheme.dll", nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
  if (!ux) return;
  typedef int(WINAPI * SetPreferredAppModeFn)(int);
  typedef void(WINAPI * FlushMenuThemesFn)();
  auto set_mode = reinterpret_cast<SetPreferredAppModeFn>(
      ::GetProcAddress(ux, MAKEINTRESOURCEA(135)));
  auto flush = reinterpret_cast<FlushMenuThemesFn>(
      ::GetProcAddress(ux, MAKEINTRESOURCEA(136)));
  if (set_mode) set_mode(1);  // AllowDark: 시스템 설정을 따른다
  if (flush) flush();
}

// ───────── 자동 실행 (현재 사용자 레지스트리 Run 키) ─────────
bool AutostartEnabled() {
  if (::RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunName, RRF_RT_REG_SZ, nullptr, nullptr,
                     nullptr) != ERROR_SUCCESS) {
    return false;
  }
  // 작업 관리자에서 껐으면 Run 값이 남아 있어도 켜지지 않는다 (첫 바이트가 홀수면 꺼짐)
  BYTE state[64] = {};
  DWORD size = sizeof state;
  if (::RegGetValueW(HKEY_CURRENT_USER, kStartupApprovedKey, kRunName, RRF_RT_REG_BINARY,
                     nullptr, state, &size) == ERROR_SUCCESS &&
      size > 0 && (state[0] & 1)) {
    return false;
  }
  return true;
}

std::wstring AutostartCommand() { return L"\"" + ExePath() + L"\" --hidden"; }

/// 성공하면 true. 자동 실행으로 켜질 때는 창 없이 트레이에만 뜬다(--hidden).
/// [approve]: 작업 관리자에서 꺼 둔 기록도 지운다 (사용자가 메뉴에서 직접 켤 때)
bool SetAutostart(bool on, bool approve = true) {
  HKEY key = nullptr;
  if (::RegOpenKeyExW(HKEY_CURRENT_USER, kRunKey, 0, KEY_SET_VALUE, &key) !=
      ERROR_SUCCESS) {
    return false;
  }
  LSTATUS status;
  if (on) {
    const std::wstring command = AutostartCommand();
    status = ::RegSetValueExW(
        key, kRunName, 0, REG_SZ, reinterpret_cast<const BYTE*>(command.c_str()),
        static_cast<DWORD>((command.size() + 1) * sizeof(wchar_t)));
  } else {
    status = ::RegDeleteValueW(key, kRunName);
  }
  ::RegCloseKey(key);
  if (on && approve && status == ERROR_SUCCESS) {
    ::RegDeleteKeyValueW(HKEY_CURRENT_USER, kStartupApprovedKey, kRunName);
  }
  return status == ERROR_SUCCESS;
}

/// 자동 실행이 켜져 있는데 다른 곳(포터블 폴더를 옮기기 전)을 가리키면 지금 파일로 고친다
void RefreshAutostart() {
  wchar_t value[1024];
  DWORD size = sizeof value;
  if (::RegGetValueW(HKEY_CURRENT_USER, kRunKey, kRunName, RRF_RT_REG_SZ, nullptr, value,
                     &size) != ERROR_SUCCESS) {
    return;
  }
  if (_wcsicmp(value, AutostartCommand().c_str()) == 0) return;
  // 압축 파일 안에서 바로 연 것처럼 임시 폴더에서 실행 중이면 바꾸지 않는다 (곧 지워진다)
  wchar_t temp[MAX_PATH];
  const DWORD n = ::GetTempPathW(MAX_PATH, temp);
  const std::wstring exe = ExePath();
  if (n > 0 && n < MAX_PATH && _wcsnicmp(exe.c_str(), temp, n) == 0) return;
  // (경로만 고친다: 작업 관리자에서 꺼 둔 것을 켜지는 않는다)
  SetAutostart(true, false);
}

// ───────── 창 위치 ─────────
// 저장하는 값은 화면 배율을 뺀 크기다 (Flutter 앱과 같다).
void SaveBounds() {
  // (숨긴 채로 시작해 아직 최대화하지 않은 창의 크기는 저장하지 않는다)
  if (!g_hwnd || g_show_maximized || ::IsIconic(g_hwnd)) return;
  // 화면의 실제 픽셀 좌표 그대로 저장한다. 배율이 다른 모니터가 여러 대여도 같은 자리로 돌아온다.
  // (예전의 x·y·w·h 는 배율을 뺀 값이라, 모니터마다 배율이 다르면 정확히 되돌릴 수 없었다)
  auto save_rect = [](const RECT& r) {
    gm::Json bounds = gm::Json::Array();
    for (LONG v : {r.left, r.top, r.right, r.bottom}) bounds.push(gm::Json::Number(v));
    g_settings.Set("bounds", std::move(bounds));
  };
  if (::IsZoomed(g_hwnd)) {
    g_settings.Set("maximized", gm::Json::Bool(true));
    // 최대화를 풀었을 때의 자리도 저장한다. 최대화한 채 다른 모니터로 옮겼으면 이 자리도 그
    // 모니터로 옮겨져 있어, 다음에 켤 때도 그 모니터에서 최대화된다.
    WINDOWPLACEMENT placement = {sizeof placement};
    if (::GetWindowPlacement(g_hwnd, &placement)) {
      // 작업 영역 기준 좌표다: 화면 좌표로 바꾼다
      RECT r = placement.rcNormalPosition;
      MONITORINFO info = {sizeof info};
      if (::GetMonitorInfoW(::MonitorFromWindow(g_hwnd, MONITOR_DEFAULTTONEAREST), &info)) {
        ::OffsetRect(&r, info.rcWork.left - info.rcMonitor.left,
                     info.rcWork.top - info.rcMonitor.top);
      }
      if (r.right > r.left && r.bottom > r.top) save_rect(r);
    }
  } else {
    RECT r;
    if (!::GetWindowRect(g_hwnd, &r)) return;
    g_settings.Set("maximized", gm::Json::Bool(false));
    save_rect(r);
  }
  g_settings.Save();
}

// 창을 끌거나 크기를 바꾸는 동안 1초에 수십 번 불린다: 멈춘 뒤 한 번만 저장한다
void SaveBoundsSoon() {
  if (g_hwnd && !g_quitting) ::SetTimer(g_hwnd, kTimerSaveBounds, 400, nullptr);
}

RECT ScaleRect(double x, double y, double w, double h, double s) {
  RECT r;
  r.left = static_cast<LONG>(std::lround(x * s));
  r.top = static_cast<LONG>(std::lround(y * s));
  r.right = r.left + static_cast<LONG>(std::lround(w * s));
  r.bottom = r.top + static_cast<LONG>(std::lround(h * s));
  return r;
}

double MonitorScale(HMONITOR monitor) {
  UINT dpi_x = 96, dpi_y = 96;
  if (FAILED(::GetDpiForMonitor(monitor, MDT_EFFECTIVE_DPI, &dpi_x, &dpi_y))) return 1;
  return dpi_x / 96.0;
}

/// 창 머리말(끌어서 옮기는 곳)을 잡을 수 없을 만큼 화면 밖에 있으면(모니터 구성이 바뀐 경우 등)
/// 모니터의 작업 영역(작업 표시줄 제외) 안으로 옮긴다. 조금 걸쳐 둔 것은 그대로 둔다.
RECT FitToWorkArea(const RECT& r) {
  HMONITOR monitor = ::MonitorFromRect(&r, MONITOR_DEFAULTTONEAREST);
  MONITORINFO info = {sizeof info};
  if (!::GetMonitorInfoW(monitor, &info)) return r;
  const RECT& work = info.rcWork;
  const double s = MonitorScale(monitor);
  const RECT header = {r.left, r.top, r.right, r.top + static_cast<LONG>(40 * s)};
  RECT visible;
  if (::IntersectRect(&visible, &header, &work) &&
      visible.right - visible.left >= static_cast<LONG>(150 * s) &&
      visible.bottom - visible.top >= static_cast<LONG>(20 * s)) {
    return r;
  }
  const LONG width = std::min(r.right - r.left, work.right - work.left);
  const LONG height = std::min(r.bottom - r.top, work.bottom - work.top);
  const LONG left = std::max(work.left, std::min(r.left, work.right - width));
  const LONG top = std::max(work.top, std::min(r.top, work.bottom - height));
  return RECT{left, top, left + width, top + height};
}

/// 창을 처음 놓을 자리: 저장해 둔 자리, 없거나 화면 밖이면 주 모니터 가운데
RECT InitialWindowRect() {
  const gm::Json* bounds = g_settings.Get("bounds");
  if (bounds && bounds->is_array() && bounds->items().size() == 4) {
    const RECT r = {static_cast<LONG>(bounds->at(0).as_number()),
                    static_cast<LONG>(bounds->at(1).as_number()),
                    static_cast<LONG>(bounds->at(2).as_number()),
                    static_cast<LONG>(bounds->at(3).as_number())};
    // (모니터를 떼어 냈으면 화면 밖일 수 있다: 그때는 아래의 기본 자리로)
    if (r.right - r.left >= 300 && r.bottom - r.top >= 300 &&
        ::MonitorFromRect(&r, MONITOR_DEFAULTTONULL)) {
      return FitToWorkArea(r);
    }
  }
  // 예전 버전이 저장한 값 (배율을 뺀 크기)
  double x, y, w, h;
  if (g_settings.GetNumber("x", &x) && g_settings.GetNumber("y", &y) &&
      g_settings.GetNumber("w", &w) && g_settings.GetNumber("h", &h) && w >= 300 &&
      h >= 300) {
    // 어느 모니터였는지 모르므로 먼저 대강 찾고, 그 모니터의 배율로 다시 계산한다
    RECT guess = ScaleRect(x, y, w, h, ::GetDpiForSystem() / 96.0);
    HMONITOR monitor = ::MonitorFromRect(&guess, MONITOR_DEFAULTTONULL);
    if (monitor) {
      RECT r = ScaleRect(x, y, w, h, MonitorScale(monitor));
      if (::MonitorFromRect(&r, MONITOR_DEFAULTTONULL)) return FitToWorkArea(r);
    }
  }
  POINT origin = {0, 0};
  HMONITOR primary = ::MonitorFromPoint(origin, MONITOR_DEFAULTTOPRIMARY);
  MONITORINFO info = {sizeof info};
  ::GetMonitorInfoW(primary, &info);
  const double s = MonitorScale(primary);
  const RECT& work = info.rcWork;
  const LONG width = std::min<LONG>(std::lround(1100 * s), work.right - work.left);
  const LONG height = std::min<LONG>(std::lround(760 * s), work.bottom - work.top);
  RECT r;
  r.left = work.left + (work.right - work.left - width) / 2;
  r.top = work.top + (work.bottom - work.top - height) / 2;
  r.right = r.left + width;
  r.bottom = r.top + height;
  return r;
}

// ───────── 작업 표시줄 배지 · 깜빡임 ─────────
/// 안 읽은 개수를 작업 표시줄 아이콘 위에 빨간 배지로 얹는다.
/// 창이 숨겨져 있으면 작업 표시줄 단추가 없으므로 다시 보일 때 얹는다.
void ApplyBadge(bool force) {
  if (!force && g_badge_shown == g_unread) return;
  if (!g_taskbar) {
    if (FAILED(::CoCreateInstance(CLSID_TaskbarList, nullptr, CLSCTX_INPROC_SERVER,
                                  IID_PPV_ARGS(&g_taskbar))) ||
        FAILED(g_taskbar->HrInit())) {
      g_taskbar.Reset();
      return;
    }
  }
  if (g_unread <= 0) {
    if (SUCCEEDED(g_taskbar->SetOverlayIcon(g_hwnd, nullptr, L""))) g_badge_shown = 0;
    return;
  }
  const int id = g_unread > 9 ? IDI_BADGE_9PLUS : IDI_BADGE_1 + g_unread - 1;
  HICON icon = static_cast<HICON>(
      ::LoadImageW(g_instance, MAKEINTRESOURCEW(id), IMAGE_ICON,
                   ::GetSystemMetrics(SM_CXSMICON), ::GetSystemMetrics(SM_CYSMICON),
                   LR_DEFAULTCOLOR));
  if (!icon) return;
  const std::wstring tip = L"안 읽은 메시지 " + g_unread_text + L"개";
  if (SUCCEEDED(g_taskbar->SetOverlayIcon(g_hwnd, icon, tip.c_str()))) {
    g_badge_shown = g_unread;
  }
  ::DestroyIcon(icon);
}

/// 창이 앞에 있지 않으면 작업 표시줄 단추를 깜빡인다. 창이 앞으로 오면 저절로 멈춘다.
void Flash() {
  if (::GetForegroundWindow() == g_hwnd) return;
  FLASHWINFO info = {sizeof info};
  info.hwnd = g_hwnd;
  info.dwFlags = FLASHW_TRAY | FLASHW_TIMERNOFG;
  info.uCount = 5;
  ::FlashWindowEx(&info);
}

// ───────── 트레이 ─────────
void FillTrayIcon(NOTIFYICONDATAW* data) {
  *data = {};
  data->cbSize = sizeof *data;
  data->hWnd = g_hwnd;
  data->uID = 1;
}

void UpdateTray(bool add) {
  NOTIFYICONDATAW data;
  FillTrayIcon(&data);
  data.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
  data.uCallbackMessage = WM_APP_TRAY;
  data.hIcon = static_cast<HICON>(
      ::LoadImageW(g_instance, MAKEINTRESOURCEW(IDI_TRAY), IMAGE_ICON,
                   ::GetSystemMetrics(SM_CXSMICON), ::GetSystemMetrics(SM_CYSMICON),
                   LR_DEFAULTCOLOR | LR_SHARED));
  const std::wstring tip =
      g_unread > 0 ? std::wstring(kAppName) + L" - 안 읽은 메시지 " + g_unread_text + L"개"
                   : std::wstring(kAppName);
  ::lstrcpynW(data.szTip, tip.c_str(), ARRAYSIZE(data.szTip));
  if (add || !g_tray_added) {
    // (이미 있으면 NIM_ADD 는 실패한다: 그때는 고쳐 쓰기로 확인한다)
    g_tray_added = ::Shell_NotifyIconW(NIM_ADD, &data) != FALSE ||
                   ::Shell_NotifyIconW(NIM_MODIFY, &data) != FALSE;
    if (g_tray_added) {
      ::KillTimer(g_hwnd, kTimerTray);
      g_tray_attempts = 0;
    } else if (g_tray_attempts < 100) {
      // 부팅 직후에는 작업 표시줄이 아직 준비되지 않아 실패할 수 있다: 잠시 뒤 다시 해 본다.
      // (안 그러면 자동 실행으로 숨긴 채 뜬 앱을 열 방법이 없다)
      ++g_tray_attempts;
      ::SetTimer(g_hwnd, kTimerTray, 3000, nullptr);
    }
  } else {
    ::Shell_NotifyIconW(NIM_MODIFY, &data);
  }
}

void RemoveTray() {
  if (!g_tray_added) return;
  NOTIFYICONDATAW data;
  FillTrayIcon(&data);
  ::Shell_NotifyIconW(NIM_DELETE, &data);
  g_tray_added = false;
}

// ───────── 창 보이기 · 끝내기 ─────────
void ShowMainWindow() {
  if (g_show_maximized) {
    g_show_maximized = false;
    ::ShowWindow(g_hwnd, SW_SHOWMAXIMIZED);
  } else if (::IsIconic(g_hwnd)) {
    ::ShowWindow(g_hwnd, SW_RESTORE);
  } else {
    ::ShowWindow(g_hwnd, SW_SHOW);
  }
  ::SetForegroundWindow(g_hwnd);
  // 작업 표시줄 단추가 새로 생기므로 배지를 다시 얹는다
  ApplyBadge(true);
  // 오류 화면이 떠 있으면 기다리지 말고 바로 다시 불러온다 (그 사이 인터넷이 연결됐을 수 있다)
  if (g_retry_delay && g_webview) {
    ::KillTimer(g_hwnd, kTimerRetryLoad);
    g_webview->Navigate(g_first_url.c_str());
  }
}

void Quit() {
  if (g_quitting) return;
  g_quitting = true;
  Trace("quit: begin");
  ::KillTimer(g_hwnd, kTimerSaveBounds);
  SaveBounds();
  Trace("quit: bounds saved");
  // 눈에 보이는 것(창, 트레이 아이콘)부터 바로 치운다
  ::ShowWindow(g_hwnd, SW_HIDE);
  RemoveTray();
  Trace("quit: window hidden, tray removed");
  // WebView 정리를 기다리면 프로세스가 한참 남고, 그동안은 다시 실행해도 열리지 않는다.
  // 저장을 마쳤으므로 바로 끝낸다. (WebView2 의 브라우저 프로세스는 주인이 사라지면
  // 스스로 정리하고 끝난다)
  ::ExitProcess(0);
}

/// 앱을 다시 시작한다. 새 프로세스는 이 프로세스가 끝나기를 기다렸다가 뜬다
/// (--wait-for-exit). 창이 숨겨져 있었으면 다시 숨긴 채로 뜬다.
void Restart() {
  std::wstring command = L"\"" + ExePath() + L"\" --wait-for-exit=" +
                         std::to_wstring(::GetCurrentProcessId());
  if (!::IsWindowVisible(g_hwnd)) command += L" --hidden";
  STARTUPINFOW startup = {sizeof startup};
  PROCESS_INFORMATION process = {};
  if (::CreateProcessW(nullptr, &command[0], nullptr, nullptr, FALSE, 0, nullptr,
                       nullptr, &startup, &process)) {
    ::CloseHandle(process.hThread);
    ::CloseHandle(process.hProcess);
  }
  Quit();
}

// ───────── 불러오는 중 표시 (창 맨 위의 가는 띠) ─────────
void LayoutProgress() {
  if (!g_progress) return;
  RECT client;
  ::GetClientRect(g_hwnd, &client);
  const int height = std::max(2, static_cast<int>(std::lround(2 * Scale(g_hwnd))));
  ::SetWindowPos(g_progress, HWND_TOP, 0, 0, client.right, height, SWP_NOACTIVATE);
}

void ShowProgress(bool on) {
  if (!g_progress) return;
  if (on) {
    LayoutProgress();
    ::ShowWindow(g_progress, SW_SHOWNA);
    ::SetTimer(g_progress, kTimerProgress, 16, nullptr);
  } else {
    ::KillTimer(g_progress, kTimerProgress);
    ::ShowWindow(g_progress, SW_HIDE);
  }
}

COLORREF Blend(COLORREF a, COLORREF b, double t) {
  auto mix = [t](int x, int y) { return static_cast<int>(std::lround(x + (y - x) * t)); };
  return RGB(mix(GetRValue(a), GetRValue(b)), mix(GetGValue(a), GetGValue(b)),
             mix(GetBValue(a), GetBValue(b)));
}

LRESULT CALLBACK ProgressProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  switch (message) {
    case WM_NCHITTEST:
      return HTTRANSPARENT;  // 마우스는 아래에 있는 것이 받는다
    case WM_ERASEBKGND:
      return 1;
    case WM_TIMER:
      g_progress_phase = (g_progress_phase + 16) % 1400;
      ::InvalidateRect(hwnd, nullptr, FALSE);
      return 0;
    case WM_PAINT: {
      PAINTSTRUCT ps;
      HDC dc = ::BeginPaint(hwnd, &ps);
      RECT rc;
      ::GetClientRect(hwnd, &rc);
      const bool dark = gm::IsDarkColor(g_chrome_color);
      const COLORREF accent = dark ? RGB(0xA8, 0xC7, 0xFA) : RGB(0x1A, 0x73, 0xE8);
      HBRUSH track = ::CreateSolidBrush(Blend(ChromeColorRef(), accent, 0.24));
      ::FillRect(dc, &rc, track);
      ::DeleteObject(track);
      // 왼쪽에서 오른쪽으로 지나가는 막대
      const int width = rc.right;
      const int bar = width * 3 / 10;
      RECT moving = rc;
      moving.left = (width + bar) * g_progress_phase / 1400 - bar;
      moving.right = moving.left + bar;
      HBRUSH brush = ::CreateSolidBrush(accent);
      ::FillRect(dc, &moving, brush);
      ::DeleteObject(brush);
      ::EndPaint(hwnd, &ps);
      return 0;
    }
  }
  return ::DefWindowProcW(hwnd, message, wparam, lparam);
}

// ───────── 웹 ─────────
void OpenExternal(const std::wstring& url) {
  if (!gm::IsExternalUrl(Narrow(url))) return;
  ::ShellExecuteW(nullptr, L"open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

/// WebView2 의 콜백 안에서 바로 하지 않고 창 메시지로 미룬다
void PostNavigate(const std::wstring& url) {
  auto* copy = new std::wstring(url);
  if (!::PostMessageW(g_hwnd, WM_APP_NAVIGATE, 0, reinterpret_cast<LPARAM>(copy))) {
    delete copy;
  }
}

void PostJson(const std::string& json) {
  auto* copy = new std::wstring(Widen(json));
  if (!::PostMessageW(g_hwnd, WM_APP_POST_JSON, 0, reinterpret_cast<LPARAM>(copy))) {
    delete copy;
  }
}

/// WebView 에 창이 보이는지 알린다. 숨긴 채(자동 실행) 만든 WebView 는 이것을 알려 주지 않으면
/// 창을 열어도 화면을 그리지 않아 바탕색(다크 모드면 검은색)만 보인다.
void SyncWebViewVisibility() {
  if (!g_controller) return;
  const bool visible = ::IsWindowVisible(g_hwnd) && !::IsIconic(g_hwnd);
  BOOL current = FALSE;
  g_controller->get_IsVisible(&current);
  if ((current != FALSE) == visible) return;
  Trace(visible ? "webview: visible" : "webview: hidden");
  g_controller->put_IsVisible(visible ? TRUE : FALSE);
}

void ResizeWebView() {
  if (!g_controller) return;
  RECT client;
  ::GetClientRect(g_hwnd, &client);
  g_controller->put_Bounds(client);
}

void NotifyMaximized() {
  if (!g_webview) return;
  g_webview->PostWebMessageAsJson(g_maximized
                                      ? L"{\"event\":\"maximized\",\"value\":true}"
                                      : L"{\"event\":\"maximized\",\"value\":false}");
}

void SetClipboardText(const std::wstring& text) {
  if (!::OpenClipboard(g_hwnd)) return;
  ::EmptyClipboard();
  const size_t bytes = (text.size() + 1) * sizeof(wchar_t);
  HGLOBAL memory = ::GlobalAlloc(GMEM_MOVEABLE, bytes);
  if (memory) {
    void* p = ::GlobalLock(memory);
    if (p) {
      memcpy(p, text.c_str(), bytes);
      ::GlobalUnlock(memory);
      if (!::SetClipboardData(CF_UNICODETEXT, memory)) ::GlobalFree(memory);
    } else {
      ::GlobalFree(memory);
    }
  }
  ::CloseClipboard();
}

void OnTitle(const std::wstring& title) {
  bool more = false;
  const int shown = gm::UnreadFromTitle(Narrow(title), &more);
  // "(9+)": 9개보다 많다 (배지는 9+ 로 보인다)
  const int count = more ? shown + 1 : shown;
  if (count == g_unread) return;
  if (count > g_unread) Flash();
  g_unread = count;
  g_unread_text = std::to_wstring(shown) + (more ? L"+" : L"");
  UpdateTray(false);
  ApplyBadge(false);
}

/// 페이지가 알려 준 머리말 모습(theme.js)을 창 바탕과 창 테두리에 반영한다.
/// (창 단추와 손잡이는 host.js 가 같은 값을 받아 페이지 안에서 처리한다)
void OnPageChrome(const gm::Json& args) {
  if (!args.at(0).is_number() || !args.at(1).is_number()) return;
  const uint32_t color = static_cast<uint32_t>(args.at(0).as_number()) & 0xFFFFFF;
  const double height = args.at(1).as_number();
  // 사진 뷰어 같은 것이 머리말을 덮고 있다: 그 색(어두운 막)은 지금만 쓰고 저장하지 않는다
  const bool covered = args.at(4).as_bool();
  if (g_tracing) {
    std::string spans;
    for (const auto& x : args.at(2).items()) {
      spans += (spans.empty() ? "" : ",") + std::to_string(static_cast<int>(x.as_number()));
    }
    Trace("page chrome: color=" + std::to_string(color) +
          " header=" + std::to_string(static_cast<int>(height)) +
          " splash=" + (args.at(3).as_bool() ? "1" : "0") +
          " covered=" + (covered ? "1" : "0") + " spans=" + spans);
  }
  if (color == g_chrome_color && height == g_header_height) return;
  const bool was_dark = gm::IsDarkColor(g_chrome_color);
  const bool color_changed = color != g_chrome_color;
  g_chrome_color = color;
  g_header_height = height;
  // 다음에 켤 때의 바탕색은 머리말 색이어야 한다
  if (!covered) SavePageChrome();
  if (color_changed) ApplyBackground();
  if (gm::IsDarkColor(color) != was_dark) ApplyFrameBrightness();
}

void RecognizeAsync(long long id, const std::string& data_url) {
  std::thread([id, data_url] {
    std::vector<uint8_t> image;
    std::string result = "null";
    if (gm::DecodeDataUrl(data_url, &image)) result = gm::RecognizeImage(image);
    PostJson("{\"id\":" + std::to_string(id) + ",\"result\":" + result + "}");
  }).detach();
}

std::string OnHostCommand(const gm::Json& args) {
  const std::string& action = args.at(0).as_string();
  if (action != "state") Trace("host: " + action);
  WPARAM command = 0;
  if (action == "state") {
    return std::string("{\"maximized\":") + (g_maximized ? "true" : "false") + "}";
  } else if (action == "minimize") {
    command = kHostMinimize;
  } else if (action == "toggleMaximize") {
    command = kHostToggleMaximize;
  } else if (action == "close") {
    command = kHostClose;
  } else if (action == "drag") {
    command = kHostDrag;
  } else if (action == "resize") {
    const std::string& edge = args.at(1).as_string();
    command = edge == "nw" ? kHostResizeTopLeft
              : edge == "ne" ? kHostResizeTopRight
                             : kHostResizeTop;
  }
  if (command) ::PostMessageW(g_hwnd, WM_APP_HOST, command, 0);
  return "null";
}

/// 페이지(js)가 앱을 부른 것: {"id":1,"name":"gmTheme","args":[…]}
void OnWebMessage(const std::string& source, const std::string& text) {
  // Google 메시지와 로그인 화면, 앱이 띄운 오류 화면에서 온 것만 받는다
  if (!gm::IsInternalUrl(source)) return;
  gm::Json message;
  if (!gm::Json::Parse(text, &message) || !message.is_object()) return;
  const gm::Json* id_value = message.find("id");
  const gm::Json* name_value = message.find("name");
  const gm::Json* args_value = message.find("args");
  if (!id_value || !id_value->is_number() || !name_value || !args_value ||
      !args_value->is_array()) {
    return;
  }
  const long long id = static_cast<long long>(id_value->as_number());
  const std::string& name = name_value->as_string();
  const gm::Json& args = *args_value;

  std::string result = "null";
  if (name == "gmTheme") {
    OnPageChrome(args);
  } else if (name == "gmNotify") {
    const std::wstring title = Widen(args.at(0).as_string());
    // 세 번째 값은 notification.js 가 붙인 알림 번호: 누르면 그 알림의 대화를 연다
    const double key = args.at(2).as_number();
    gm::ToastShow(title.empty() ? kAppName : title, Widen(args.at(1).as_string()),
                  g_hwnd, WM_APP_TOAST_CLICK,
                  key >= 1 && key < 1e9 ? static_cast<WPARAM>(key) : 0);
    Flash();
  } else if (name == "gmCopy") {
    const gm::Json& value = args.at(0);
    if (value.is_string()) SetClipboardText(Widen(value.as_string()));
    else if (value.is_number()) SetClipboardText(Widen(value.Dump()));
  } else if (name == "gmOcr") {
    if (args.at(0).is_string()) {
      RecognizeAsync(id, args.at(0).as_string());
      return;  // 다 읽은 뒤에 답한다
    }
  } else if (name == "gmHost") {
    result = OnHostCommand(args);
  }
  PostJson("{\"id\":" + std::to_string(id) + ",\"result\":" + result + "}");
}

const wchar_t* ErrorText(COREWEBVIEW2_WEB_ERROR_STATUS status) {
  switch (status) {
    case COREWEBVIEW2_WEB_ERROR_STATUS_DISCONNECTED:
      return L"인터넷에 연결되어 있지 않습니다.";
    case COREWEBVIEW2_WEB_ERROR_STATUS_HOST_NAME_NOT_RESOLVED:
      return L"서버 주소를 찾을 수 없습니다.";
    case COREWEBVIEW2_WEB_ERROR_STATUS_TIMEOUT:
      return L"응답 시간이 초과되었습니다.";
    case COREWEBVIEW2_WEB_ERROR_STATUS_CANNOT_CONNECT:
    case COREWEBVIEW2_WEB_ERROR_STATUS_SERVER_UNREACHABLE:
      return L"서버에 연결할 수 없습니다.";
    case COREWEBVIEW2_WEB_ERROR_STATUS_CONNECTION_RESET:
      return L"연결이 끊어졌습니다.";
    default:
      return L"";
  }
}

/// 페이지를 불러오지 못했다. 부팅 직후처럼 아직 인터넷이 연결되지 않았거나 서버가 잠시 응답하지
/// 않을 수 있다: 점점 간격을 늘려 가며(5초 → 최대 60초) 다시 불러온다
void ScheduleReload() {
  g_retry_delay = g_retry_delay ? std::min<UINT>(g_retry_delay * 2, 60000) : 5000;
  ::SetTimer(g_hwnd, kTimerRetryLoad, g_retry_delay, nullptr);
  Trace("load error: retry in " + std::to_string(g_retry_delay) + "ms");
}

/// 페이지를 불러오지 못했을 때 보여 주는 화면 ("다시 시도" 를 누르면 처음 주소로 간다).
/// data-gm-error 가 있으면 host.js 가 창 단추를 바로 보여 준다.
void ShowLoadError(COREWEBVIEW2_WEB_ERROR_STATUS status) {
  std::wstring detail = ErrorText(status);
  if (!detail.empty()) detail += L" ";
  detail += L"(오류 " + std::to_wstring(static_cast<int>(status)) + L")";
  const std::wstring html =
      L"<!doctype html><html data-gm-error lang=\"ko\"><head><meta charset=\"utf-8\">"
      L"<title>" + std::wstring(kAppName) + L"</title><style>"
      L"html{color-scheme:light dark}"
      L"body{margin:0;height:100vh;display:flex;flex-direction:column;"
      L"align-items:center;justify-content:center;background:#fff;color:#1f1f1f;"
      L"font:14px 'Segoe UI','Malgun Gothic',sans-serif;user-select:none}"
      L"small{margin-top:4px;opacity:.7}"
      L"a{margin-top:16px;padding:10px 24px;border-radius:20px;background:#1a73e8;"
      L"color:#fff;text-decoration:none}"
      L"@media(prefers-color-scheme:dark){body{background:#131314;color:#e3e3e3}"
      L"a{background:#a8c7fa;color:#062e6f}}"
      L"</style></head><body><div>페이지를 불러오지 못했습니다.</div><small>" +
      detail + L"</small><a href=\"" + kHomeUrl + L"\">다시 시도</a></body></html>";
  g_webview->NavigateToString(html.c_str());
  ScheduleReload();
}

/// 페이지에 넣을 스크립트 하나로 묶는다. 맨 위 문서에서만 돌고, 하나가 실패해도 나머지는 돈다.
std::wstring BuildPageScript() {
  std::string script;
  for (int id = IDR_JS_FIRST; id <= IDR_JS_LAST; ++id) {
    HRSRC found = ::FindResourceW(g_instance, MAKEINTRESOURCEW(id), RT_RCDATA);
    HGLOBAL loaded = found ? ::LoadResource(g_instance, found) : nullptr;
    const char* data = loaded ? static_cast<const char*>(::LockResource(loaded)) : nullptr;
    if (!data) continue;
    std::string source(data, ::SizeofResource(g_instance, found));
    if (source.compare(0, 3, "\xEF\xBB\xBF") == 0) source.erase(0, 3);
    script += "if (window.top === window) { try {\n" + source +
              "\n} catch (e) { console.error(e); } }\n";
    if (id == IDR_JS_HOST) {
      // 창 단추가 놓일 자리를 페이지가 비우고, 머리말의 빈 구간을 알려 주게 한다 (theme.js)
      script += "if (window.top === window) window.__gmCaptionWidth = " +
                std::to_string(kCaptionWidth) + ";\n";
    }
  }
  return Widen(script);
}

void OnControllerCreated(ICoreWebView2Controller* controller) {
  g_controller = controller;
  g_controller->get_CoreWebView2(&g_webview);
  if (!g_webview) {
    ::PostMessageW(g_hwnd, WM_APP_UNAVAILABLE, 0, 0);
    return;
  }
  Trace("webview created");
  g_webview_started = true;

  ComPtr<ICoreWebView2Settings> settings;
  if (SUCCEEDED(g_webview->get_Settings(&settings)) && settings) {
    // 링크에 마우스를 올릴 때 왼쪽 아래에 뜨는 주소 미리보기(상태 표시줄)를 끈다
    settings->put_IsStatusBarEnabled(FALSE);
  }
  ApplyBackground();
  ResizeWebView();
  LayoutProgress();
  SyncWebViewVisibility();

  // 메시지에 들어 있는 외부 링크는 기본 브라우저로 연다
  g_webview->add_NavigationStarting(
      Callback<ICoreWebView2NavigationStartingEventHandler>(
          [](ICoreWebView2*, ICoreWebView2NavigationStartingEventArgs* args) -> HRESULT {
            LPWSTR raw = nullptr;
            args->get_Uri(&raw);
            const std::wstring url = Take(raw);
            if (gm::IsInternalUrl(Narrow(url))) {
              ShowProgress(true);
            } else {
              args->put_Cancel(TRUE);
              OpenExternal(url);
            }
            return S_OK;
          })
          .Get(),
      nullptr);

  g_webview->add_NavigationCompleted(
      Callback<ICoreWebView2NavigationCompletedEventHandler>(
          [](ICoreWebView2*, ICoreWebView2NavigationCompletedEventArgs* args) -> HRESULT {
            ShowProgress(false);
            BOOL ok = TRUE;
            COREWEBVIEW2_WEB_ERROR_STATUS status = COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN;
            args->get_IsSuccess(&ok);
            args->get_WebErrorStatus(&status);
            Trace("navigation completed: ok=" + std::to_string(ok) +
                  " status=" + std::to_string(static_cast<int>(status)));
            if (ok && g_retry_delay) {
              // 오류 화면(about:blank) 말고 실제 페이지가 뜨면 다시 불러오기를 그만둔다
              LPWSTR raw = nullptr;
              g_webview->get_Source(&raw);
              if (Take(raw).compare(0, 8, L"https://") == 0) {
                g_retry_delay = 0;
                ::KillTimer(g_hwnd, kTimerRetryLoad);
              }
            }
            // 우리가 막았거나(외부 링크) 다른 주소로 넘어가느라 그만둔 것은 오류가 아니다
            if (!ok && status != COREWEBVIEW2_WEB_ERROR_STATUS_OPERATION_CANCELED &&
                status != COREWEBVIEW2_WEB_ERROR_STATUS_CONNECTION_ABORTED) {
              if (status != COREWEBVIEW2_WEB_ERROR_STATUS_UNKNOWN) {
                ShowLoadError(status);
              } else {
                // 서버가 오류로 답했으면(HTTP 4xx·5xx) 서버의 화면은 그대로 두고,
                // 서버 오류(5xx)이거나 이미 다시 불러오는 중이면 계속 다시 불러온다
                int http = 0;
                ComPtr<ICoreWebView2NavigationCompletedEventArgs2> args2;
                if (SUCCEEDED(args->QueryInterface(IID_PPV_ARGS(&args2)))) {
                  args2->get_HttpStatusCode(&http);
                }
                Trace("navigation completed: http=" + std::to_string(http));
                if (http == 0) {
                  // 서버의 답이 없다: WebView2 가 따로 나누지 않은 연결 오류다
                  // (네트워크가 바뀜, 프록시·보안 연결 실패 등). 다른 연결 오류처럼 다룬다.
                  ShowLoadError(status);
                } else if (http >= 500 || g_retry_delay) {
                  ScheduleReload();
                }
              }
            }
            return S_OK;
          })
          .Get(),
      nullptr);

  // 새 창 요청: Google 주소는 같은 창에서, 나머지는 기본 브라우저로
  g_webview->add_NewWindowRequested(
      Callback<ICoreWebView2NewWindowRequestedEventHandler>(
          [](ICoreWebView2*, ICoreWebView2NewWindowRequestedEventArgs* args) -> HRESULT {
            LPWSTR raw = nullptr;
            args->get_Uri(&raw);
            const std::wstring url = Take(raw);
            args->put_Handled(TRUE);
            const std::string narrow = Narrow(url);
            if (gm::IsAppUrl(narrow)) {
              PostNavigate(url);
            } else {
              OpenExternal(url);
            }
            return S_OK;
          })
          .Get(),
      nullptr);

  g_webview->add_PermissionRequested(
      Callback<ICoreWebView2PermissionRequestedEventHandler>(
          [](ICoreWebView2*, ICoreWebView2PermissionRequestedEventArgs* args) -> HRESULT {
            LPWSTR raw = nullptr;
            args->get_Uri(&raw);
            COREWEBVIEW2_PERMISSION_KIND kind = COREWEBVIEW2_PERMISSION_KIND_UNKNOWN_PERMISSION;
            args->get_PermissionKind(&kind);
            // Google 페이지에도 필요한 것만 준다: 알림, 붙여넣기(클립보드 읽기), 첨부 여러 개 저장.
            // 마이크·카메라는 WebView2 가 사용자에게 묻게 하고, 나머지(위치 등)는 거부한다.
            COREWEBVIEW2_PERMISSION_STATE state = COREWEBVIEW2_PERMISSION_STATE_DENY;
            if (gm::IsInternalUrl(Narrow(Take(raw)))) {
              switch (kind) {
                case COREWEBVIEW2_PERMISSION_KIND_NOTIFICATIONS:
                case COREWEBVIEW2_PERMISSION_KIND_CLIPBOARD_READ:
                case COREWEBVIEW2_PERMISSION_KIND_MULTIPLE_AUTOMATIC_DOWNLOADS:
                  state = COREWEBVIEW2_PERMISSION_STATE_ALLOW;
                  break;
                case COREWEBVIEW2_PERMISSION_KIND_MICROPHONE:
                case COREWEBVIEW2_PERMISSION_KIND_CAMERA:
                  state = COREWEBVIEW2_PERMISSION_STATE_DEFAULT;
                  break;
                default:
                  break;
              }
            }
            Trace("permission: kind=" + std::to_string(static_cast<int>(kind)) +
                  " state=" + std::to_string(static_cast<int>(state)));
            args->put_State(state);
            return S_OK;
          })
          .Get(),
      nullptr);

  // 안 읽은 개수는 페이지 제목의 "(3)" 같은 표기에서 읽는다
  g_webview->add_DocumentTitleChanged(
      Callback<ICoreWebView2DocumentTitleChangedEventHandler>(
          [](ICoreWebView2* sender, IUnknown*) -> HRESULT {
            LPWSTR raw = nullptr;
            sender->get_DocumentTitle(&raw);
            OnTitle(Take(raw));
            return S_OK;
          })
          .Get(),
      nullptr);

  g_webview->add_WebMessageReceived(
      Callback<ICoreWebView2WebMessageReceivedEventHandler>(
          [](ICoreWebView2*, ICoreWebView2WebMessageReceivedEventArgs* args) -> HRESULT {
            LPWSTR source = nullptr;
            LPWSTR json = nullptr;
            args->get_Source(&source);
            if (SUCCEEDED(args->get_WebMessageAsJson(&json))) {
              const std::wstring from = Take(source);
              OnWebMessage(Narrow(from), Narrow(Take(json)));
            } else {
              ::CoTaskMemFree(source);
            }
            return S_OK;
          })
          .Get(),
      nullptr);

  // 페이지를 그리는 프로세스가 죽으면 화면이 비므로 다시 불러온다
  g_webview->add_ProcessFailed(
      Callback<ICoreWebView2ProcessFailedEventHandler>(
          [](ICoreWebView2*, ICoreWebView2ProcessFailedEventArgs* args) -> HRESULT {
            COREWEBVIEW2_PROCESS_FAILED_KIND kind =
                COREWEBVIEW2_PROCESS_FAILED_KIND_UNKNOWN_PROCESS_EXITED;
            args->get_ProcessFailedKind(&kind);
            Trace("process failed: kind=" + std::to_string(static_cast<int>(kind)));
            switch (kind) {
              case COREWEBVIEW2_PROCESS_FAILED_KIND_BROWSER_PROCESS_EXITED:
                // WebView 전체가 끝났다: 그대로 두면 바탕색만 남은 빈 화면에서 멈춘다
                ::PostMessageW(g_hwnd, WM_APP_RECREATE, 0, 0);
                break;
              case COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_EXITED:
              case COREWEBVIEW2_PROCESS_FAILED_KIND_RENDER_PROCESS_UNRESPONSIVE:
                // 페이지가 죽었거나 응답하지 않는다: 다시 불러온다
                PostNavigate(kHomeUrl);
                break;
              default:
                break;  // GPU 등 나머지 프로세스는 WebView2 가 스스로 다시 띄운다
            }
            return S_OK;
          })
          .Get(),
      nullptr);

  // 스크립트가 등록된 뒤에 첫 페이지를 연다 (첫 문서부터 스크립트가 들어가도록)
  const std::wstring script = BuildPageScript();
  const HRESULT added = g_webview->AddScriptToExecuteOnDocumentCreated(
      script.c_str(),
      Callback<ICoreWebView2AddScriptToExecuteOnDocumentCreatedCompletedHandler>(
          [registered = g_webview.Get()](HRESULT, LPCWSTR) -> HRESULT {
            Trace("scripts registered");
            // 그 사이 WebView 를 새로 만들었으면 이 답은 지난 WebView 의 것이다
            if (!g_webview || g_webview.Get() != registered) return S_OK;
            g_webview->Navigate(g_first_url.c_str());
            return S_OK;
          })
          .Get());
  if (FAILED(added)) g_webview->Navigate(g_first_url.c_str());

  if (::GetForegroundWindow() == g_hwnd) {
    g_controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
  }
}

/// WebView2 에 넘기는 옵션
std::wstring BrowserArguments() {
  // Sec-CH-UA 의 "WebView2" 표기로 Google 로그인이 막히는 것을 막는다
  std::wstring args = L"--disable-features=UserAgentClientHint";
  // 마우스 휠 스크롤을 한 번에 뚝뚝 끊기지 않고 미끄러지듯 움직이게 한다.
  // Windows 의 '애니메이션 효과' 가 꺼져 있으면 WebView2 가 이를 끄므로 직접 켠다.
  args += L" --enable-smooth-scrolling";
  // 끄면 GPU 를 쓰지 않고 CPU 로만 그린다 (그래픽 드라이버 문제로 화면이 깨지거나
  // 깜빡일 때를 위한 것). 켜 두면 WebView2 기본대로 GPU 를 쓴다.
  if (!HardwareAcceleration()) args += L" --disable-gpu";
  return args;
}

void CreateWebView() {
  auto options = Microsoft::WRL::Make<CoreWebView2EnvironmentOptions>();
  options->put_AdditionalBrowserArguments(BrowserArguments().c_str());
  const std::wstring user_data = g_data_dir + L"\\WebView2";
  const HRESULT hr = ::CreateCoreWebView2EnvironmentWithOptions(
      nullptr, user_data.c_str(), options.Get(),
      Callback<ICoreWebView2CreateCoreWebView2EnvironmentCompletedHandler>(
          [](HRESULT result, ICoreWebView2Environment* environment) -> HRESULT {
            Trace("webview environment ready: hr=" + std::to_string(result));
            if (FAILED(result) || !environment) {
              ::PostMessageW(g_hwnd, WM_APP_UNAVAILABLE, 0, 0);
              return S_OK;
            }
            const HRESULT started = environment->CreateCoreWebView2Controller(
                g_hwnd,
                Callback<ICoreWebView2CreateCoreWebView2ControllerCompletedHandler>(
                    [](HRESULT result, ICoreWebView2Controller* controller) -> HRESULT {
                      if (FAILED(result) || !controller) {
                        Trace("webview controller failed: hr=" + std::to_string(result));
                        ::PostMessageW(g_hwnd, WM_APP_UNAVAILABLE, 0, 0);
                      } else {
                        OnControllerCreated(controller);
                      }
                      return S_OK;
                    })
                    .Get());
            if (FAILED(started)) ::PostMessageW(g_hwnd, WM_APP_UNAVAILABLE, 0, 0);
            return S_OK;
          })
          .Get());
  if (FAILED(hr)) {
    Trace("webview environment failed: hr=" + std::to_string(hr));
    ::PostMessageW(g_hwnd, WM_APP_UNAVAILABLE, 0, 0);
  }
}

/// 브라우저 프로세스가 끝나 WebView 가 죽었을 때 새로 만든다.
/// 짧은 시간에 여러 번 죽으면(그래픽 드라이버 문제 등) 계속 되풀이하지 않고 알린다.
void RecreateWebView() {
  const ULONGLONG now = ::GetTickCount64();
  g_recreate_times.erase(
      std::remove_if(g_recreate_times.begin(), g_recreate_times.end(),
                     [now](ULONGLONG t) { return now - t > 5 * 60 * 1000; }),
      g_recreate_times.end());
  if (g_recreate_times.size() >= 3) {
    Trace("webview: gave up recreating");
    ShowProgress(false);
    if (!g_tracing) {
      ::MessageBoxW(::IsWindowVisible(g_hwnd) ? g_hwnd : nullptr,
                    L"화면을 그리는 WebView2 가 계속 멈춥니다.\n"
                    L"트레이 메뉴에서 '하드웨어 가속 사용'을 끄거나, 앱을 다시 시작해 주세요.",
                    kAppName, MB_OK | MB_ICONWARNING);
    }
    return;
  }
  g_recreate_times.push_back(now);
  Trace("webview: recreate");
  // 새 WebView 는 처음부터 다시 연다 (스크립트를 넣기 전에 지난 다시 불러오기가 끼어들지 않게)
  ::KillTimer(g_hwnd, kTimerRetryLoad);
  g_retry_delay = 0;
  if (g_controller) g_controller->Close();
  g_webview.Reset();
  g_controller.Reset();
  ShowProgress(true);
  CreateWebView();
}

// ───────── 트레이 메뉴 ─────────
void ShowTrayMenu() {
  HMENU menu = ::CreatePopupMenu();
  if (!menu) return;
  auto check = [](bool on) -> UINT { return MF_STRING | (on ? MF_CHECKED : 0u); };
  const std::wstring open = std::wstring(kAppName) + L" 열기";
  ::AppendMenuW(menu, MF_STRING, kMenuShow, open.c_str());
  ::AppendMenuW(menu, MF_STRING, kMenuReload, L"새로고침");
  ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  ::AppendMenuW(menu, check(g_close_to_tray), kMenuCloseToTray,
                L"닫기 버튼으로 트레이에 숨기기");
  ::AppendMenuW(menu, check(g_autostart), kMenuAutostart, L"Windows 시작 시 자동 실행");
  ::AppendMenuW(menu, check(g_always_on_top), kMenuAlwaysOnTop, L"항상 위에 표시");
  ::AppendMenuW(menu, check(HardwareAcceleration()), kMenuHardwareAcceleration,
                L"하드웨어 가속 사용 (다시 시작)");
  ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  ::AppendMenuW(menu, MF_STRING, kMenuQuit, L"종료");
  ::AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
  const std::wstring version = L"버전 " + Widen(GM_VERSION);
  ::AppendMenuW(menu, MF_STRING | MF_GRAYED, 0, version.c_str());

  POINT cursor;
  ::GetCursorPos(&cursor);
  // 메뉴 밖을 누르면 메뉴가 닫히려면 창이 앞에 있어야 한다
  ::SetForegroundWindow(g_hwnd);
  const UINT command = static_cast<UINT>(::TrackPopupMenu(
      menu, TPM_RETURNCMD | TPM_NONOTIFY | TPM_RIGHTBUTTON, cursor.x, cursor.y, 0,
      g_hwnd, nullptr));
  ::PostMessageW(g_hwnd, WM_NULL, 0, 0);
  ::DestroyMenu(menu);

  switch (command) {
    case kMenuShow:
      ShowMainWindow();
      break;
    case kMenuReload:
      if (g_webview) g_webview->Navigate(kHomeUrl);
      ShowMainWindow();
      break;
    case kMenuCloseToTray:
      g_close_to_tray = !g_close_to_tray;
      g_settings.Set("closeToTray", gm::Json::Bool(g_close_to_tray));
      g_settings.Save();
      break;
    case kMenuAutostart:
      if (SetAutostart(!g_autostart)) g_autostart = !g_autostart;
      break;
    case kMenuAlwaysOnTop:
      g_always_on_top = !g_always_on_top;
      g_settings.Set("alwaysOnTop", gm::Json::Bool(g_always_on_top));
      g_settings.Save();
      ::SetWindowPos(g_hwnd, g_always_on_top ? HWND_TOPMOST : HWND_NOTOPMOST, 0, 0, 0,
                     0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
      break;
    case kMenuHardwareAcceleration:
      // 하드웨어 가속은 WebView2 를 만들 때 정해지므로, 바꾸면 앱을 다시 시작한다
      g_settings.Set("hardwareAcceleration", gm::Json::Bool(!HardwareAcceleration()));
      g_settings.Save();
      Restart();
      break;
    case kMenuQuit:
      Quit();
      break;
  }
}

// ───────── 창 ─────────
void OnHostMessage(HWND hwnd, WPARAM command) {
  switch (command) {
    case kHostMinimize:
      ::PostMessageW(hwnd, WM_SYSCOMMAND, SC_MINIMIZE, 0);
      return;
    case kHostToggleMaximize:
      ::ShowWindow(hwnd, ::IsZoomed(hwnd) ? SW_RESTORE : SW_MAXIMIZE);
      return;
    case kHostClose:
      ::PostMessageW(hwnd, WM_CLOSE, 0, 0);
      return;
  }
  // 끌어서 옮기기·크기 조절: Windows 의 기본 동작에 맡긴다.
  // 그 사이에 단추를 이미 뗐다면 시작하지 않는다 (창이 마우스에 붙어 다니게 된다).
  const int button = ::GetSystemMetrics(SM_SWAPBUTTON) ? VK_RBUTTON : VK_LBUTTON;
  if (!(::GetAsyncKeyState(button) & 0x8000)) return;
  WPARAM hit;
  switch (command) {
    case kHostDrag: hit = HTCAPTION; break;
    case kHostResizeTop: hit = HTTOP; break;
    case kHostResizeTopLeft: hit = HTTOPLEFT; break;
    case kHostResizeTopRight: hit = HTTOPRIGHT; break;
    default: return;
  }
  if (hit != HTCAPTION && ::IsZoomed(hwnd)) return;
  POINT cursor;
  ::GetCursorPos(&cursor);
  ::ReleaseCapture();
  ::SendMessageW(hwnd, WM_NCLBUTTONDOWN, hit, MAKELPARAM(cursor.x, cursor.y));
}

LRESULT CALLBACK WindowProc(HWND hwnd, UINT message, WPARAM wparam, LPARAM lparam) {
  switch (message) {
    case WM_NCCALCSIZE: {
      // 제목 표시줄을 없앤다: 왼쪽·오른쪽·아래 테두리는 기본대로 두고 위쪽만 창 끝까지 쓴다
      RECT* rect = reinterpret_cast<RECT*>(lparam);
      const RECT proposed = *rect;  // 새 창 자리 (화면 좌표)
      const LONG top = rect->top;
      const LRESULT result = ::DefWindowProcW(hwnd, message, wparam, lparam);
      rect->top = top;
      if (::IsZoomed(hwnd)) {
        // 최대화하면 창이 화면보다 테두리만큼 크다: 그만큼 내려야 위가 잘리지 않는다
        const UINT dpi = ::GetDpiForWindow(hwnd);
        rect->top += ::GetSystemMetricsForDpi(SM_CYSIZEFRAME, dpi) +
                     ::GetSystemMetricsForDpi(SM_CXPADDEDBORDER, dpi);
        // 작업 표시줄을 자동으로 숨기면 최대화한 창이 화면을 빈틈없이 덮어 전체 화면 앱으로
        // 여겨지고, 마우스를 가장자리로 가져가도 작업 표시줄이 나오지 않는다.
        // 작업 표시줄이 숨어 있는 쪽을 2픽셀 비워 둔다.
        // (창이 옮겨 갈 모니터: 아직 창은 예전 자리에 있으므로 새 자리로 찾는다)
        const HMONITOR monitor = ::MonitorFromRect(&proposed, MONITOR_DEFAULTTONEAREST);
        g_zoom_monitor = monitor;
        MONITORINFO info = {sizeof info};
        if (::GetMonitorInfoW(monitor, &info)) {
          for (UINT edge : {ABE_BOTTOM, ABE_TOP, ABE_LEFT, ABE_RIGHT}) {
            APPBARDATA bar = {sizeof bar};
            bar.uEdge = edge;
            bar.rc = info.rcMonitor;
            if (!::SHAppBarMessage(ABM_GETAUTOHIDEBAREX, &bar)) continue;
            if (edge == ABE_BOTTOM) rect->bottom -= 2;
            else if (edge == ABE_TOP) rect->top += 2;
            else if (edge == ABE_LEFT) rect->left += 2;
            else rect->right -= 2;
          }
        }
      }
      return wparam ? 0 : result;
    }

    case WM_NCHITTEST: {
      // 페이지가 덮고 있지 않을 때(페이지가 뜨기 전)만 여기로 온다:
      // 맨 위 가장자리로 크기를 바꾸고, 그 아래 띠를 끌어 창을 옮길 수 있게 한다
      const LRESULT hit = ::DefWindowProcW(hwnd, message, wparam, lparam);
      POINT point = {GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam)};
      ::ScreenToClient(hwnd, &point);
      RECT client;
      ::GetClientRect(hwnd, &client);
      if (!::PtInRect(&client, point)) return hit;
      const double s = Scale(hwnd);
      if (!::IsZoomed(hwnd) && point.y < 4 * s) {
        if (point.x < 8 * s) return HTTOPLEFT;
        if (point.x >= client.right - 8 * s) return HTTOPRIGHT;
        return HTTOP;
      }
      return point.y < 40 * s ? HTCAPTION : HTCLIENT;
    }

    case WM_GETMINMAXINFO: {
      MINMAXINFO* info = reinterpret_cast<MINMAXINFO*>(lparam);
      const double s = Scale(hwnd);
      info->ptMinTrackSize.x = static_cast<LONG>(std::lround(420 * s));
      info->ptMinTrackSize.y = static_cast<LONG>(std::lround(480 * s));
      return 0;
    }

    case WM_ERASEBKGND: {
      RECT client;
      ::GetClientRect(hwnd, &client);
      ::FillRect(reinterpret_cast<HDC>(wparam), &client, g_background);
      return 1;
    }

    case WM_WINDOWPOSCHANGED: {
      // 창이 보이거나 숨겨질 때 (WM_SHOWWINDOW 는 SW_SHOWNORMAL 등에서는 오지 않는다)
      const WINDOWPOS* pos = reinterpret_cast<const WINDOWPOS*>(lparam);
      if (pos->flags & (SWP_SHOWWINDOW | SWP_HIDEWINDOW)) SyncWebViewVisibility();
      // 최대화한 채 다른 모니터로 옮겼는데 크기가 같으면 WM_NCCALCSIZE 가 오지 않는다:
      // 작업 표시줄 자동 숨김 여백을 새 모니터에 맞게 다시 계산하게 한다
      static bool refreshing = false;
      if (!refreshing && ::IsZoomed(hwnd) &&
          ::MonitorFromWindow(hwnd, MONITOR_DEFAULTTONEAREST) != g_zoom_monitor) {
        refreshing = true;
        ::SetWindowPos(hwnd, nullptr, 0, 0, 0, 0,
                       SWP_FRAMECHANGED | SWP_NOMOVE | SWP_NOSIZE | SWP_NOZORDER |
                           SWP_NOACTIVATE);
        refreshing = false;
      }
      break;  // WM_SIZE·WM_MOVE 를 받도록 기본 처리로 넘긴다
    }

    case WM_SIZE: {
      SyncWebViewVisibility();
      ResizeWebView();
      LayoutProgress();
      if (wparam != SIZE_MINIMIZED) {
        const bool maximized = wparam == SIZE_MAXIMIZED;
        if (maximized != g_maximized) {
          g_maximized = maximized;
          NotifyMaximized();
        }
        SaveBoundsSoon();
      }
      return 0;
    }

    case WM_MOVE:
      if (g_controller) g_controller->NotifyParentWindowPositionChanged();
      SaveBoundsSoon();
      return 0;

    case WM_DPICHANGED: {
      const RECT* suggested = reinterpret_cast<const RECT*>(lparam);
      ::SetWindowPos(hwnd, nullptr, suggested->left, suggested->top,
                     suggested->right - suggested->left,
                     suggested->bottom - suggested->top, SWP_NOZORDER | SWP_NOACTIVATE);
      return 0;
    }

    case WM_SETFOCUS:
      if (g_controller) {
        g_controller->MoveFocus(COREWEBVIEW2_MOVE_FOCUS_REASON_PROGRAMMATIC);
      }
      return 0;

    case WM_TIMER:
      if (wparam == kTimerSaveBounds) {
        ::KillTimer(hwnd, kTimerSaveBounds);
        SaveBounds();
      } else if (wparam == kTimerQuit) {
        Quit();
      } else if (wparam == kTimerRecreate) {
        ::KillTimer(hwnd, kTimerRecreate);
        RecreateWebView();
      } else if (wparam == kTimerRetryLoad) {
        ::KillTimer(hwnd, kTimerRetryLoad);
        Trace("load error: retrying");
        if (g_webview) g_webview->Navigate(g_first_url.c_str());
      } else if (wparam == kTimerCreate) {
        ::KillTimer(hwnd, kTimerCreate);
        CreateWebView();
      } else if (wparam == kTimerTray) {
        ::KillTimer(hwnd, kTimerTray);
        Trace("tray: retry");
        UpdateTray(true);
      }
      return 0;

    case WM_CLOSE:
      ::KillTimer(hwnd, kTimerSaveBounds);
      SaveBounds();
      if (g_close_to_tray && g_tray_added) {
        ::ShowWindow(hwnd, SW_HIDE);  // 알림을 계속 받기 위해 트레이에 남는다
      } else if (g_close_to_tray) {
        // 트레이 아이콘이 없으면 숨기면 다시 열 방법이 없다: 작업 표시줄로 내린다
        ::ShowWindow(hwnd, SW_MINIMIZE);
      } else {
        Quit();
      }
      return 0;

    case WM_ENDSESSION:
      if (wparam) SaveBounds();
      return 0;

    case WM_APP_TRAY:
      if (LOWORD(lparam) == WM_LBUTTONUP) {
        ShowMainWindow();
      } else if (LOWORD(lparam) == WM_RBUTTONUP || LOWORD(lparam) == WM_CONTEXTMENU) {
        ShowTrayMenu();
      }
      return 0;

    case WM_APP_SECOND_INSTANCE:
      if (wparam) {
        Quit();
      } else {
        ShowMainWindow();
      }
      return 0;

    case WM_APP_TOAST_CLICK:
      // 알림을 누르면 창을 열고, 웹페이지가 해당 대화를 열게 한다 (notification.js)
      ShowMainWindow();
      if (g_webview && wparam) {
        const std::wstring script =
            L"window.__gmNotificationClicked && window.__gmNotificationClicked(" +
            std::to_wstring(wparam) + L");";
        g_webview->ExecuteScript(script.c_str(), nullptr);
      }
      return 0;

    case WM_APP_POST_JSON: {
      std::wstring* json = reinterpret_cast<std::wstring*>(lparam);
      if (g_webview) g_webview->PostWebMessageAsJson(json->c_str());
      delete json;
      return 0;
    }

    case WM_APP_NAVIGATE: {
      std::wstring* url = reinterpret_cast<std::wstring*>(lparam);
      if (g_webview) g_webview->Navigate(url->c_str());
      delete url;
      return 0;
    }

    case WM_APP_HOST:
      OnHostMessage(hwnd, wparam);
      return 0;

    case WM_APP_RECREATE:
      RecreateWebView();
      return 0;

    case WM_APP_UNAVAILABLE:
      if (g_webview_started) {
        // 한 번 떴던 WebView 를 새로 만들다 실패했다: 잠시 뒤 다시 해 본다
        Trace("webview unavailable: retry");
        ::SetTimer(hwnd, kTimerRecreate, 3000, nullptr);
        return 0;
      }
      // (숨긴 채 자동 실행됐으면 부팅이 느릴 수 있으니 몇 분까지 기다린다)
      if (g_create_attempts < (g_started_hidden ? 12 : 5)) {
        // 다시 시작한 직후(하드웨어 가속을 바꿨을 때 등)에는 예전 WebView 프로세스가 아직
        // 정리되는 중이라 실패할 수 있다: 런타임이 없다고 하기 전에 몇 번 더 해 본다
        ++g_create_attempts;
        Trace("webview unavailable: try again");
        ::SetTimer(hwnd, kTimerCreate,
                   g_started_hidden ? std::min(1000u << g_create_attempts, 30000u) : 1000,
                   nullptr);
        return 0;
      }
      ShowProgress(false);
      Trace("webview unavailable");
      // (시간을 재는 중이면 물어보는 창 없이 끝낸다)
      if (!g_tracing) {
        ::MessageBoxW(::IsWindowVisible(hwnd) ? hwnd : nullptr,
                      L"Microsoft Edge WebView2 런타임이 없어 화면을 표시할 수 없습니다.\n"
                      L"WebView2 런타임을 설치한 뒤 다시 실행해 주세요.",
                      kAppName, MB_OK | MB_ICONWARNING);
      }
      Quit();
      return 0;
  }

  if (message == g_msg_taskbar_created && g_msg_taskbar_created) {
    // 탐색기가 다시 시작됐다: 트레이 아이콘과 배지를 다시 올린다
    UpdateTray(true);
    ApplyBadge(true);
    return 0;
  }
  if (message == g_msg_taskbar_button && g_msg_taskbar_button) {
    ApplyBadge(true);
    return 0;
  }
  return ::DefWindowProcW(hwnd, message, wparam, lparam);
}

// ───────── 한 번만 실행 ─────────
std::wstring PipeName() {
  DWORD session = 0;
  ::ProcessIdToSessionId(::GetCurrentProcessId(), &session);
  return std::wstring(kPipePrefix) + L"." + std::to_wstring(session);
}

std::vector<std::wstring> CommandLineArguments() {
  std::vector<std::wstring> args;
  int count = 0;
  LPWSTR* argv = ::CommandLineToArgvW(::GetCommandLineW(), &count);
  if (!argv) return args;
  for (int i = 1; i < count; ++i) args.push_back(argv[i]);
  ::LocalFree(argv);
  return args;
}

bool HasArgument(const std::vector<std::wstring>& args, const wchar_t* flag) {
  return std::find(args.begin(), args.end(), flag) != args.end();
}

/// "--wait-for-exit=<pid>": 앱이 스스로 다시 시작한 것이다 (하드웨어 가속을 바꿨을 때 등).
/// 예전 프로세스가 끝나기를 기다려, 떠나는 프로세스에 인자를 넘기고 끝나 버리지 않게 한다.
void WaitForPreviousInstance(std::vector<std::wstring>* args) {
  const std::wstring flag = L"--wait-for-exit=";
  for (auto it = args->begin(); it != args->end(); ++it) {
    if (it->compare(0, flag.size(), flag) != 0) continue;
    const DWORD pid = std::wcstoul(it->c_str() + flag.size(), nullptr, 10);
    args->erase(it);
    if (pid == 0) return;
    HANDLE process = ::OpenProcess(SYNCHRONIZE, FALSE, pid);
    if (process) {
      ::WaitForSingleObject(process, 10000);
      ::CloseHandle(process);
    }
    return;
  }
}

/// 이미 실행 중인 앱에 인자를 넘긴다 (문자열의 JSON 배열). 넘겼으면 true.
bool HandOffToRunningInstance(const std::vector<std::wstring>& args) {
  // 실행 중인 앱이 자기 창을 앞으로 가져올 수 있게 한다
  ::AllowSetForegroundWindow(ASFW_ANY);
  gm::Json list = gm::Json::Array();
  for (const auto& arg : args) list.push(gm::Json::String(Narrow(arg)));
  const std::string json = list.Dump();

  // 통로는 한 번에 하나만 받고, 상대가 막 시작하는 중이면(부팅 직후 등) 아직 없다:
  // 잠깐씩, 넉넉히 10초 넘게 다시 해 본다
  for (int attempt = 0; attempt < 100; ++attempt) {
    HANDLE pipe = ::CreateFileW(PipeName().c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0,
                                nullptr);
    if (pipe == INVALID_HANDLE_VALUE && ::GetLastError() == ERROR_FILE_NOT_FOUND) {
      // 1.6.2 까지는 세션 번호 없는 이름을 썼다 (예전 버전이 트레이에 떠 있을 때)
      pipe = ::CreateFileW(kPipePrefix, GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr);
      if (pipe == INVALID_HANDLE_VALUE) ::SetLastError(ERROR_FILE_NOT_FOUND);
    }
    if (pipe != INVALID_HANDLE_VALUE) {
      DWORD written = 0;
      const BOOL ok = ::WriteFile(pipe, json.data(), static_cast<DWORD>(json.size()),
                                  &written, nullptr);
      ::CloseHandle(pipe);
      return ok != FALSE;
    }
    if (::GetLastError() == ERROR_PIPE_BUSY) {
      ::WaitNamedPipeW(PipeName().c_str(), 200);
    } else {
      ::Sleep(100);
    }
  }
  return false;
}

/// 통로의 보안 설정: 이 사용자와 시스템만 열 수 있다. (기본 설정은 누구나 읽기로 열 수 있어,
/// 다른 사용자가 통로를 붙잡고 있으면 두 번째 실행이 앱을 찾지 못한다)
PSECURITY_DESCRIPTOR PipeSecurity() {
  static PSECURITY_DESCRIPTOR descriptor = []() -> PSECURITY_DESCRIPTOR {
    PSECURITY_DESCRIPTOR result = nullptr;
    HANDLE token = nullptr;
    if (!::OpenProcessToken(::GetCurrentProcess(), TOKEN_QUERY, &token)) return nullptr;
    DWORD size = 0;
    ::GetTokenInformation(token, TokenUser, nullptr, 0, &size);
    std::vector<BYTE> buffer(size);
    LPWSTR sid = nullptr;
    if (size > 0 && ::GetTokenInformation(token, TokenUser, buffer.data(), size, &size) &&
        ::ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(buffer.data())->User.Sid,
                                 &sid)) {
      const std::wstring sddl = L"D:P(A;;GA;;;" + std::wstring(sid) + L")(A;;GA;;;SY)";
      ::LocalFree(sid);
      if (!::ConvertStringSecurityDescriptorToSecurityDescriptorW(
              sddl.c_str(), SDDL_REVISION_1, &result, nullptr)) {
        result = nullptr;
      }
    }
    ::CloseHandle(token);
    return result;
  }();
  return descriptor;
}

/// 통로를 하나 연다. [first]: 이 이름의 통로가 아직 없어야 한다 (남이 먼저 만든 통로는 쓰지 않는다)
HANDLE CreatePipeInstance(bool first) {
  SECURITY_ATTRIBUTES security = {sizeof security};
  security.lpSecurityDescriptor = PipeSecurity();
  return ::CreateNamedPipeW(
      PipeName().c_str(), PIPE_ACCESS_INBOUND | (first ? FILE_FLAG_FIRST_PIPE_INSTANCE : 0),
      PIPE_TYPE_BYTE | PIPE_READMODE_BYTE | PIPE_WAIT | PIPE_REJECT_REMOTE_CLIENTS,
      PIPE_UNLIMITED_INSTANCES, 0, 4096, 0,
      security.lpSecurityDescriptor ? &security : nullptr);
}

/// 연결된 상대가 보낸 것을 읽는다. 상대는 보내자마자 닫는다. 보내지도 닫지도 않는 상대에
/// 묶여 있지 않게 2초만 기다린다.
std::string ReadPipeMessage(HANDLE pipe) {
  std::string text;
  char buf[1024];
  const ULONGLONG deadline = ::GetTickCount64() + 2000;
  while (text.size() < 65536) {
    DWORD available = 0;
    if (!::PeekNamedPipe(pipe, nullptr, 0, nullptr, &available, nullptr)) {
      // 상대가 닫았다: 남은 것을 마저 읽는다 (상대가 없으므로 막히지 않는다)
      DWORD n = 0;
      while (text.size() < 65536 && ::ReadFile(pipe, buf, sizeof buf, &n, nullptr) && n > 0) {
        text.append(buf, n);
      }
      break;
    }
    if (available == 0) {
      if (::GetTickCount64() >= deadline) break;
      ::Sleep(10);
      continue;
    }
    DWORD n = 0;
    const DWORD want = std::min<DWORD>(available, static_cast<DWORD>(sizeof buf));
    if (!::ReadFile(pipe, buf, want, &n, nullptr) || n == 0) {
      break;
    }
    text.append(buf, n);
  }
  return text;
}

/// 나중에 실행된 앱이 넘기는 인자를 받는다
DWORD WINAPI PipeServer(LPVOID) {
  HANDLE pipe = INVALID_HANDLE_VALUE;
  for (;;) {
    if (pipe == INVALID_HANDLE_VALUE) {
      pipe = CreatePipeInstance(true);
      if (pipe == INVALID_HANDLE_VALUE) {
        // (다시 시작하는 중이라 예전 프로세스의 통로가 아직 남아 있을 수 있다)
        ::Sleep(1000);
        continue;
      }
    }
    // (ERROR_PIPE_CONNECTED: 부르기 전에 이미 연결됐다. ERROR_NO_DATA: 그사이 보내고 닫았다)
    const bool connected = ::ConnectNamedPipe(pipe, nullptr) ||
                           ::GetLastError() == ERROR_PIPE_CONNECTED ||
                           ::GetLastError() == ERROR_NO_DATA;
    // 다음 상대를 받을 통로를 먼저 열어 둔다 (이름이 비는 틈이 없게)
    HANDLE next = CreatePipeInstance(false);
    std::string text;
    if (connected) text = ReadPipeMessage(pipe);
    ::DisconnectNamedPipe(pipe);
    ::CloseHandle(pipe);
    pipe = next;

    gm::Json args;
    if (!connected || !gm::Json::Parse(text, &args) || !args.is_array()) continue;
    bool quit = false;
    for (const auto& arg : args.items()) {
      if (arg.as_string() == "--quit") quit = true;
    }
    ::PostMessageW(g_hwnd, WM_APP_SECOND_INSTANCE, quit ? 1 : 0, 0);
  }
}

bool CreateMainWindow(bool hidden) {
  WNDCLASSEXW progress = {sizeof progress};
  progress.lpfnWndProc = ProgressProc;
  progress.hInstance = g_instance;
  progress.lpszClassName = kProgressClass;
  ::RegisterClassExW(&progress);

  WNDCLASSEXW cls = {sizeof cls};
  cls.lpfnWndProc = WindowProc;
  cls.hInstance = g_instance;
  cls.hCursor = ::LoadCursorW(nullptr, IDC_ARROW);
  cls.hIcon = ::LoadIconW(g_instance, MAKEINTRESOURCEW(IDI_APP));
  cls.hIconSm = static_cast<HICON>(
      ::LoadImageW(g_instance, MAKEINTRESOURCEW(IDI_APP), IMAGE_ICON,
                   ::GetSystemMetrics(SM_CXSMICON), ::GetSystemMetrics(SM_CYSMICON),
                   LR_DEFAULTCOLOR | LR_SHARED));
  cls.lpszClassName = kWindowClass;
  if (!::RegisterClassExW(&cls)) return false;

  const RECT r = InitialWindowRect();
  g_hwnd = ::CreateWindowExW(0, kWindowClass, kAppName,
                             WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN, r.left, r.top,
                             r.right - r.left, r.bottom - r.top, nullptr, nullptr,
                             g_instance, nullptr);
  if (!g_hwnd) return false;
  ApplyFrameBrightness();
  // 위쪽 테두리를 없앤 것(WM_NCCALCSIZE)이 반영되도록 창 틀을 다시 계산하게 한다
  ::SetWindowPos(g_hwnd, g_always_on_top ? HWND_TOPMOST : HWND_NOTOPMOST, r.left, r.top,
                 r.right - r.left, r.bottom - r.top, SWP_FRAMECHANGED | SWP_NOACTIVATE);

  g_progress = ::CreateWindowExW(0, kProgressClass, L"", WS_CHILD | WS_CLIPSIBLINGS, 0, 0,
                                 0, 0, g_hwnd, nullptr, g_instance, nullptr);

  const bool maximized = g_settings.GetBool("maximized", false);
  if (hidden) {
    g_show_maximized = maximized;
  } else {
    ::ShowWindow(g_hwnd, maximized ? SW_SHOWMAXIMIZED : SW_SHOWNORMAL);
    ::SetForegroundWindow(g_hwnd);
    ShowProgress(true);
  }
  return true;
}

}  // namespace

int APIENTRY wWinMain(_In_ HINSTANCE instance, _In_opt_ HINSTANCE, _In_ wchar_t*,
                      _In_ int) {
  g_instance = instance;
  g_trace_start = ::GetTickCount64();
  g_tracing = EnvVar(L"GM_TRACE") == L"1";
  Trace("start");

  std::vector<std::wstring> args = CommandLineArguments();
  WaitForPreviousInstance(&args);

  // 이미 실행 중이면 그쪽에 인자를 넘기고 여기서 끝난다
  ::CreateMutexW(nullptr, TRUE, kMutexName);
  if (::GetLastError() == ERROR_ALREADY_EXISTS) {
    HandOffToRunningInstance(args);
    return 0;
  }
  // 끝낼 앱이 없었다
  if (HasArgument(args, L"--quit")) return 0;

  ::CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
  AllowDarkMenus();

  g_data_dir = FindDataDir();
  g_settings.Load(g_data_dir + L"\\shared_preferences.json");
  g_close_to_tray = g_settings.GetBool("closeToTray", true);
  g_always_on_top = g_settings.GetBool("alwaysOnTop", false);
  g_autostart = AutostartEnabled();
  // (작업 관리자에서 꺼 둔 동안에도 경로는 고쳐 둔다: 나중에 다시 켜면 이 파일이 실행된다)
  RefreshAutostart();
  // (시험용: 기록을 켰을 때만, 처음 여는 주소를 바꿔 오류 화면을 볼 수 있다)
  if (g_tracing && !EnvVar(L"GM_TRACE_URL").empty()) g_first_url = EnvVar(L"GM_TRACE_URL");
  LoadPageChrome();
  g_background = ::CreateSolidBrush(ChromeColorRef());
  Trace("settings ready");

  // 창을 만들기 전에 앱 ID 를 정한다 (작업 표시줄 단추와 알림이 같은 앱으로 묶인다)
  gm::ToastInit(kAppName);
  Trace("notifications ready");

  g_msg_taskbar_created = ::RegisterWindowMessageW(L"TaskbarCreated");
  g_msg_taskbar_button = ::RegisterWindowMessageW(L"TaskbarButtonCreated");
  g_started_hidden = HasArgument(args, L"--hidden");
  if (!CreateMainWindow(g_started_hidden)) return 1;
  Trace("window shown");

  UpdateTray(true);
  ::CloseHandle(::CreateThread(nullptr, 0, PipeServer, nullptr, 0, nullptr));
  CreateWebView();

  // 종료 시간을 재기 위한 것: 정해 둔 시간(초) 뒤에 스스로 끝낸다
  const int quit_after = _wtoi(EnvVar(L"GM_TRACE_QUIT_AFTER").c_str());
  if (g_tracing && quit_after > 0) {
    ::SetTimer(g_hwnd, kTimerQuit, static_cast<UINT>(quit_after) * 1000, nullptr);
  }

  MSG msg;
  while (::GetMessageW(&msg, nullptr, 0, 0) > 0) {
    ::TranslateMessage(&msg);
    ::DispatchMessageW(&msg);
  }
  return 0;
}
