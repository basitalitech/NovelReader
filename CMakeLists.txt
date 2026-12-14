cmake_minimum_required(VERSION 3.16)

option(NOVELREADER_HOST_TESTS "Build portable reader tests instead of the Vita app" OFF)
if(NOT NOVELREADER_HOST_TESTS AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
    if(NOT DEFINED ENV{VITASDK})
        message(FATAL_ERROR "Set VITASDK or use -DNOVELREADER_HOST_TESTS=ON")
    endif()
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "Vita toolchain")
endif()

project(NovelReader VERSION 1.0.0 LANGUAGES C CXX)
option(NOVELREADER_PROFILE "Aggregate performance timings (Vita: performance.csv on clean exit)" OFF)
set(CMAKE_CXX_STANDARD 14)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)
include(cmake/OnlineDependencies.cmake)
include(cmake/FliteDependencies.cmake)
add_library(reader_speech src/speech.cpp src/speech_audio.cpp src/speech_buffer.cpp src/slt_engine.cpp)
target_include_directories(reader_speech PUBLIC include)
target_link_libraries(reader_speech PRIVATE flite_slt)
target_compile_options(reader_speech PRIVATE -Wall -Wextra -Wpedantic)

add_library(reader_sound src/sound.cpp src/sound_audio.cpp)
target_include_directories(reader_sound PUBLIC include)
target_compile_options(reader_sound PRIVATE -Wall -Wextra -Wpedantic)

if(NOVELREADER_HOST_TESTS)
    find_package(Threads REQUIRED)
    target_link_libraries(reader_speech PRIVATE Threads::Threads)
    target_link_libraries(reader_sound PRIVATE Threads::Threads)
else()
    target_link_libraries(reader_speech PRIVATE -Wl,--whole-archive pthread -Wl,--no-whole-archive SceAudio_stub)
    target_link_libraries(reader_sound PRIVATE -Wl,--whole-archive pthread -Wl,--no-whole-archive SceAudio_stub)
endif()

add_library(epub_dependencies STATIC third_party/tinyxml2/tinyxml2.cpp
    third_party/minizip/unzip.c third_party/minizip/ioapi.c)
target_include_directories(epub_dependencies PUBLIC third_party/tinyxml2 third_party/minizip)
target_compile_definitions(epub_dependencies PRIVATE USE_FILE32API NOUNCRYPT)

if(NOVELREADER_HOST_TESTS)
    find_package(ZLIB REQUIRED)
    target_link_libraries(epub_dependencies PUBLIC ZLIB::ZLIB)
else()
    target_link_libraries(epub_dependencies PUBLIC z)
endif()

add_library(reader_core src/reader.cpp src/epub.cpp src/library.cpp src/image_info.cpp src/layout.cpp src/controls.cpp src/online_store.cpp src/page_curl.cpp src/dictionary.cpp)
target_compile_definitions(reader_core PUBLIC NOVELREADER_VERSION="${PROJECT_VERSION}")
if(NOVELREADER_PROFILE)
    target_compile_definitions(reader_core PUBLIC NOVELREADER_PROFILE)
endif()
target_link_libraries(reader_core PRIVATE epub_dependencies mbedcrypto)
target_include_directories(reader_core PUBLIC include)
target_compile_options(reader_core PRIVATE -Wall -Wextra -Wpedantic)
add_library(reader_online src/online_html.cpp src/online_adapter.cpp src/online_service.cpp src/wifi_server.cpp)
target_include_directories(reader_online PUBLIC include)
target_link_libraries(reader_online PUBLIC reader_core PRIVATE novel_lua CURL::libcurl)
target_compile_options(reader_online PRIVATE -Wall -Wextra -Wpedantic)

if(NOVELREADER_HOST_TESTS)
    target_link_libraries(reader_online PRIVATE Threads::Threads)
else()
    # libstdc++ uses weak pthread probes (including pthread_cancel and
    # pthread_once). A normal static -lpthread leaves these unresolved and
    # std::thread reports that threading is unavailable at runtime.
    target_link_libraries(reader_online PRIVATE -Wl,--whole-archive pthread -Wl,--no-whole-archive
        SceNet_stub SceNetCtl_stub SceSysmodule_stub)
