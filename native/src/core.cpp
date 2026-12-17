#include "core.h"

#include <cmath>
#include <cstdio>
#include <cstdlib>

namespace gm {

// ───────── JSON ─────────
Json Json::Bool(bool v) {
  Json j;
  j.type_ = Type::Bool;
  j.bool_ = v;
  return j;
}

Json Json::Number(double v) {
  Json j;
  j.type_ = Type::Number;
  j.number_ = v;
  return j;
}

Json Json::String(std::string v) {
  Json j;
  j.type_ = Type::String;
  j.string_ = std::move(v);
  return j;
}

Json Json::Array() {
  Json j;
  j.type_ = Type::Array;
  return j;
}

Json Json::Object() {
  Json j;
  j.type_ = Type::Object;
  return j;
}

const Json& Json::at(size_t i) const {
  static const Json null;
  return i < items_.size() ? items_[i] : null;
}

const Json* Json::find(const std::string& key) const {
  for (const auto& m : members_) {
    if (m.first == key) return &m.second;
  }
  return nullptr;
}

void Json::set(const std::string& key, Json value) {
  for (auto& m : members_) {
    if (m.first == key) {
      m.second = std::move(value);
      return;
    }
  }
  members_.emplace_back(key, std::move(value));
}

void Json::push(Json value) { items_.push_back(std::move(value)); }

std::string JsonQuote(const std::string& s) {
  std::string out = "\"";
  for (unsigned char c : s) {
    switch (c) {
      case '"': out += "\\\""; break;
      case '\\': out += "\\\\"; break;
      case '\n': out += "\\n"; break;
      case '\r': out += "\\r"; break;
      case '\t': out += "\\t"; break;
      default:
        if (c < 0x20) {
          char buf[8];
          std::snprintf(buf, sizeof buf, "\\u%04x", c);
          out += buf;
        } else {
          out += static_cast<char>(c);
        }
    }
  }
  out += '"';
  return out;
}

std::string Json::Dump() const {
  switch (type_) {
    case Type::Null: return "null";
    case Type::Bool: return bool_ ? "true" : "false";
    case Type::Number: {
      if (!std::isfinite(number_)) return "null";
      char buf[40];
      if (integer_) {
        std::snprintf(buf, sizeof buf, "%.0f", number_);
        return buf;
      }
      if (number_ == std::floor(number_) && std::fabs(number_) < 1e15) {
        std::snprintf(buf, sizeof buf, "%.1f", number_);
        return buf;
      }
      std::snprintf(buf, sizeof buf, "%.17g", number_);
      // 되읽었을 때 같은 값이 되는 가장 짧은 표기를 찾는다
      for (int precision = 1; precision < 17; ++precision) {
        char shorter[40];
        std::snprintf(shorter, sizeof shorter, "%.*g", precision, number_);
        if (std::strtod(shorter, nullptr) == number_) {
          std::snprintf(buf, sizeof buf, "%s", shorter);
          break;
        }
      }
      std::string s = buf;
      if (s.find_first_of(".eE") == std::string::npos) s += ".0";
      return s;
    }
    case Type::String: return JsonQuote(string_);
    case Type::Array: {
      std::string out = "[";
      for (size_t i = 0; i < items_.size(); ++i) {
        if (i) out += ',';
        out += items_[i].Dump();
      }
      return out + "]";
    }
    case Type::Object: {
      std::string out = "{";
      for (size_t i = 0; i < members_.size(); ++i) {
        if (i) out += ',';
        out += JsonQuote(members_[i].first) + ":" + members_[i].second.Dump();
      }
      return out + "}";
    }
  }
  return "null";
}

class JsonParser {
 public:
  explicit JsonParser(const std::string& text) : s_(text) {}

  bool ParseDocument(Json* out) {
    if (!Value(out, 0)) return false;
    Space();
    return i_ == s_.size();
  }

 private:
  const std::string& s_;
  size_t i_ = 0;

