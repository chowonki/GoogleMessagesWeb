// 이미지 글자 인식 (Windows 내장 OCR: Windows.Media.Ocr). 이 컴퓨터 안에서만 처리된다.
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace gm {

/// 이미지 파일의 내용(png, jpg …)을 읽어 JSON 한 줄로 돌려준다. 오래 걸릴 수 있으므로
/// 화면을 그리는 스레드가 아닌 곳에서 부른다.
///   {"ok":true,"w":1080,"h":720,"lines":[{"words":[{"t":"글자","x":1,"y":2,"w":3,"h":4}]}]}
///   {"ok":false,"error":"..."}
std::string RecognizeImage(const std::vector<uint8_t>& image);

}  // namespace gm
