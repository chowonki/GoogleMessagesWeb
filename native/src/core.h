// Windows API 를 쓰지 않는 부분: JSON, 주소 판별, 제목의 안 읽은 개수, 색 밝기, Base64.
// (Linux 에서도 빌드해 test/core_test.cpp 로 확인한다)
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace gm {

class Json {
 public:
  enum class Type { Null, Bool, Number, String, Array, Object };

  Json() = default;
  static Json Bool(bool v);
  /// 실수. 정수 값이어도 "100.0" 처럼 소수점을 붙여 쓴다 (설정 파일을 Flutter 앱과 함께 쓰기 위해).
  static Json Number(double v);
  static Json String(std::string v);
  static Json Array();
  static Json Object();

  Type type() const { return type_; }
  bool is_bool() const { return type_ == Type::Bool; }
  bool is_number() const { return type_ == Type::Number; }
  bool is_string() const { return type_ == Type::String; }
  bool is_array() const { return type_ == Type::Array; }
  bool is_object() const { return type_ == Type::Object; }

  bool as_bool(bool fallback = false) const { return is_bool() ? bool_ : fallback; }
  double as_number(double fallback = 0) const { return is_number() ? number_ : fallback; }
  const std::string& as_string() const { return string_; }
  const std::vector<Json>& items() const { return items_; }

  /// 배열의 i 번째. 없으면 null 값.
  const Json& at(size_t i) const;
  /// 객체의 값. 없으면 nullptr.
  const Json* find(const std::string& key) const;
  void set(const std::string& key, Json value);
  void push(Json value);

  static bool Parse(const std::string& text, Json* out);
  std::string Dump() const;

 private:
  Type type_ = Type::Null;
  bool bool_ = false;
  double number_ = 0;
  bool integer_ = false;  // 읽을 때 소수점 없이 적혀 있던 수: 그대로 정수로 쓴다
  std::string string_;
  std::vector<Json> items_;
  std::vector<std::pair<std::string, Json>> members_;

  friend class JsonParser;
};

/// JSON 문자열 리터럴 (따옴표 포함)
std::string JsonQuote(const std::string& s);

/// 주소의 스킴과 호스트 (소문자). 스킴이 없으면 false.
bool ParseUrl(const std::string& url, std::string* scheme, std::string* host);

/// 창 안에서 열 주소: Google 메시지와 Google 계정 로그인 화면
bool IsInternalUrl(const std::string& url);

/// 새 창으로 열려는 링크 중 앱 창 안에서 열 주소: Google 메시지와 Google 계정 로그인만.
/// (메시지 속 지도·문서 같은 다른 Google 링크는 창을 덮어 버리지 않게 브라우저로 연다)
bool IsAppUrl(const std::string& url);

/// 기본 브라우저(또는 메일·전화 앱)로 넘겨도 되는 주소
bool IsExternalUrl(const std::string& url);

/// 페이지 제목 맨 앞의 "(3)" · "(9+)" 에서 안 읽은 개수를 읽는다. 없으면 0.
/// [more]: 개수 뒤에 "+" 가 붙어 있었다 (그보다 많다)
int UnreadFromTitle(const std::string& title, bool* more = nullptr);

/// 0xRRGGBB 색이 어두운 색인지 (어두우면 그 위의 글자·아이콘을 밝게 그린다)
bool IsDarkColor(uint32_t rgb);

bool Base64Decode(const std::string& text, std::vector<uint8_t>* out);

/// "data:image/png;base64,...." 의 내용. 형식이 다르면 false.
bool DecodeDataUrl(const std::string& data_url, std::vector<uint8_t>* out);

}  // namespace gm
