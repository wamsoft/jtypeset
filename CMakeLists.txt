cmake_minimum_required(VERSION 3.24)

if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    add_compile_options("$<$<AND:$<C_COMPILER_ID:MSVC>,$<COMPILE_LANGUAGE:C>>:/utf-8>")
    add_compile_options("$<$<AND:$<CXX_COMPILER_ID:MSVC>,$<COMPILE_LANGUAGE:CXX>>:/utf-8>")
    add_compile_options("$<$<AND:$<CXX_COMPILER_ID:MSVC>,$<COMPILE_LANGUAGE:CXX>>:/Zc:__cplusplus>")
endif()

# MSVC の /showIncludes を英語に（Ninja のヘッダ依存の記録漏れ対策。cmake/msvc_english_output.cmake）
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    include(${CMAKE_CURRENT_SOURCE_DIR}/cmake/msvc_english_output.cmake)
endif()

# vcpkg: toolchain が渡されていなければ VCPKG_ROOT から補う（pip / scikit-build-core 経由のビルド用）
if(NOT CMAKE_TOOLCHAIN_FILE AND DEFINED ENV{VCPKG_ROOT} AND EXISTS "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake")
    set(CMAKE_TOOLCHAIN_FILE "$ENV{VCPKG_ROOT}/scripts/buildsystems/vcpkg.cmake" CACHE FILEPATH "vcpkg toolchain")
endif()

# ツール（tools/: Markdown 変換器・md2pdf）。md4c が要るので vcpkg の feature "tools" を足す。
# （project() より前に決める。PROJECT_IS_TOP_LEVEL はまだ無いのでソースの位置で判定）
if(CMAKE_SOURCE_DIR STREQUAL CMAKE_CURRENT_SOURCE_DIR)
    set(_typeset_tools_default ON)
else()
    set(_typeset_tools_default OFF)
endif()
option(TYPESET_BUILD_TOOLS "Build command-line tools (tools/: Markdown converter, md2pdf; needs md4c)" ${_typeset_tools_default})
# ビューワー（tools/viewer、SDL3）。既定は OFF。ライブラリ（typeset / typeset_md）は SDL3 を見ない（ビューワー化検討.md §9-6）
option(TYPESET_BUILD_VIEWER "Build the Markdown viewer (tools/viewer; needs SDL3 via vcpkg feature viewer)" OFF)
if(TYPESET_BUILD_VIEWER AND NOT TYPESET_BUILD_TOOLS)
    message(FATAL_ERROR "TYPESET_BUILD_VIEWER needs TYPESET_BUILD_TOOLS=ON")
endif()
if(TYPESET_BUILD_TOOLS)
    list(APPEND VCPKG_MANIFEST_FEATURES "tools")
endif()
if(TYPESET_BUILD_VIEWER)
    list(APPEND VCPKG_MANIFEST_FEATURES "viewer")
endif()

project(typeset VERSION 0.3.0 LANGUAGES C CXX)
if(COMMAND typeset_msvc_english_output)
    typeset_msvc_english_output()
endif()

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

option(TYPESET_BUILD_SAMPLES "Build sample executables" ${PROJECT_IS_TOP_LEVEL})
option(TYPESET_BUILD_TESTS "Build unit tests (doctest)" ${PROJECT_IS_TOP_LEVEL})
option(TYPESET_BUILD_PYTHON "Build pybind11 Python bindings" OFF)
option(TYPESET_HANDLER_MICROTEX "Build the MicroTeX (LaTeX math) object handler (default ON; tinyxml2 from vcpkg, MicroTeX via FetchContent)" ON)
option(TYPESET_HANDLER_MERMAID "Build the mermaid (flowchart / sequence diagram) object handler (default ON; no extra dependency)" ON)

if(TYPESET_BUILD_PYTHON)
    # 拡張モジュールに静的ライブラリをリンクするので全部 PIC にする
    set(CMAKE_POSITION_INDEPENDENT_CODE ON)
endif()

#------------------------------------------------------------------------------
# 依存
#------------------------------------------------------------------------------
find_package(Freetype REQUIRED)
find_package(harfbuzz CONFIG REQUIRED)
find_package(ZLIB REQUIRED)
find_package(libunibreak CONFIG REQUIRED)
find_path(STB_INCLUDE_DIRS "stb_image.h" REQUIRED)

# glyphware（フォントエンジン）。GLYPHWARE_DIR でローカルツリーを指すか、
# 未指定なら GitHub から FetchContent で取る（cmake/glyphware.cmake）
include(cmake/glyphware.cmake)

