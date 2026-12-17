// core.cpp 확인. 실패하면 0 이 아닌 값으로 끝난다.
#include <cstdio>
#include <string>
#include <vector>

#include "../src/core.h"

static int failures = 0;

#define CHECK(cond)                                                \
  do {                                                             \
    if (!(cond)) {                                                 \
      std::printf("FAIL %s:%d  %s\n", __FILE__, __LINE__, #cond); \
      ++failures;                                                  \
    }                                                              \
  } while (0)

int main() {
  using gm::Json;

  // JSON: 페이지가 보내는 메시지
  {
    // (MSVC 는 매크로 인자 안의 raw 문자열을 제대로 다루지 못하므로 변수에 먼저 담는다)
    const std::string text =
        R"({"id":7,"name":"gmTheme","args":[1250068,64,[0,120.5,300,800],false]})";
    Json m;
    CHECK(Json::Parse(text, &m));
    CHECK(m.find("id")->as_number() == 7);
    CHECK(m.find("name")->as_string() == "gmTheme");
    const Json& args = *m.find("args");
    CHECK(args.items().size() == 4);
    CHECK(args.at(0).as_number() == 1250068);
    CHECK(args.at(2).items().size() == 4);
    CHECK(args.at(3).is_bool() && !args.at(3).as_bool(true));
    CHECK(args.at(9).type() == Json::Type::Null);
    CHECK(m.find("none") == nullptr);
  }
  // JSON: 문자열 이스케이프와 한글
  {
    const std::string text = R"(["a\"b\\c\n", "\ud55c\uae00", "\ud83d\ude00", "한글"])";
    Json m;
    CHECK(Json::Parse(text, &m));
    CHECK(m.at(0).as_string() == "a\"b\\c\n");
    CHECK(m.at(1).as_string() == "한글");
    CHECK(m.at(2).as_string() == "\xF0\x9F\x98\x80");
    CHECK(m.at(3).as_string() == "한글");
    CHECK(m.Dump() == "[\"a\\\"b\\\\c\\n\",\"한글\",\"\xF0\x9F\x98\x80\",\"한글\"]");
  }
  // JSON: 잘못된 입력
  {
    Json m;
    CHECK(!Json::Parse("", &m));
    CHECK(!Json::Parse("{", &m));
    CHECK(!Json::Parse("[1,]", &m));
    CHECK(!Json::Parse("{\"a\":1} x", &m));
    CHECK(!Json::Parse("\"abc", &m));
    CHECK(!Json::Parse("nul", &m));
    std::string deep(200, '[');
    CHECK(!Json::Parse(deep, &m));
  }
  // JSON: 설정 파일 (Flutter 의 shared_preferences.json 과 같은 모양)
  {
    const std::string text =
        R"({"flutter.closeToTray":true,"flutter.x":100.0,"flutter.w":1100.5,)"
        R"("flutter.count":3,"flutter.pageChrome":["4279440148","64.0"]})";
    const std::string expected =
        R"({"flutter.closeToTray":true,"flutter.x":250.0,"flutter.w":1100.5,)"
        R"("flutter.count":3,"flutter.pageChrome":["4279440148","64.0"],)"
        R"("flutter.alwaysOnTop":false})";
    Json prefs;
    CHECK(Json::Parse(text, &prefs));
    prefs.set("flutter.x", Json::Number(250));
    prefs.set("flutter.alwaysOnTop", Json::Bool(false));
    const std::string out = prefs.Dump();
    CHECK(out == expected);
    CHECK(Json::Number(0.1).Dump() == "0.1");
    CHECK(Json::Number(-12).Dump() == "-12.0");
    CHECK(Json::Number(1234.5678).Dump() == "1234.5678");
  }

  // 주소
  {
    using gm::IsInternalUrl;
    CHECK(IsInternalUrl("https://messages.google.com/web/"));
    CHECK(IsInternalUrl("https://google.com"));
    CHECK(IsInternalUrl("HTTPS://Accounts.Google.com/signin?x=1"));
    CHECK(IsInternalUrl("https://www.google.co.kr/"));
    CHECK(IsInternalUrl("https://accounts.youtube.com/accounts/SetSID"));
    CHECK(IsInternalUrl("https://messages.google.com:443/web"));
    CHECK(IsInternalUrl("about:blank"));
    CHECK(IsInternalUrl("blob:https://messages.google.com/1234"));
    CHECK(!IsInternalUrl("blob:https://evil.example/1234"));
    CHECK(!IsInternalUrl("blob:blob:https://evil.example/1234"));
    CHECK(IsInternalUrl("data:text/html,hi"));
    CHECK(!IsInternalUrl("http://messages.google.com/web/"));
    CHECK(!IsInternalUrl("https://example.com/"));
    CHECK(!IsInternalUrl("https://google.com.evil.example/"));
    CHECK(!IsInternalUrl("https://evilgoogle.com/"));
    CHECK(!IsInternalUrl("https://google.com@evil.example/"));
    CHECK(!IsInternalUrl("https://messages.google.com:pw@evil.example/"));
    CHECK(!IsInternalUrl("https://evil.example\\@google.com/"));
    CHECK(!IsInternalUrl("https://evil.example/?q=.google.com"));
    CHECK(!IsInternalUrl("https://evil.example#.google.com"));
    CHECK(!IsInternalUrl("https://www.youtube.com/"));
    CHECK(!IsInternalUrl("javascript:alert(1)"));
    CHECK(!IsInternalUrl("file:///C:/x.html"));
    CHECK(!IsInternalUrl("messages.google.com"));
    CHECK(!IsInternalUrl(""));

    using gm::IsAppUrl;
    CHECK(IsAppUrl("https://messages.google.com/web/conversations/1"));
    CHECK(IsAppUrl("https://accounts.google.com/signin"));
    CHECK(!IsAppUrl("https://maps.google.com/?q=37.5,127"));
    CHECK(!IsAppUrl("https://www.google.com/maps/place/x"));
    CHECK(!IsAppUrl("https://docs.google.com/document/d/x"));
    CHECK(!IsAppUrl("http://messages.google.com/web/"));
    CHECK(!IsAppUrl("https://messages.google.com.evil.example/"));

    using gm::IsExternalUrl;
    CHECK(IsExternalUrl("https://example.com/a?b"));
    CHECK(IsExternalUrl("http://example.com"));
    CHECK(IsExternalUrl("mailto:someone@example.com"));
    CHECK(IsExternalUrl("tel:+821012345678"));
    CHECK(!IsExternalUrl("file:///C:/Windows/System32/calc.exe"));
    CHECK(!IsExternalUrl("ms-settings:"));
    CHECK(!IsExternalUrl("C:\\Windows\\System32\\calc.exe"));
    CHECK(!IsExternalUrl("calc.exe"));

    std::string scheme, host;
    CHECK(gm::ParseUrl("https://[::1]:8080/x", &scheme, &host) && host == "[::1]");
    CHECK(gm::ParseUrl("mailto:a@b.c", &scheme, &host) && scheme == "mailto" && host.empty());
  }

  // 제목의 안 읽은 개수
  CHECK(gm::UnreadFromTitle("(3) Google 메시지") == 3);
  CHECK(gm::UnreadFromTitle("(12) Messages") == 12);
  CHECK(gm::UnreadFromTitle("(9+) Messages") == 9);
  {
    bool more = true;
    CHECK(gm::UnreadFromTitle("(3) Messages", &more) == 3 && !more);
    CHECK(gm::UnreadFromTitle("(9+) Messages", &more) == 9 && more);
    CHECK(gm::UnreadFromTitle("(9+ Messages", &more) == 0 && !more);
  }
  CHECK(gm::UnreadFromTitle("Google 메시지") == 0);
  CHECK(gm::UnreadFromTitle("(abc) x") == 0);
  CHECK(gm::UnreadFromTitle("(3 x") == 0);
  CHECK(gm::UnreadFromTitle("()") == 0);
  CHECK(gm::UnreadFromTitle("") == 0);

  // 색 밝기
  CHECK(gm::IsDarkColor(0x131314));
  CHECK(gm::IsDarkColor(0x000000));
  CHECK(gm::IsDarkColor(0x1F1F1F));
  CHECK(!gm::IsDarkColor(0xFFFFFF));
  CHECK(!gm::IsDarkColor(0xF0F4F9));

  // Base64
  {
    std::vector<uint8_t> bytes;
    CHECK(gm::Base64Decode("aGVsbG8=", &bytes));
    CHECK(std::string(bytes.begin(), bytes.end()) == "hello");
    CHECK(gm::Base64Decode("aGVsbG8h", &bytes) && bytes.size() == 6);
    CHECK(!gm::Base64Decode("a*b", &bytes));
    CHECK(gm::DecodeDataUrl("data:image/png;base64,iVBORw0KGgo=", &bytes));
    CHECK(bytes.size() == 8 && bytes[0] == 0x89 && bytes[1] == 'P');
    CHECK(!gm::DecodeDataUrl("data:image/png,abc", &bytes));
    CHECK(!gm::DecodeDataUrl("https://example.com/a.png", &bytes));
    CHECK(!gm::DecodeDataUrl("data:image/png;base64,", &bytes));
  }

  if (failures) {
    std::printf("%d failure(s)\n", failures);
    return 1;
  }
  std::printf("core tests passed\n");
  return 0;
}
