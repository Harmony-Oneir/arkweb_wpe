# libarkweb_engine.so — движок ArkWeb на WPE WebKit.
# Запускается из scripts/build.sh, не напрямую: перед cmake тот порождает
# glue «webcore» и заглушки в build/gen.

cmake_minimum_required(VERSION 3.20)
project(arkweb_wpe C CXX)

set(GEN "" CACHE PATH "build/gen: порождённые glue и заглушки")
set(CXX18 "" CACHE PATH "stage/libcxx18 из oneir-wpe")
if(NOT GEN OR NOT CXX18)
    message(FATAL_ERROR "задайте GEN и CXX18 (собирайте через ./build.sh)")
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

# --- glue «webcore» -------------------------------------------------------
# Исходники из дерева (base/web/webview/ohos_interface/ohos_glue) плюс
# порождённые translator.py. Списка в дереве для OpenHarmony нет — берём все.
file(GLOB_RECURSE GLUE_SOURCES CONFIGURE_DEPENDS
    ${GEN}/glue/base/*.cpp
    ${GEN}/glue/ohos_nweb/*.cpp)

set(GLUE_INCLUDES
    ${GEN}/glue          # "base/...", "ohos_nweb/..."
    ${GEN}/nweb_root     # "include/nweb.h"
    ${CMAKE_SOURCE_DIR}/src/shim)

# Заголовки интерфейсов рассчитаны на libc++ OpenHarmony и сами не
# подключают <climits>, <cstdint>, <cstring>, <vector>; DRAG_OPERATION_EVERY
# = UINT_MAX не влезает в unsigned char — у Huawei это гасит -Wno-c++11-narrowing.
set(GLUE_FLAGS
    "SHELL:-include climits" "SHELL:-include cstdint"
    "SHELL:-include cstring" "SHELL:-include vector"
    -Wno-c++11-narrowing)

# OHOS_NWEB не задаём: с ним OHOS_NWEB_EXPORT делает классы NWeb* видимыми
# снаружи, и их имена столкнулись бы с теми же классами системной стороны
# в процессе приложения. Наружу — только C-функции glue (ARK_WEB_EXPORT).
set(GLUE_DEFINES OHOS_WEBCORE_GLUE)

# Своя libc++ 18 — внутрь библиотеки и скрыта: процесс приложения уже
# держит libc++.so OpenHarmony (clang 15), наружу торчат только C-функции glue.
set(STATIC_CXX
    ${CXX18}/lib/libc++.a ${CXX18}/lib/libc++abi.a ${CXX18}/lib/libunwind.a)

# --- библиотека -----------------------------------------------------------
add_library(arkweb_engine SHARED
    ${GLUE_SOURCES}
    src/engine.cpp)
target_include_directories(arkweb_engine PRIVATE ${GLUE_INCLUDES} ${GEN}/stubs src)
target_compile_definitions(arkweb_engine PRIVATE ${GLUE_DEFINES})
target_compile_options(arkweb_engine PRIVATE ${GLUE_FLAGS} -Wno-unused-parameter
    -fvisibility=hidden -fvisibility-inlines-hidden)
target_link_libraries(arkweb_engine PRIVATE ${STATIC_CXX} -lhilog_ndk.z)
target_link_options(arkweb_engine PRIVATE
    -Wl,--exclude-libs,ALL -Wl,--no-undefined -Wl,-soname,libarkweb_engine.so)

# --- проверка для стенда ----------------------------------------------------
add_executable(arkweb_probe tools/probe.cpp)
target_include_directories(arkweb_probe PRIVATE ${GLUE_INCLUDES})
target_compile_options(arkweb_probe PRIVATE ${GLUE_FLAGS})
target_link_libraries(arkweb_probe PRIVATE ${STATIC_CXX})

# Пустая libarkweb_core_loader_glue.z.so — подкладка для arkweb_probe
# (см. tools/fake_loader_glue.c). На устройство в систему не идёт.
add_library(fake_loader_glue SHARED tools/fake_loader_glue.c)
set_target_properties(fake_loader_glue PROPERTIES
    OUTPUT_NAME arkweb_core_loader_glue.z NO_SONAME OFF)
