# Google 메시지 웹 — Windows 네이티브(C++) 앱.
#   Windows : GoogleMessagesWeb.exe (Visual Studio 2022 의 C++ 도구와 Windows 10 SDK 필요)
#   그 밖   : 순수 로직 테스트(core_test)만 빌드한다
cmake_minimum_required(VERSION 3.20)
project(GoogleMessagesWeb LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
# 실행 파일 하나로 끝나도록 C++ 런타임을 안에 넣는다 (Visual C++ 재배포 패키지가 필요 없다)
set(CMAKE_MSVC_RUNTIME_LIBRARY "MultiThreaded$<$<CONFIG:Debug>:Debug>")

set(GM_NATIVE_DIR "${CMAKE_CURRENT_SOURCE_DIR}")

# 버전은 native/VERSION 한 곳에서 정한다 (릴리스 워크플로도 이 파일을 읽는다)
file(READ "${GM_NATIVE_DIR}/VERSION" GM_VERSION_LINE)
if(NOT GM_VERSION_LINE MATCHES "^([0-9]+)\\.([0-9]+)\\.([0-9]+)")
  message(FATAL_ERROR "native/VERSION 에서 버전을 읽지 못했습니다.")
endif()
set(GM_VERSION_MAJOR ${CMAKE_MATCH_1})
set(GM_VERSION_MINOR ${CMAKE_MATCH_2})
set(GM_VERSION_PATCH ${CMAKE_MATCH_3})
set(GM_VERSION "${GM_VERSION_MAJOR}.${GM_VERSION_MINOR}.${GM_VERSION_PATCH}")
message(STATUS "Google Messages Web ${GM_VERSION}")

enable_testing()
add_executable(core_test test/core_test.cpp src/core.cpp)
add_test(NAME core_test COMMAND core_test)

if(NOT WIN32)
  return()
endif()

# WebView2 SDK (헤더와 정적 로더). NuGet 패키지를 받아서 푼다.
set(GM_WEBVIEW2_VERSION "1.0.2903.40")
set(GM_WEBVIEW2_SHA256 "ef128016dd1e51c59178c827ed5b8aa3322c57afa8675d930f8109505542ad74")
set(GM_WEBVIEW2_DIR "${CMAKE_BINARY_DIR}/webview2-${GM_WEBVIEW2_VERSION}")
if(NOT EXISTS "${GM_WEBVIEW2_DIR}/build/native/include/WebView2.h")
  set(GM_WEBVIEW2_ZIP "${CMAKE_BINARY_DIR}/webview2-${GM_WEBVIEW2_VERSION}.zip")
  file(DOWNLOAD
    "https://api.nuget.org/v3-flatcontainer/microsoft.web.webview2/${GM_WEBVIEW2_VERSION}/microsoft.web.webview2.${GM_WEBVIEW2_VERSION}.nupkg"
    "${GM_WEBVIEW2_ZIP}"
    EXPECTED_HASH SHA256=${GM_WEBVIEW2_SHA256}
    TLS_VERIFY ON
    STATUS GM_WEBVIEW2_STATUS)
  list(GET GM_WEBVIEW2_STATUS 0 GM_WEBVIEW2_CODE)
  if(NOT GM_WEBVIEW2_CODE EQUAL 0)
    message(FATAL_ERROR "WebView2 SDK 를 받지 못했습니다: ${GM_WEBVIEW2_STATUS}")
  endif()
  file(ARCHIVE_EXTRACT INPUT "${GM_WEBVIEW2_ZIP}" DESTINATION "${GM_WEBVIEW2_DIR}")
endif()

# 만드는 프로그램의 CPU (빌드하는 PC 의 CPU 가 아니다: ARM64 PC 에서도 -A x64 면 x64)
if(CMAKE_GENERATOR_PLATFORM)
  if(CMAKE_GENERATOR_PLATFORM MATCHES "^[Aa][Rr][Mm]64$")
    set(GM_ARCH arm64)
  else()
    set(GM_ARCH x64)
  endif()
elseif(CMAKE_CXX_COMPILER_ARCHITECTURE_ID MATCHES "^ARM64$")
  set(GM_ARCH arm64)
else()
  set(GM_ARCH x64)
endif()

configure_file(src/app.rc.in "${CMAKE_BINARY_DIR}/app.rc" @ONLY)

# Windows 알림 라이브러리 (WinToast, MIT)
set(GM_TOAST_DIR "${GM_NATIVE_DIR}/third_party/wintoast")

add_executable(GoogleMessagesWeb WIN32
  src/main.cpp
  src/core.cpp
  src/ocr.cpp
  src/toast.cpp
  "${GM_TOAST_DIR}/wintoastlib.cpp"
  "${CMAKE_BINARY_DIR}/app.rc"
  src/app.manifest)

# app.rc 가 넣는 파일이 바뀌면 다시 빌드한다
file(GLOB GM_PAGE_SCRIPTS "${GM_NATIVE_DIR}/js/*.js" "${GM_NATIVE_DIR}/res/*.ico" "${GM_NATIVE_DIR}/res/badge/*.ico")
set_source_files_properties("${CMAKE_BINARY_DIR}/app.rc" PROPERTIES OBJECT_DEPENDS "${GM_PAGE_SCRIPTS}")

target_include_directories(GoogleMessagesWeb PRIVATE
  src
  "${GM_TOAST_DIR}"
  "${GM_WEBVIEW2_DIR}/build/native/include")
target_compile_definitions(GoogleMessagesWeb PRIVATE
  UNICODE _UNICODE
  GM_VERSION="${GM_VERSION}")
target_compile_options(GoogleMessagesWeb PRIVATE /utf-8 /W3 /EHsc)
target_compile_options(core_test PRIVATE /utf-8)
target_link_libraries(GoogleMessagesWeb PRIVATE
  "${GM_WEBVIEW2_DIR}/build/native/${GM_ARCH}/WebView2LoaderStatic.lib"
  dwmapi shcore shlwapi version runtimeobject WindowsApp)

# 이미지 글자 인식만 따로 확인하는 프로그램 (test/smoke.ps1 이 쓴다)
add_executable(ocr_test test/ocr_test.cpp src/ocr.cpp src/core.cpp)
target_compile_options(ocr_test PRIVATE /utf-8 /W3 /EHsc)
target_link_libraries(ocr_test PRIVATE runtimeobject WindowsApp)
