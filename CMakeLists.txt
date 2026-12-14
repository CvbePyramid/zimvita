# PS Vita build (VitaSDK).  NOT built by the author - see README.md, "Building for the Vita".
#
#   export VITASDK=/usr/local/vitasdk
#   mkdir build-vita && cd build-vita && cmake .. && make
#
# zstd: the single-file decoder (zstd 1.5.6, BSD) is bundled in third_party/zstd/.
cmake_minimum_required(VERSION 3.5)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Please define VITASDK to point to your SDK path!")
  endif()
endif()

project(zimvita C)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

set(VITA_APP_NAME "ZIM Vita")
set(VITA_TITLEID  "ZIMV00001")
set(VITA_VERSION  "00.10")
set(VITA_MKSFOEX_FLAGS "${VITA_MKSFOEX_FLAGS} -d ATTRIBUTE2=12")   # larger memory budget (see README)

set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -O2 -std=gnu11")

set(ZSTD_DIR "${CMAKE_SOURCE_DIR}/third_party/zstd" CACHE PATH "folder with zstd.h and zstddeclib.c")
option(ZIM_WITH_XZ "link liblzma for xz-compressed (older) ZIM files" OFF)

add_executable(${PROJECT_NAME}.elf
  src/main_vita.c src/app.c src/platform_vita.c
  src/zimcore.c src/htmltext.c src/tilemap.c)

if(EXISTS "${ZSTD_DIR}/zstddeclib.c")
  target_sources(${PROJECT_NAME}.elf PRIVATE "${ZSTD_DIR}/zstddeclib.c")
  target_include_directories(${PROJECT_NAME}.elf PRIVATE "${ZSTD_DIR}")
else()
  target_link_libraries(${PROJECT_NAME}.elf zstd)   # only if your SDK provides it
endif()

if(ZIM_WITH_XZ)
  target_link_libraries(${PROJECT_NAME}.elf lzma)
else()
  target_compile_definitions(${PROJECT_NAME}.elf PRIVATE ZIM_NO_LZMA)
endif()

target_link_libraries(${PROJECT_NAME}.elf
  vita2d freetype png jpeg z m c
  SceDisplay_stub SceGxm_stub SceSysmodule_stub SceCtrl_stub SceTouch_stub
  ScePower_stub ScePgf_stub ScePvf_stub SceCommonDialog_stub SceAppMgr_stub SceSharedFb_stub)

vita_create_self(${PROJECT_NAME}.self ${PROJECT_NAME}.elf)
vita_create_vpk(${PROJECT_NAME}.vpk ${VITA_TITLEID} ${PROJECT_NAME}.self
  VERSION ${VITA_VERSION}
  NAME ${VITA_APP_NAME}
  FILE sce_sys/icon0.png sce_sys/icon0.png
  FILE sce_sys/livearea/contents/bg0.png sce_sys/livearea/contents/bg0.png
  FILE sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
  FILE sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml)
