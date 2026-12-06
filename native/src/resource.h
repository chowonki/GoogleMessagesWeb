// 실행 파일에 넣는 것들 (app.rc.in)
#pragma once

// 아이콘. 번호가 가장 작은 것이 실행 파일의 아이콘이 된다.
#define IDI_APP 101
#define IDI_TRAY 102
// 작업 표시줄 배지: 1 ~ 9, 그리고 9+
#define IDI_BADGE_1 111
#define IDI_BADGE_9PLUS 120

// 페이지에 넣는 스크립트 (넣는 순서대로)
#define IDR_JS_FIRST 201
#define IDR_JS_HOST 201
#define IDR_JS_THEME 202
#define IDR_JS_NOTIFICATION 203
#define IDR_JS_CONTEXT_MENU 204
#define IDR_JS_LIVE_TEXT 205
#define IDR_JS_CONTACT_NUMBER 206
#define IDR_JS_LAST 206
