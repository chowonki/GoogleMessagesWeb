// 이미지 글자 인식(src/ocr.cpp) 확인: 이미지 파일을 읽어 결과(JSON)를 그대로 내보낸다.
//   ocr_test.exe <이미지 파일>
#include <cstdio>
#include <fstream>
#include <iterator>
#include <vector>

#include "../src/ocr.h"

int main(int argc, char** argv) {
  if (argc != 2) {
    std::printf("usage: ocr_test <image file>\n");
    return 2;
  }
  std::ifstream file(argv[1], std::ios::binary);
  const std::vector<uint8_t> image((std::istreambuf_iterator<char>(file)),
                                   std::istreambuf_iterator<char>());
  std::printf("%s\n", gm::RecognizeImage(image).c_str());
  return 0;
}
