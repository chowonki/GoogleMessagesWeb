// 이미지 글자 인식(src/ocr.cpp) 확인: 이미지 파일을 읽어 결과(JSON)를 그대로 내보낸다.
//   ocr_test.exe <이미지 파일>
// 끝 코드: 0 = 읽어 봄(결과는 JSON), 3 = 이 PC 에 OCR 언어가 없어 읽을 수 없음
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

#include <winrt/base.h>
#include <winrt/Windows.Foundation.Collections.h>
#include <winrt/Windows.Globalization.h>
#include <winrt/Windows.Media.Ocr.h>

#include "../src/ocr.h"

// 설치된 OCR 언어가 하나라도 있는지 (없으면 글자 인식은 원래 안 된다)
static bool HasOcrLanguage() {
  try {
    winrt::init_apartment();
  } catch (...) {
  }
  try {
    return winrt::Windows::Media::Ocr::OcrEngine::AvailableRecognizerLanguages().Size() > 0;
  } catch (...) {
    return false;
  }
}

int main(int argc, char** argv) {
  if (argc != 2) {
    std::printf("usage: ocr_test <image file>\n");
    return 2;
  }
  std::ifstream file(argv[1], std::ios::binary);
  const std::vector<uint8_t> image((std::istreambuf_iterator<char>(file)),
                                   std::istreambuf_iterator<char>());
  std::printf("%s\n", gm::RecognizeImage(image).c_str());
  return HasOcrLanguage() ? 0 : 3;
}
