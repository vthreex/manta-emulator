# libmanta.so: the same machine model + statically recompiled firmware as the browser build (native/web/build.py), compiled for Android with the NDK.
# Driven step-wise from Kotlin through JNI (manta_jni.cpp) exactly like the web page drives manta.wasm (manta_step / manta_key / manta_frame_*).
# native/gen must exist (android/tools/prepare_gen.py generates it from firmware/manta-lcd4214-original.bin).
cmake_minimum_required(VERSION 3.22)
project(manta_android C CXX)
get_filename_component(REPO "${CMAKE_CURRENT_SOURCE_DIR}/../../../../.." ABSOLUTE)

file(GLOB GEN_SOURCES "${REPO}/native/gen/*.cpp")
if(NOT GEN_SOURCES)
  message(FATAL_ERROR "native/gen is empty: run python android/tools/prepare_gen.py first (recompiles firmware/manta-lcd4214-original.bin)")
endif()

# Unicorn headers only (register ids / types used by uclite, the register+memory store that replaces the CPU emulator); no Unicorn code is linked
set(UC_DIR "${CMAKE_BINARY_DIR}/unicorn-headers")
if(NOT EXISTS "${UC_DIR}/unicorn-2.1.4-manta/include/unicorn/unicorn.h")
  file(ARCHIVE_EXTRACT INPUT "${REPO}/third_party/unicorn-2.1.4-manta-source.zip" DESTINATION "${UC_DIR}" PATTERNS "unicorn-2.1.4-manta/include/*")
endif()

set(CORE_SOURCES
  src/main.cpp src/cpu/engine.cpp src/cpu/openrisc.cpp src/cpu/vd_mcu.cpp src/board/machine.cpp src/peripherals/riu.cpp
  src/peripherals/gpio_i2c.cpp src/storage/flash.cpp src/storage/sha256.cpp src/snapshot/snapshot.cpp src/profile/sampler.cpp
  src/ui/frontend_host.cpp src/video/h264_video.cpp src/video/mpeg2_video.cpp src/audio/mpeg_audio.cpp src/audio/file_audio.cpp src/audio/source_sound.cpp src/audio/mstar_dsp.cpp
  src/cpu/third_party/emu8051/core.c src/cpu/third_party/emu8051/opcodes.c src/cpu/third_party/emu8051/disasm.c
  native/runtime/runtime.cpp native/runtime/native_runner.cpp native/runtime/pages.cpp native/runtime/page_osk.cpp native/runtime/page_net.cpp
  native/runtime/page_browser.cpp native/runtime/http.cpp native/runtime/html_text.cpp native/linux/uclite.cpp native/web/native_window_web.cpp)
list(TRANSFORM CORE_SOURCES PREPEND "${REPO}/")
set(MPEG2_SOURCES alloc cpu_accel cpu_state decode header idct motion_comp slice)
list(TRANSFORM MPEG2_SOURCES PREPEND "${REPO}/third_party/libmpeg2/")
list(TRANSFORM MPEG2_SOURCES APPEND ".c")

# every non-libmpeg2 source (the emu8051 .c files too) is C++, as in the desktop/web builds
set_source_files_properties(${CORE_SOURCES} ${GEN_SOURCES} PROPERTIES LANGUAGE CXX)
set_source_files_properties(${GEN_SOURCES} PROPERTIES COMPILE_OPTIONS "-O1;-fno-strict-aliasing;-w")
add_library(mpeg2 STATIC ${MPEG2_SOURCES})
target_include_directories(mpeg2 PRIVATE "${REPO}/third_party/libmpeg2")
target_compile_options(mpeg2 PRIVATE -O2 -w)
set_target_properties(mpeg2 PROPERTIES C_STANDARD 11 C_EXTENSIONS ON POSITION_INDEPENDENT_CODE ON)
include("${REPO}/third_party/openh264/sources.cmake")
add_library(openh264 STATIC ${OPENH264_SOURCES})
target_include_directories(openh264 PRIVATE ${OPENH264_INCLUDES})
target_compile_options(openh264 PRIVATE -O2 -w)
set_target_properties(openh264 PROPERTIES POSITION_INDEPENDENT_CODE ON)
include("${REPO}/third_party/faad2/sources.cmake")
add_library(faad2 STATIC ${FAAD2_SOURCES})
target_include_directories(faad2 PRIVATE ${FAAD2_INCLUDES})
target_compile_definitions(faad2 PRIVATE ${FAAD2_DEFINES})
target_compile_options(faad2 PRIVATE -O2 -w)
set_target_properties(faad2 PROPERTIES POSITION_INDEPENDENT_CODE ON)

if(ANDROID)
  add_library(manta SHARED ${CORE_SOURCES} ${GEN_SOURCES} manta_jni.cpp)
else()
  # host check of the same embedding (android/tools/host_smoke.cpp): start from the app's asset tree, step, press keys, write frames
  add_executable(manta ${CORE_SOURCES} ${GEN_SOURCES} "${REPO}/android/tools/host_smoke.cpp")
  set_source_files_properties("${REPO}/src/main.cpp" PROPERTIES COMPILE_DEFINITIONS "main=manta_main")
  add_executable(manta_run ${CORE_SOURCES} ${GEN_SOURCES} "${REPO}/android/tools/host_run.cpp")
  set_target_properties(manta_run PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
  target_include_directories(manta_run PRIVATE "${REPO}/src" "${REPO}/native/runtime" "${UC_DIR}/unicorn-2.1.4-manta/include")
  target_compile_definitions(manta_run PRIVATE MANTA_NATIVE_RUNNER MANTA_WEB MANTA_ANDROID)
  target_compile_options(manta_run PRIVATE -O2 -w -fexceptions -frtti)
  target_link_libraries(manta_run mpeg2 openh264 faad2 pthread)
endif()
set_target_properties(manta PROPERTIES CXX_STANDARD 20 CXX_STANDARD_REQUIRED ON)
target_include_directories(manta PRIVATE "${REPO}/src" "${REPO}/native/runtime" "${UC_DIR}/unicorn-2.1.4-manta/include")
# MANTA_WEB = the step-driven embedding (no window, the host drives manta_step); same code path as the browser build
target_compile_definitions(manta PRIVATE MANTA_NATIVE_RUNNER MANTA_WEB MANTA_ANDROID)
target_compile_options(manta PRIVATE -O2 -w -fexceptions -frtti)
target_link_libraries(manta mpeg2 openh264 faad2)
if(ANDROID)
  target_link_libraries(manta android log jnigraphics)
  target_link_options(manta PRIVATE -Wl,--gc-sections -Wl,-z,max-page-size=16384)
else()
  target_link_libraries(manta pthread)
endif()