#------------------------------------------------------------------------------
# ライブラリ本体
#------------------------------------------------------------------------------
set(TYPESET_SOURCES
    src/geom.cpp
    src/font/font_set.cpp
    src/font/font_files.cpp
    src/dl/display_list.cpp
    src/dl/item_index.cpp
    src/view/document_view.cpp
    src/view/document_text.cpp
    src/image/image.cpp
    src/obj/object.cpp
    src/obj/svg_import.cpp
    # text: Unicode / JLReq のテーブル
    src/text/utf.cpp
    src/text/encoding.cpp
    src/notation/notation.cpp
    src/text/char_class.cpp
    src/text/spacing_table.cpp
    src/text/orientation.cpp
    src/text/hyphenation.cpp
    src/text/line_break.cpp
    # inl: インライン組版
    src/inl/shaper.cpp
    src/inl/annotation.cpp
    src/inl/item_builder.cpp
    src/inl/line_breaker.cpp
    src/inl/paragraph_layouter.cpp
    src/inl/query.cpp
    src/inl/tag_parser.cpp
    src/inl/color_glyph.cpp
    # page: ブロック／ページ
    src/page/page.cpp
    src/page/flow_layouter.cpp
    src/backend/raster.cpp
    src/backend/path_raster.cpp
    src/backend/sfnt_info.cpp
    src/backend/pdf_writer.cpp
    src/backend/svg_writer.cpp
)

add_library(typeset STATIC ${TYPESET_SOURCES})
add_library(typeset::typeset ALIAS typeset)

target_include_directories(typeset
    PUBLIC
        $<BUILD_INTERFACE:${CMAKE_CURRENT_SOURCE_DIR}/include>
        $<INSTALL_INTERFACE:include>
    PRIVATE
        ${STB_INCLUDE_DIRS}
)
target_link_libraries(typeset
    PUBLIC
        glyphware::glyphware
    PRIVATE
        Freetype::Freetype
        harfbuzz::harfbuzz
        harfbuzz::harfbuzz-subset
        ZLIB::ZLIB
        libunibreak::libunibreak
)

if(MSVC)
    target_compile_definitions(typeset PUBLIC NOMINMAX)
    target_compile_options(typeset PRIVATE /W3 /permissive-)
else()
    target_compile_options(typeset PRIVATE -Wall -Wextra)
endif()

#------------------------------------------------------------------------------
# サンプル
#------------------------------------------------------------------------------
if(TYPESET_BUILD_SAMPLES)
    add_executable(sample_dl samples/sample_dl.cpp)
    target_link_libraries(sample_dl PRIVATE typeset)

    add_executable(sample_inline samples/sample_inline.cpp)
    target_link_libraries(sample_inline PRIVATE typeset)

    add_executable(sample_script samples/sample_script.cpp)
    target_link_libraries(sample_script PRIVATE typeset)

    add_executable(sample_novel samples/sample_novel.cpp)
    target_link_libraries(sample_novel PRIVATE typeset)

    add_executable(sample_tech samples/sample_tech.cpp)
    target_link_libraries(sample_tech PRIVATE typeset)

    add_executable(sample_objects samples/sample_objects.cpp)
    target_link_libraries(sample_objects PRIVATE typeset)

    add_executable(sample_report samples/sample_report.cpp)
    target_link_libraries(sample_report PRIVATE typeset)

    add_executable(sample_text_style samples/sample_text_style.cpp)
    target_link_libraries(sample_text_style PRIVATE typeset)

    add_executable(sample_game samples/sample_game.cpp)
    target_link_libraries(sample_game PRIVATE typeset)

    add_executable(sample_intl samples/sample_intl.cpp)
    target_link_libraries(sample_intl PRIVATE typeset)
endif()

#------------------------------------------------------------------------------
# 外部オブジェクトのハンドラ（任意ターゲット。テストと Python が使うので先に）
#------------------------------------------------------------------------------
if(TYPESET_HANDLER_MICROTEX)
    add_subdirectory(handlers/microtex)
endif()
if(TYPESET_HANDLER_MERMAID)
    add_subdirectory(handlers/mermaid)
endif()

#------------------------------------------------------------------------------
# ツール（Markdown 変換器 typeset_md、md2pdf）。ハンドラのターゲットがあればリンクする
#------------------------------------------------------------------------------
if(TYPESET_BUILD_TOOLS)
    add_subdirectory(tools)
endif()

#------------------------------------------------------------------------------
# テスト
#------------------------------------------------------------------------------
if(TYPESET_BUILD_TESTS)
    enable_testing()
    add_subdirectory(tests)
endif()

#------------------------------------------------------------------------------
# Python バインド
#------------------------------------------------------------------------------

# リファレンス（Doxygen があれば）: cmake --build <build> --target docs → build/docs/cpp/html/index.html
find_package(Doxygen QUIET)
if(DOXYGEN_FOUND)
    add_custom_target(docs
        COMMAND ${DOXYGEN_EXECUTABLE} ${CMAKE_SOURCE_DIR}/docs/Doxyfile
        WORKING_DIRECTORY ${CMAKE_SOURCE_DIR}
        COMMENT "Doxygen: C++ reference → build/docs/cpp"
        VERBATIM)
endif()

if(TYPESET_BUILD_PYTHON)
    add_subdirectory(python)
endif()
