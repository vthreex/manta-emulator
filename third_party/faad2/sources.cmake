# FAAD2 sources and the defines that replace its config.h, shared by the desktop and Android builds. native/web/build.py uses the same list.
file(GLOB FAAD2_SOURCES "${CMAKE_CURRENT_LIST_DIR}/*.c")
set(FAAD2_INCLUDES "${CMAKE_CURRENT_LIST_DIR}")
set(FAAD2_DEFINES STDC_HEADERS=1 HAVE_STDINT_H=1 HAVE_INTTYPES_H=1 HAVE_STRING_H=1 HAVE_LRINTF=1 "PACKAGE_VERSION=\"a335040\"")