  void Space() {
    while (i_ < s_.size() &&
           (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\n' || s_[i_] == '\r')) {
      ++i_;
    }
  }

  bool Literal(const char* word) {
    size_t n = 0;
    while (word[n]) ++n;
    if (s_.compare(i_, n, word) != 0) return false;
    i_ += n;
    return true;
  }

  static void AppendUtf8(uint32_t cp, std::string* out) {
    if (cp < 0x80) {
      *out += static_cast<char>(cp);
    } else if (cp < 0x800) {
      *out += static_cast<char>(0xC0 | (cp >> 6));
      *out += static_cast<char>(0x80 | (cp & 0x3F));
    } else if (cp < 0x10000) {
      *out += static_cast<char>(0xE0 | (cp >> 12));
      *out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      *out += static_cast<char>(0x80 | (cp & 0x3F));
    } else {
      *out += static_cast<char>(0xF0 | (cp >> 18));
      *out += static_cast<char>(0x80 | ((cp >> 12) & 0x3F));
      *out += static_cast<char>(0x80 | ((cp >> 6) & 0x3F));
      *out += static_cast<char>(0x80 | (cp & 0x3F));
    }
  }

  bool Hex4(uint32_t* out) {
    if (i_ + 4 > s_.size()) return false;
    uint32_t v = 0;
    for (int k = 0; k < 4; ++k) {
      const char c = s_[i_++];
      v <<= 4;
      if (c >= '0' && c <= '9') v |= static_cast<uint32_t>(c - '0');
      else if (c >= 'a' && c <= 'f') v |= static_cast<uint32_t>(c - 'a' + 10);
      else if (c >= 'A' && c <= 'F') v |= static_cast<uint32_t>(c - 'A' + 10);
      else return false;
    }
    *out = v;
    return true;
  }

  bool StringBody(std::string* out) {
    if (i_ >= s_.size() || s_[i_] != '"') return false;
    ++i_;
    while (i_ < s_.size()) {
      const char c = s_[i_++];
      if (c == '"') return true;
      if (c != '\\') {
        *out += c;
        continue;
      }
      if (i_ >= s_.size()) return false;
      const char e = s_[i_++];
      switch (e) {
        case '"': *out += '"'; break;
        case '\\': *out += '\\'; break;
        case '/': *out += '/'; break;
        case 'b': *out += '\b'; break;
        case 'f': *out += '\f'; break;
        case 'n': *out += '\n'; break;
        case 'r': *out += '\r'; break;
        case 't': *out += '\t'; break;
        case 'u': {
          uint32_t cp;
          if (!Hex4(&cp)) return false;
          if (cp >= 0xD800 && cp < 0xDC00 && i_ + 1 < s_.size() &&
              s_[i_] == '\\' && s_[i_ + 1] == 'u') {
            const size_t saved = i_;
            i_ += 2;
            uint32_t low;
            if (!Hex4(&low)) return false;
            if (low >= 0xDC00 && low < 0xE000) {
              cp = 0x10000 + ((cp - 0xD800) << 10) + (low - 0xDC00);
            } else {
              i_ = saved;
            }
          }
          if (cp >= 0xD800 && cp < 0xE000) cp = 0xFFFD;  // 짝이 없는 대리 문자
          AppendUtf8(cp, out);
          break;
        }
        default: return false;
      }
    }
    return false;
  }

  bool Value(Json* out, int depth) {
    if (depth > 64) return false;
    Space();
    if (i_ >= s_.size()) return false;
    const char c = s_[i_];
    if (c == '{') {
      ++i_;
      *out = Json::Object();
      Space();
      if (i_ < s_.size() && s_[i_] == '}') {
        ++i_;
        return true;
      }
      for (;;) {
        Space();
        std::string key;
        if (!StringBody(&key)) return false;
        Space();
        if (i_ >= s_.size() || s_[i_++] != ':') return false;
        Json value;
        if (!Value(&value, depth + 1)) return false;
        out->set(key, std::move(value));
        Space();
        if (i_ >= s_.size()) return false;
        const char d = s_[i_++];
        if (d == '}') return true;
        if (d != ',') return false;
      }
    }
    if (c == '[') {
      ++i_;
      *out = Json::Array();
      Space();
      if (i_ < s_.size() && s_[i_] == ']') {
        ++i_;
        return true;
      }
      for (;;) {
        Json value;
        if (!Value(&value, depth + 1)) return false;
        out->push(std::move(value));
        Space();
        if (i_ >= s_.size()) return false;
        const char d = s_[i_++];
        if (d == ']') return true;
        if (d != ',') return false;
      }
    }
    if (c == '"') {
      std::string text;
      if (!StringBody(&text)) return false;
      *out = Json::String(std::move(text));
      return true;
    }
    if (c == 't') {
      *out = Json::Bool(true);
      return Literal("true");
    }
    if (c == 'f') {
      *out = Json::Bool(false);
      return Literal("false");
    }
    if (c == 'n') {
      *out = Json();
      return Literal("null");
    }
    // 수
    const size_t start = i_;
    if (s_[i_] == '-') ++i_;
    bool digits = false, fraction = false;
    while (i_ < s_.size()) {
      const char d = s_[i_];
      if (d >= '0' && d <= '9') {
        digits = true;
      } else if (d == '.' || d == 'e' || d == 'E' || d == '+' || d == '-') {
        fraction = true;
      } else {
        break;
      }
      ++i_;
    }
    if (!digits) return false;
    const std::string number = s_.substr(start, i_ - start);
    char* end = nullptr;
    const double v = std::strtod(number.c_str(), &end);
    if (end == number.c_str() || *end != '\0') return false;
    *out = Json::Number(v);
    out->integer_ = !fraction;
    return true;
  }
};

bool Json::Parse(const std::string& text, Json* out) {
  Json value;
  JsonParser parser(text);
  if (!parser.ParseDocument(&value)) return false;
  *out = std::move(value);
  return true;
}

// ───────── 주소 ─────────
static char Lower(char c) {
  return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

static bool EndsWith(const std::string& s, const char* suffix) {
  const std::string t = suffix;
  return s.size() >= t.size() && s.compare(s.size() - t.size(), t.size(), t) == 0;
}

bool ParseUrl(const std::string& url, std::string* scheme, std::string* host) {
  scheme->clear();
  host->clear();
  size_t begin = 0;
  while (begin < url.size() && static_cast<unsigned char>(url[begin]) <= ' ') ++begin;
  size_t colon = begin;
  while (colon < url.size()) {
    const char c = url[colon];
    const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
                    (colon > begin && ((c >= '0' && c <= '9') || c == '+' ||
                                       c == '-' || c == '.'));
    if (!ok) break;
    ++colon;
  }
  if (colon == begin || colon >= url.size() || url[colon] != ':') return false;
  for (size_t k = begin; k < colon; ++k) *scheme += Lower(url[k]);

  size_t p = colon + 1;
  // 브라우저는 http(s) 주소에서 역슬래시도 슬래시로 읽는다
  auto slash = [&](size_t k) {
    return k < url.size() && (url[k] == '/' || url[k] == '\\');
  };
  if (!slash(p) || !slash(p + 1)) return true;  // 호스트가 없는 주소 (mailto: 등)
  p += 2;
  size_t end = p;
  while (end < url.size() && url[end] != '/' && url[end] != '\\' &&
         url[end] != '?' && url[end] != '#') {
    ++end;
  }
  std::string authority = url.substr(p, end - p);
  // "google.com@evil.example" 의 호스트는 @ 뒤쪽이다
  const size_t at = authority.rfind('@');
  if (at != std::string::npos) authority.erase(0, at + 1);
  if (!authority.empty() && authority[0] == '[') {
    const size_t close = authority.find(']');
    if (close != std::string::npos) authority.erase(close + 1);
  } else {
    const size_t port = authority.rfind(':');
    if (port != std::string::npos) authority.erase(port);
  }
  for (char c : authority) *host += Lower(c);
  return true;
}

bool IsAppUrl(const std::string& url) {
  std::string scheme, host;
  if (!ParseUrl(url, &scheme, &host) || scheme != "https") return false;
  return host == "messages.google.com" || host == "accounts.google.com";
}

bool IsInternalUrl(const std::string& url) {
  std::string scheme, host;
  if (!ParseUrl(url, &scheme, &host)) return false;
  if (scheme == "about" || scheme == "data") return true;
  // blob:https://messages.google.com/… 처럼 안쪽 주소도 내부 주소여야 한다
  if (scheme == "blob") return IsInternalUrl(url.substr(5));
  if (scheme != "https") return false;
  return host == "google.com" || EndsWith(host, ".google.com") ||
         EndsWith(host, ".google.co.kr") || host == "accounts.youtube.com";
}

bool IsExternalUrl(const std::string& url) {
  std::string scheme, host;
  if (!ParseUrl(url, &scheme, &host)) return false;
  return scheme == "https" || scheme == "http" || scheme == "mailto" ||
         scheme == "tel";
}

// ───────── 그 밖 ─────────
int UnreadFromTitle(const std::string& title, bool* more) {
  if (more) *more = false;
  if (title.size() < 3 || title[0] != '(') return 0;
  size_t i = 1;
  long count = 0;
  while (i < title.size() && title[i] >= '0' && title[i] <= '9' && i < 8) {
    count = count * 10 + (title[i] - '0');
    ++i;
  }
  if (i == 1) return 0;
  bool plus = false;
  if (i < title.size() && title[i] == '+') {
    plus = true;
    ++i;
  }
  if (i >= title.size() || title[i] != ')') return 0;
  if (more) *more = plus;
  return static_cast<int>(count);
}

bool IsDarkColor(uint32_t rgb) {
  auto linear = [](uint32_t channel) {
    const double c = channel / 255.0;
    return c <= 0.03928 ? c / 12.92 : std::pow((c + 0.055) / 1.055, 2.4);
  };
  const double luminance = 0.2126 * linear((rgb >> 16) & 0xFF) +
                           0.7152 * linear((rgb >> 8) & 0xFF) +
                           0.0722 * linear(rgb & 0xFF);
  return luminance < 0.4;
}

bool Base64Decode(const std::string& text, std::vector<uint8_t>* out) {
  out->clear();
  out->reserve(text.size() / 4 * 3);
  uint32_t buffer = 0;
  int bits = 0;
  for (char ch : text) {
    int v;
    if (ch >= 'A' && ch <= 'Z') v = ch - 'A';
    else if (ch >= 'a' && ch <= 'z') v = ch - 'a' + 26;
    else if (ch >= '0' && ch <= '9') v = ch - '0' + 52;
    else if (ch == '+' || ch == '-') v = 62;
    else if (ch == '/' || ch == '_') v = 63;
    else if (ch == '=' || ch == '\r' || ch == '\n' || ch == ' ') continue;
    else return false;
    buffer = (buffer << 6) | static_cast<uint32_t>(v);
    bits += 6;
    if (bits >= 8) {
      bits -= 8;
      out->push_back(static_cast<uint8_t>((buffer >> bits) & 0xFF));
    }
  }
  return true;
}

bool DecodeDataUrl(const std::string& data_url, std::vector<uint8_t>* out) {
  if (data_url.compare(0, 5, "data:") != 0) return false;
  const size_t comma = data_url.find(',');
  if (comma == std::string::npos) return false;
  if (data_url.substr(0, comma).find(";base64") == std::string::npos) return false;
  return Base64Decode(data_url.substr(comma + 1), out) && !out->empty();
}

}  // namespace gm
