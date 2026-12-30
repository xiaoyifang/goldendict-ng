cmake_minimum_required(VERSION 3.25) # Debian 11 Ubuntu 24.04 Fedora 36

option(WITH_FFMPEG_PLAYER "Enable support for FFMPEG player. Note: This is useless for Qt >= 6.8" ON)
option(WITH_QT_MULTIMEDIA "Enable support for Qt Multimedia player" ON)
option(WITH_EPWING_SUPPORT "Enable epwing support" ON)
option(WITH_ZIM "enable zim support" ON)
option(WITH_TTS "enable QTexttoSpeech support" OFF)

option(WITH_X11 "Experimental flag. Don't disable this. Disable means pure Wayland." ON)

# options for linux packaging


## This should be avoided because of small regressions, as some scripts and icons themes assume the binary name and resources folder to be `goldendict`
option(USE_ALTERNATIVE_NAME "For Linux, change the binary name and resource folder to goldendict-ng to parallel install with the original GD" OFF)

# vcpkg handling code, must be placed before project()
if (WIN32)
    option(WITH_VCPKG_BREAKPAD "build with Breakpad support for VCPKG build only" OFF)
    if (DEFINED CMAKE_TOOLCHAIN_FILE)
        message(STATUS "Using toolchain file: ${CMAKE_TOOLCHAIN_FILE}")
    else ()
        message(STATUS "CMAKE_TOOLCHAIN_FILE is not set. Try fetching cached vcpkg.")
        include(FetchContent)
        FetchContent_Declare(
                vcpkg-export
                URL https://github.com/xiaoyifang/goldendict-ng/releases/download/vcpkg_260930_b3ae22aef2b857af6e80d756c13f15db12be4e8a/goldendict-ng-vcpkg-export.zip
                URL_HASH SHA512=8D600B13A51CD15A31A9914F8B9E545C66C47A4184A8790B081DE9D71DC324E0669A08ACF8359147FFF3F949A352324AF7DA4448979544F1DB7502EF7F1A0EF1
        )
        FetchContent_MakeAvailable(vcpkg-export)
        set(VCPKG_MANIFEST_MODE OFF CACHE BOOL "disable existing manifest mode caused by the existrance of vcpkg.json" FORCE)
        # Locate the toolchain regardless of the archive layout: newer vcpkg
        # export wraps everything in a top-level folder named after --output,
        # while older versions put scripts/ at the archive root.
        file(GLOB _gd_vcpkg_toolchain
                "${vcpkg-export_SOURCE_DIR}/scripts/buildsystems/vcpkg.cmake"
                "${vcpkg-export_SOURCE_DIR}/*/scripts/buildsystems/vcpkg.cmake")
        list(GET _gd_vcpkg_toolchain 0 _gd_vcpkg_toolchain)
        set(CMAKE_TOOLCHAIN_FILE "${_gd_vcpkg_toolchain}")
    endif ()
    if (WITH_VCPKG_BREAKPAD)
        list(APPEND VCPKG_MANIFEST_FEATURES "breakpad")
    endif ()
endif ()

include(FeatureSummary)

file(READ "VERSION" PROJECT_VERSION_ST)
string(STRIP "${PROJECT_VERSION_ST}" PROJECT_VERSION_ST)
project(goldendict-ng
        VERSION ${PROJECT_VERSION_ST}
        LANGUAGES CXX C)

if (APPLE)
    enable_language(OBJCXX)
    set(CMAKE_OBJCXX_STANDARD 17)
endif ()

set(CMAKE_C_STANDARD 17)
set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)

set(GOLDENDICT "goldendict") # binary/executable name
if (USE_ALTERNATIVE_NAME)
    set(GOLDENDICT "goldendict-ng")
endif ()
if (APPLE)
    set(GOLDENDICT "GoldenDict-ng")
endif ()

#### lexbor: HTML5-compliant parser for HTML-ish dictionary content (StarDict 'k', MDX headers)

# Prefer an install-prefix lexbor (e.g. Flathub builds it as a separate module
# in a sandbox without git/network), fall back to a URL download which needs no
# git binary.
find_package(lexbor CONFIG QUIET)
if (NOT TARGET lexbor::lexbor_static AND NOT TARGET lexbor::lexbor)
    include(FetchContent)
    set(LEXBOR_BUILD_SHARED OFF)
    set(LEXBOR_BUILD_STATIC ON)
    set(LEXBOR_BUILD_EXAMPLES OFF)
    set(LEXBOR_BUILD_TESTS OFF)
    set(LEXBOR_BUILD_UTILS OFF)
    FetchContent_Declare(lexbor
            URL https://github.com/lexbor/lexbor/archive/refs/tags/v2.7.0.tar.gz
            URL_HASH SHA512=AD2B333E2802B9E05FEA461C017FECAEC1619C67D4E165DA7FB9C6D24A77584B8E1FF0348330A61A169E19025D215E7A0A6356CE1424DAF14CF3CAF2B2C2DBEF)
    FetchContent_MakeAvailable(lexbor)
    add_library(lexbor::lexbor_static ALIAS lexbor_static)
