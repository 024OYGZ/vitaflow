cmake_minimum_required(VERSION 3.5)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Please define VITASDK to point to your SDK path!")
  endif()
endif()

project(VitaFlow C)
include("$ENV{VITASDK}/share/vita.cmake" REQUIRED)

set(VITA_APP_NAME "VitaFlow")
set(VITA_TITLEID  "VFLW00001")
set(VITA_VERSION  "01.00")

set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wl,-q -Wall -Wno-format-truncation -O3 -std=gnu99 -fno-strict-aliasing")

# third-party single-header decoders must be present (run get_libs.sh first)
foreach(f minimp3.h minimp3_ex.h dr_flac.h stb_vorbis.c)
  if(NOT EXISTS "${CMAKE_SOURCE_DIR}/src/third_party/${f}")
    message(FATAL_ERROR "Missing src/third_party/${f}. Run ./get_libs.sh (or get_libs.ps1 on Windows) first.")
  endif()
endforeach()

add_executable(${PROJECT_NAME}
  src/main.c
  src/player.c
  src/meta.c
  src/impl_mp3.c
  src/impl_flac.c
  src/impl_vorbis.c
)

target_link_libraries(${PROJECT_NAME}
  vita2d
  SceLibKernel_stub
  SceProcessmgr_stub
  SceIofilemgr_stub
  SceAudio_stub
  SceCtrl_stub
  SceTouch_stub
  SceDisplay_stub
  SceGxm_stub
  SceSysmodule_stub
  SceCommonDialog_stub
  SceAppMgr_stub
  SceSharedFb_stub
  ScePower_stub
  ScePgf_stub
  ScePvf_stub
  freetype
  bz2
  png
  jpeg
  z
  m
  c
)

# optional TTF font (Unicode / Cyrillic support). If assets/font.ttf exists it is bundled.
set(EXTRA_FILES "")
if(EXISTS "${CMAKE_SOURCE_DIR}/assets/font.ttf")
  list(APPEND EXTRA_FILES assets/font.ttf font.ttf)
endif()

vita_create_self(eboot.bin ${PROJECT_NAME})
vita_create_vpk(${PROJECT_NAME}.vpk ${VITA_TITLEID} eboot.bin
  VERSION ${VITA_VERSION}
  NAME ${VITA_APP_NAME}
  FILES
    sce_sys/icon0.png sce_sys/icon0.png
    sce_sys/livearea/contents/bg0.png sce_sys/livearea/contents/bg0.png
    sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
    sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
    ${EXTRA_FILES}
)