endif()

set(NOVELREADER_APP_SOURCES
    src/app/app_core.cpp
    src/app/reader_view.cpp
    src/app/library_view.cpp
    src/app/online_views.cpp
    src/app/dialogs.cpp)

if(NOVELREADER_HOST_TESTS)
    enable_testing()
    add_executable(page_curl_tests tests/page_curl_tests.cpp)
    target_link_libraries(page_curl_tests PRIVATE reader_core)
    target_compile_options(page_curl_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME page_curl_geometry COMMAND page_curl_tests)
    add_executable(speech_tests tests/speech_tests.cpp)
    target_link_libraries(speech_tests PRIVATE reader_speech reader_core)
    add_test(NAME offline_speech COMMAND speech_tests)
    set_tests_properties(offline_speech PROPERTIES TIMEOUT 30)
    add_executable(speech_audio_tests tests/speech_audio_tests.cpp src/speech_audio.cpp)
    target_include_directories(speech_audio_tests PRIVATE tests/audio_stubs include)
    target_compile_definitions(speech_audio_tests PRIVATE __vita__)
    add_test(NAME vita_speech_audio COMMAND speech_audio_tests)
    add_executable(speech_buffer_tests tests/speech_buffer_tests.cpp)
    target_link_libraries(speech_buffer_tests PRIVATE reader_speech)
    add_test(NAME speech_buffering COMMAND speech_buffer_tests)
    set_tests_properties(speech_buffering PROPERTIES TIMEOUT 15)
    add_executable(sound_tests tests/sound_tests.cpp)
    target_link_libraries(sound_tests PRIVATE reader_sound)
    target_compile_options(sound_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME app_sounds COMMAND sound_tests)
    set_tests_properties(app_sounds PROPERTIES TIMEOUT 15)
    add_executable(vita_ui_tests tests/vita_ui_tests.cpp src/vita_ui.cpp)
    target_include_directories(vita_ui_tests PRIVATE tests/frontend_stubs include)
    target_compile_options(vita_ui_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME button_geometry COMMAND vita_ui_tests)
    add_executable(online_tests tests/online_tests.cpp)
    target_link_libraries(online_tests PRIVATE reader_online)
    target_compile_definitions(online_tests PRIVATE
        NOVELREADER_ASSETS="${CMAKE_CURRENT_SOURCE_DIR}/assets"
        NOVELREADER_TEST_ICON="${CMAKE_CURRENT_SOURCE_DIR}/sce_sys/icon0.png")
    target_compile_options(online_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME online_sources COMMAND online_tests)
    add_executable(wifi_server_tests tests/wifi_server_tests.cpp)
    target_link_libraries(wifi_server_tests PRIVATE reader_online epub_dependencies)
    target_compile_options(wifi_server_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME wifi_book_uploader COMMAND wifi_server_tests)
    set_tests_properties(wifi_book_uploader PROPERTIES TIMEOUT 30)
    # Exercise the actual Vita initialization path without Vita hardware or HTTP.
    add_executable(vita_network_tests tests/vita_network_tests.cpp src/online_service.cpp)
    target_include_directories(vita_network_tests PRIVATE tests/vita_stubs)
    target_compile_definitions(vita_network_tests PRIVATE __vita__ NOVELREADER_ASSETS="${CMAKE_CURRENT_SOURCE_DIR}/assets")
    target_link_libraries(vita_network_tests PRIVATE reader_online CURL::libcurl Threads::Threads)
    target_compile_options(vita_network_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME vita_network_startup COMMAND vita_network_tests)
    add_executable(reader_tests tests/reader_tests.cpp)
    target_link_libraries(reader_tests PRIVATE reader_core)
    target_compile_options(reader_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME reader_core COMMAND reader_tests)
    add_executable(dictionary_tests tests/dictionary_tests.cpp)
    target_link_libraries(dictionary_tests PRIVATE reader_core epub_dependencies)
    target_compile_options(dictionary_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME hybrid_dictionary COMMAND dictionary_tests)
    add_executable(epub_tests tests/epub_tests.cpp)
    target_link_libraries(epub_tests PRIVATE reader_core epub_dependencies)
    target_compile_options(epub_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME epub_reader COMMAND epub_tests)
    add_executable(library_tests tests/library_tests.cpp)
    target_link_libraries(library_tests PRIVATE reader_core)
    target_compile_options(library_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME library_and_images COMMAND library_tests)
    add_executable(layout_tests tests/layout_tests.cpp)
    target_link_libraries(layout_tests PRIVATE reader_core)
    target_compile_options(layout_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME inline_layout COMMAND layout_tests)
    add_executable(controls_tests tests/controls_tests.cpp)
    target_link_libraries(controls_tests PRIVATE reader_core)
    target_compile_options(controls_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME analog_and_touch COMMAND controls_tests)
    add_executable(vita_font_tests tests/vita_font_tests.cpp src/vita_fonts.cpp)
    target_include_directories(vita_font_tests PRIVATE tests/font_stubs include)
    target_link_libraries(vita_font_tests PRIVATE Threads::Threads)
    target_compile_options(vita_font_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME vita_font_routing COMMAND vita_font_tests)
    add_executable(firmware_font_tests tests/firmware_font_tests.cpp)
    target_include_directories(firmware_font_tests PRIVATE tests/firmware_stubs)
    target_compile_options(firmware_font_tests PRIVATE -Wall -Wextra -Wpedantic)
    add_test(NAME firmware_font_coverage COMMAND firmware_font_tests)
    add_executable(frontend_tests tests/frontend_tests.cpp ${NOVELREADER_APP_SOURCES} src/vita_ui.cpp src/vita_hints.cpp)
    target_compile_definitions(frontend_tests PRIVATE NOVELREADER_FRONTEND_TESTS)
    target_include_directories(frontend_tests PRIVATE src tests/frontend_stubs)
    target_link_libraries(frontend_tests PRIVATE reader_online reader_speech reader_sound)
    target_compile_options(frontend_tests PRIVATE -Wall -Wextra -Wpedantic)
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/frontend-fixture/ux0:data/NovelReader/progress")
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/frontend-fixture/ux0:data/NovelReader/books")
    file(MAKE_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/frontend-fixture/app0:")
    configure_file(assets/welcome.txt "${CMAKE_CURRENT_BINARY_DIR}/frontend-fixture/app0:/welcome.txt" COPYONLY)
    configure_file(assets/sources/json.lua "${CMAKE_CURRENT_BINARY_DIR}/frontend-fixture/app0:/sources/json.lua" COPYONLY)
    configure_file(assets/sources/common.lua "${CMAKE_CURRENT_BINARY_DIR}/frontend-fixture/app0:/sources/common.lua" COPYONLY)
    configure_file(assets/sources/novgo.lua "${CMAKE_CURRENT_BINARY_DIR}/frontend-fixture/app0:/sources/novgo.lua" COPYONLY)
    add_test(NAME native_frontend_navigation COMMAND frontend_tests)
    set_tests_properties(native_frontend_navigation PROPERTIES
        WORKING_DIRECTORY "${CMAKE_CURRENT_BINARY_DIR}/frontend-fixture")
else()
    include("${VITASDK}/share/vita.cmake" REQUIRED)
    find_path(NOVELREADER_FREETYPE_INCLUDE ft2build.h PATH_SUFFIXES freetype2)
    if(NOT NOVELREADER_FREETYPE_INCLUDE)
        message(FATAL_ERROR "VitaSDK FreeType headers are required for bundled fonts")
    endif()
    add_executable(novelreader src/main.cpp ${NOVELREADER_APP_SOURCES} src/vita_images.cpp src/vita_fonts.cpp src/vita_ui.cpp src/vita_hints.cpp)
    target_include_directories(novelreader PRIVATE src "${NOVELREADER_FREETYPE_INCLUDE}")
    # Leave space for vita-elf-create's import metadata between load segments,
    # and allow VitaSDK's libturbojpeg/libz duplicate z_errmsg symbol.
    target_link_options(novelreader PRIVATE -Wl,--defsym=__sce_headroom=0x10000 -Wl,--allow-multiple-definition)
    target_compile_options(novelreader PRIVATE -Wall -Wextra -Wpedantic)
    target_link_libraries(novelreader PRIVATE reader_online reader_speech reader_sound vita2d
        SceDisplay_stub SceGxm_stub SceSysmodule_stub SceCtrl_stub SceTouch_stub
        ScePgf_stub SceCommonDialog_stub SceAppMgr_stub ScePower_stub SceRtc_stub
        SceIofilemgr_stub SceProcessmgr_stub SceIme_stub SceAppUtil_stub SceMotion_stub
        freetype bz2 png turbojpeg jpeg z m)
    add_custom_command(TARGET novelreader POST_BUILD
        COMMAND ${CMAKE_COMMAND} "-DNM=${CMAKE_NM}" "-DELF=$<TARGET_FILE:novelreader>"
            -P "${CMAKE_CURRENT_SOURCE_DIR}/cmake/CheckVitaThreads.cmake"
        COMMENT "Checking Vita pthread runtime support" VERBATIM)
    vita_create_self(eboot.bin novelreader UNSAFE)
    include(cmake/CheckLiveAreaAssets.cmake)
    vita_create_vpk(NovelReader.vpk NVRD00001 eboot.bin
        VERSION "01.00" NAME "NovelReader"
        FILE third_party/flite/COPYING licenses/flite-COPYING.txt
        FILE third_party/flite/ACKNOWLEDGEMENTS licenses/flite-ACKNOWLEDGEMENTS.txt
        FILE third_party/tinyxml2/LICENSE.txt licenses/tinyxml2-LICENSE.txt
        FILE third_party/minizip/LICENSE licenses/minizip-LICENSE.txt
        FILE third_party/lua/doc/readme.html licenses/lua-readme.html
        FILE third_party/curl/COPYING licenses/curl-COPYING.txt
        FILE third_party/mbedtls3/LICENSE licenses/mbedtls-LICENSE.txt
        FILE assets/welcome.txt welcome.txt
        FILE sce_sys/logo.png ui/logo.png
        FILE assets/ui/icons.png ui/icons.png
        FILE sce_sys/icon0.png sce_sys/icon0.png
        FILE sce_sys/pic0.png sce_sys/pic0.png
        FILE sce_sys/livearea/contents/bg0.png sce_sys/livearea/contents/bg0.png
        FILE sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
        FILE sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
        FILE assets/fonts/Inter-Regular.ttf fonts/Inter-Regular.ttf
        FILE assets/fonts/Inter-SemiBold.ttf fonts/Inter-SemiBold.ttf
        FILE assets/fonts/Inter-OFL.txt fonts/Inter-OFL.txt
        FILE assets/fonts/Literata-Regular.ttf fonts/Literata-Regular.ttf
        FILE assets/fonts/Literata-Bold.ttf fonts/Literata-Bold.ttf
        FILE assets/fonts/Literata-Italic.ttf fonts/Literata-Italic.ttf
        FILE assets/fonts/Literata-BoldItalic.ttf fonts/Literata-BoldItalic.ttf
        FILE assets/fonts/Literata-OFL.txt fonts/Literata-OFL.txt
        FILE assets/fonts/AtkinsonHyperlegibleNext-Regular.ttf fonts/AtkinsonHyperlegibleNext-Regular.ttf
        FILE assets/fonts/AtkinsonHyperlegibleNext-Bold.ttf fonts/AtkinsonHyperlegibleNext-Bold.ttf
        FILE assets/fonts/AtkinsonHyperlegibleNext-Italic.ttf fonts/AtkinsonHyperlegibleNext-Italic.ttf
        FILE assets/fonts/AtkinsonHyperlegibleNext-BoldItalic.ttf fonts/AtkinsonHyperlegibleNext-BoldItalic.ttf
        FILE assets/fonts/AtkinsonHyperlegibleNext-OFL.txt fonts/AtkinsonHyperlegibleNext-OFL.txt
        FILE assets/cacert.pem cacert.pem
        FILE assets/sources/common.lua sources/common.lua
        FILE assets/sources/json.lua sources/json.lua
        FILE assets/sources/novgo.lua sources/novgo.lua
        FILE assets/sources/asura.lua sources/asura.lua
        FILE assets/sources/beast.lua sources/beast.lua)
endif()
