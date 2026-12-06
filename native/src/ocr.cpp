#include "ocr.h"

#include <cstdio>
#include <mutex>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Graphics.Imaging.h>
#include <winrt/Windows.Media.Ocr.h>
#include <winrt/Windows.Storage.Streams.h>

#include "core.h"

using winrt::Windows::Graphics::Imaging::BitmapAlphaMode;
using winrt::Windows::Graphics::Imaging::BitmapDecoder;
using winrt::Windows::Graphics::Imaging::BitmapPixelFormat;
using winrt::Windows::Graphics::Imaging::SoftwareBitmap;
using winrt::Windows::Media::Ocr::OcrEngine;
using winrt::Windows::Media::Ocr::OcrResult;
using winrt::Windows::Storage::Streams::DataWriter;
using winrt::Windows::Storage::Streams::InMemoryRandomAccessStream;

namespace gm {
namespace {

std::string Error(const std::string& message) {
  return "{\"ok\":false,\"error\":" + JsonQuote(message) + "}";
}

std::string Num(double v) {
  char buf[32];
  std::snprintf(buf, sizeof buf, "%.1f", v);
  return buf;
}

// 사용자 언어(한국어 등)로 만들고, 안 되면 설치된 아무 언어로
OcrEngine CreateEngine() {
  OcrEngine engine = OcrEngine::TryCreateFromUserProfileLanguages();
  if (engine) return engine;
  for (auto const& language : OcrEngine::AvailableRecognizerLanguages()) {
    engine = OcrEngine::TryCreateFromLanguage(language);
    if (engine) break;
  }
  return engine;
}

}  // namespace

std::string RecognizeImage(const std::vector<uint8_t>& image) {
  // 한 번에 하나씩만 읽는다 (페이지도 하나씩 요청한다)
  static std::mutex mutex;
  std::lock_guard<std::mutex> lock(mutex);
  try {
    winrt::init_apartment();
    static OcrEngine engine = CreateEngine();
    if (!engine) return Error("Windows 에 OCR 언어 팩이 없습니다.");
    if (image.empty()) return Error("빈 이미지입니다.");

    InMemoryRandomAccessStream stream;
    DataWriter writer(stream);
    writer.WriteBytes(winrt::array_view<const uint8_t>(
        image.data(), image.data() + image.size()));
    writer.StoreAsync().get();
    writer.FlushAsync().get();
    writer.DetachStream();
    stream.Seek(0);

    BitmapDecoder decoder = BitmapDecoder::CreateAsync(stream).get();
    const uint32_t width = decoder.PixelWidth();
    const uint32_t height = decoder.PixelHeight();
    if (width > OcrEngine::MaxImageDimension() ||
        height > OcrEngine::MaxImageDimension()) {
      return Error("이미지가 너무 큽니다.");
    }
    SoftwareBitmap bitmap = decoder
        .GetSoftwareBitmapAsync(BitmapPixelFormat::Bgra8,
                                BitmapAlphaMode::Premultiplied)
        .get();
    OcrResult result = engine.RecognizeAsync(bitmap).get();

    std::string out = "{\"ok\":true,\"w\":" + std::to_string(width) +
                      ",\"h\":" + std::to_string(height) + ",\"lines\":[";
    bool first_line = true;
    for (auto const& line : result.Lines()) {
      if (!first_line) out += ',';
      first_line = false;
      out += "{\"words\":[";
      bool first_word = true;
      for (auto const& word : line.Words()) {
        if (!first_word) out += ',';
        first_word = false;
        const auto r = word.BoundingRect();
        out += "{\"t\":" + JsonQuote(winrt::to_string(word.Text())) +
               ",\"x\":" + Num(r.X) + ",\"y\":" + Num(r.Y) +
               ",\"w\":" + Num(r.Width) + ",\"h\":" + Num(r.Height) + "}";
      }
      out += "]}";
    }
    out += "]}";
    return out;
  } catch (winrt::hresult_error const& e) {
    return Error(winrt::to_string(e.message()));
  } catch (...) {
    return Error("이미지를 읽지 못했습니다.");
  }
}

}  // namespace gm