endif ()

# A shared-only install exports lexbor::lexbor but no static target.
set(LEXBOR_LIBRARY lexbor::lexbor_static)
if (NOT TARGET lexbor::lexbor_static)
    set(LEXBOR_LIBRARY lexbor::lexbor)
endif ()

#### Qt

set(GD_QT_COMPONENTS Concurrent Core5Compat LinguistTools Multimedia PrintSupport WebEngineWidgets Widgets Svg Xml)

if (WITH_TTS)
    list(APPEND GD_QT_COMPONENTS TextToSpeech)
endif ()

find_package(Qt6 6.2 REQUIRED COMPONENTS ${GD_QT_COMPONENTS})

# QTBUG-111538: Qt 6.5.0 introduces a crash in QDockAreaLayout::updateSeparatorWidgets
# when restoring a saved dock/toolbar state. Fixed in 6.5.1 and 6.6.0.
if (Qt6Core_VERSION VERSION_EQUAL "6.5.0")
    message(FATAL_ERROR "Qt 6.5.0 has a known crash on state restore (QTBUG-111538). "
            "Please build with Qt 6.2-6.4.x, or 6.5.1+.")
endif ()

qt_standard_project_setup()
set(CMAKE_AUTORCC ON) # not included in the qt_standard_project_setup

#### Things required during configuration
block() # generate version.txt
    string(TIMESTAMP build_time UTC)
    find_package(Git)
    set(GIT_HASH "")
    if (EXISTS "${CMAKE_SOURCE_DIR}/.git" AND GIT_FOUND)
        execute_process(
                COMMAND ${GIT_EXECUTABLE} -C "${CMAKE_SOURCE_DIR}" rev-parse --short=10 HEAD
                OUTPUT_STRIP_TRAILING_WHITESPACE
                OUTPUT_VARIABLE GIT_HASH)
        execute_process(
                COMMAND ${GIT_EXECUTABLE} -C "${CMAKE_SOURCE_DIR}" rev-parse --abbrev-ref HEAD
                OUTPUT_STRIP_TRAILING_WHITESPACE
                OUTPUT_VARIABLE GIT_BRANCH)
    endif ()
    
    if (GIT_HASH)
        file(WRITE "${CMAKE_SOURCE_DIR}/version.txt" "${PROJECT_VERSION}-${GIT_HASH} (${GIT_BRANCH}) at ${build_time}")
    else ()
        file(WRITE "${CMAKE_SOURCE_DIR}/version.txt" "${PROJECT_VERSION} at ${build_time}")
    endif ()
endblock()

if (WIN32)
    # Binaries output dir for windows. The default ${CMAKE_BINARY_DIR} is too messy, use subfolder instead
    # So that we can directly use windeployqt inside the output folder and obtain a redistributable GD
    set(GD_WIN_OUTPUT_DIR ${CMAKE_BINARY_DIR}/${GOLDENDICT})
endif ()

#### Sources Files

# auto discovery of ui files https://cmake.org/cmake/help/v3.26/prop_tgt/AUTOUIC_SEARCH_PATHS.html
set(CMAKE_AUTOUIC_SEARCH_PATHS "${CMAKE_CURRENT_SOURCE_DIR}/src/ui/")

# https://cmake.org/cmake/help/latest/command/file.html#filesystem
# ! Using GLOB_RECURSE is not recommended by cmake's documentation
# CONFIGURE_DEPENDS will trigger file tree recheck in every rebuilds.
file(GLOB_RECURSE ALL_SOURCE_FILES CONFIGURE_DEPENDS src/*.cc src/*.hh src/*.ui src/*.c)

if (APPLE)
    file(GLOB_RECURSE MACOS_SOURCE_FILES CONFIGURE_DEPENDS src/**/*.mm)

    set(MACOS_APP_ICON ${CMAKE_SOURCE_DIR}/icons/macicon.icns)
    set_source_files_properties(${MACOS_APP_ICON} PROPERTIES MACOSX_PACKAGE_LOCATION "Resources")
endif ()

if (WIN32)
    set(WINDOWS_ICON_RC icons/programicon.rc)
endif ()

set(QSINGLEAPP_SOURCE_FILES
        thirdparty/qtsingleapplication/src/qtlocalpeer.cpp
        thirdparty/qtsingleapplication/src/qtlocalpeer.h
        thirdparty/qtsingleapplication/src/qtsingleapplication.cpp
        thirdparty/qtsingleapplication/src/qtsingleapplication.h
)

