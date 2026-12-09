// Windows 알림(토스트)과, 알림에 앱 이름·아이콘을 붙이기 위한 시작 메뉴 바로 가기.
#pragma once

#include <windows.h>

#include <string>

namespace gm {

/// 앱을 시작할 때 한 번 부른다. 이 프로세스의 앱 ID 를 정하고 시작 메뉴 바로 가기를 맞춘다.
/// 알림을 쓸 수 없는 환경이면 false.
bool ToastInit(const std::wstring& app_name);

/// 알림을 띄운다. 사용자가 알림을 누르면 [window] 에 [click_message] 를 보낸다(PostMessage).
/// [tag] 는 그 메시지의 wParam 으로 돌려준다 (어느 알림을 눌렀는지).
void ToastShow(const std::wstring& title, const std::wstring& body, HWND window,
               UINT click_message, WPARAM tag);

}  // namespace gm
