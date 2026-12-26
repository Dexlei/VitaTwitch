cmake_minimum_required(VERSION 3.16)

if(NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  if(DEFINED ENV{VITASDK})
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "toolchain file")
  else()
    message(FATAL_ERROR "Define la variable de entorno VITASDK (p. ej. C:/vitasdk)")
  endif()
endif()

project(VitaTwitch C)
include("${VITASDK}/share/vita.cmake" REQUIRED)

set(VITA_TITLEID  "VTWI00001")
# La version va aqui y solo aqui: sale en el nombre del VPK, en la burbuja y en Cuenta
set(VITA_VERSION  "01.41")
string(REGEX REPLACE "^0" "" VERSION_CORTA ${VITA_VERSION})
set(VITA_APP_NAME "Vita Twitch ${VERSION_CORTA}")

set(CMAKE_C_FLAGS "${CMAKE_C_FLAGS} -Wall -O2 -std=gnu11")

add_executable(${PROJECT_NAME}
  src/main.c
  src/http.c
  src/twitch.c
  src/m3u8.c
  src/hls.c
  src/ts_demux.c
  src/pktqueue.c
  src/player.c
  src/json.c
  src/auth.c
  src/task.c
  src/images.c
  src/ui.c
  src/log.c
  src/text.c
  src/chat.c
  src/chat_view.c
  src/mp4_demux.c
  src/setjmp_fix.c
  src/newlib_fix.c
)
target_compile_definitions(${PROJECT_NAME} PRIVATE APP_VERSION="${VERSION_CORTA}")
target_include_directories(${PROJECT_NAME} PRIVATE "${VITASDK}/arm-vita-eabi/include/freetype2")

target_link_libraries(${PROJECT_NAME}
  -Wl,--wrap=fopen,--wrap=fclose,--wrap=getaddrinfo
  vita2d freetype
  png16 jpeg
  curl ssl crypto zstd bz2 z
  pthread m
  ScePgf_stub
  SceGxm_stub
  SceDisplay_stub
  SceCtrl_stub
  SceTouch_stub
  SceCommonDialog_stub
  SceAppUtil_stub
  SceAppMgr_stub
  SceSysmodule_stub
  SceVideodec_stub
  SceAudiodec_stub
  SceAudio_stub
  ScePower_stub
  SceRtc_stub
  SceNet_stub
  SceNetCtl_stub
  SceSysmem_stub
  SceKernelThreadMgr_stub
  SceKernelModulemgr_stub
  SceIofilemgr_stub
  SceProcessmgr_stub
  SceLibKernel_stub
)

vita_create_self(${PROJECT_NAME}.self ${PROJECT_NAME})
vita_create_vpk(${PROJECT_NAME}.vpk ${VITA_TITLEID} ${PROJECT_NAME}.self
  VERSION ${VITA_VERSION}
  NAME "${VITA_APP_NAME}"
  FILE sce_sys/icon0.png sce_sys/icon0.png
  FILE sce_sys/livearea/contents/bg.png sce_sys/livearea/contents/bg.png
  FILE sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
  FILE sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
  FILE assets/nunito-regular.ttf assets/nunito-regular.ttf
  FILE assets/nunito-bold.ttf assets/nunito-bold.ttf
  FILE assets/nunito_license.txt assets/nunito_license.txt
  FILE assets/ui.png assets/ui.png
  FILE assets/logo.png assets/logo.png
)

# vita-elf-create appends ~4 KB of SCE module data right after the text
# segment. When the code ended just below a 64 KB boundary that data overlapped
# the data segment and the tool crashed (0xc0000374). VitaSDK's linker script
# reserves this headroom before the data segment when __sce_headroom is defined.
target_link_options(${PROJECT_NAME} PRIVATE "-Wl,--defsym,__sce_headroom=0x4000")