qt_add_executable(${GOLDENDICT})

target_sources(${GOLDENDICT} PRIVATE
        icons/flags.qrc
        resources.qrc
        src/scripts/scripts.qrc
        src/stylesheets/css.qrc
        ${ALL_SOURCE_FILES}
        ${MACOS_SOURCE_FILES}
        ${MACOS_APP_ICON}
        ${QSINGLEAPP_SOURCE_FILES}
        ${WINDOWS_ICON_RC}
)


### Common parts amount all platforms

# Note: used as c++ string thus need surrounding " "
add_compile_definitions(PROGRAM_VERSION="${PROJECT_VERSION}")

target_link_libraries(${GOLDENDICT} PRIVATE
        ${LEXBOR_LIBRARY}
        Qt6::Xml
        Qt6::Concurrent
        Qt6::Core5Compat
        Qt6::Multimedia
        Qt6::PrintSupport
        Qt6::WebEngineWidgets
        Qt6::Widgets
        Qt6::Svg
        $<$<BOOL:${WITH_TTS}>:Qt6::TextToSpeech>
        $<$<PLATFORM_ID:Windows>:dwmapi>
)

target_include_directories(${GOLDENDICT} PRIVATE
        ${PROJECT_SOURCE_DIR}/thirdparty/qtsingleapplication/src
        ${PROJECT_SOURCE_DIR}/src/
        ${PROJECT_SOURCE_DIR}/src/common
        ${PROJECT_SOURCE_DIR}/src/dict
        ${PROJECT_SOURCE_DIR}/src/dict/utils
        ${PROJECT_SOURCE_DIR}/src/ui
)




#### Compile definitions

# Disable deprecated staffs for Qt<=6.7 (Bump this if ever consider bump Qt version)
target_compile_definitions(${GOLDENDICT} PRIVATE
        QT_DISABLE_DEPRECATED_UP_TO=0x060700
        QT_NO_DEPRECATED_WARNINGS
)

# make life harder https://doc.qt.io/qt-6/qtglobal.html#QT_ENABLE_STRICT_MODE_UP_TO
if (Qt6Widgets_VERSION VERSION_GREATER_EQUAL 6.8.2)
    target_compile_definitions(${GOLDENDICT} PRIVATE
            QT_ENABLE_STRICT_MODE_UP_TO=0x060800
    )
endif ()

target_compile_definitions(${GOLDENDICT} PUBLIC
        MAKE_CHINESE_CONVERSION_SUPPORT
        $<$<BOOL:${WIN32}>:__WIN32>
        $<$<BOOL:${WITH_FFMPEG_PLAYER}>:MAKE_FFMPEG_PLAYER>
        $<$<BOOL:${WITH_QT_MULTIMEDIA}>:MAKE_QTMULTIMEDIA_PLAYER>
        $<$<BOOL:${WITH_TTS}>:TTS_SUPPORT>
        $<$<BOOL:${WITH_EPWING_SUPPORT}>:EPWING_SUPPORT>
        $<$<BOOL:${WITH_ZIM}>:MAKE_ZIM_SUPPORT>
        $<$<BOOL:${WITH_VCPKG_BREAKPAD}>:USE_BREAKPAD>
)

#### add translations

# include all *ts files under locale
file(GLOB TRANS_FILES "locale/*.ts")

if (WIN32)
    # Put generated files to output dir's locale
    set_source_files_properties(${TRANS_FILES} PROPERTIES OUTPUT_LOCATION "${GD_WIN_OUTPUT_DIR}/locale")
else ()
    set_source_files_properties(${TRANS_FILES} PROPERTIES OUTPUT_LOCATION "${CMAKE_CURRENT_BINARY_DIR}/locale")
endif ()

qt_add_translations(${GOLDENDICT} TS_FILES ${TRANS_FILES}
        QM_FILES_OUTPUT_VARIABLE qm_files
        LUPDATE_OPTIONS "-no-ui-lines -locations none -no-obsolete")

add_dependencies(${GOLDENDICT} "release_translations")

#### Dependencies and Packaging (Don't unify them. They have little in common!)

if (LINUX OR BSD)
    include(cmake/Deps_Linux.cmake)
    include(cmake/Package_Linux.cmake)
elseif (WIN32)
    include(cmake/Deps_Vcpkg.cmake)
    include(cmake/Package_Windows.cmake)
else ()
    include(cmake/Deps_macOS.cmake)
    include(cmake/Package_macOS.cmake)
endif ()

feature_summary(WHAT ALL DESCRIPTION "Build configuration:")
