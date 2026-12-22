# OpenH264 decoder sources (portable C++ only), shared by the desktop and Android builds. native/web/build.py globs the same directories.
set(OPENH264_DIR "${CMAKE_CURRENT_LIST_DIR}/codec")
file(GLOB OPENH264_SOURCES "${OPENH264_DIR}/common/src/*.cpp" "${OPENH264_DIR}/decoder/core/src/*.cpp" "${OPENH264_DIR}/decoder/plus/src/*.cpp")
set(OPENH264_INCLUDES "${OPENH264_DIR}/api/wels" "${OPENH264_DIR}/common/inc" "${OPENH264_DIR}/decoder/core/inc" "${OPENH264_DIR}/decoder/plus/inc")
