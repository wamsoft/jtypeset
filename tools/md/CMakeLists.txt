# typeset_md — Markdown → block::Flow（md4c で解析し、脚注・front matter・{#label}・ルビは前後処理で足す）
find_package(md4c CONFIG REQUIRED)

add_library(typeset_md STATIC
    md_convert.cpp
    md_highlight.cpp
    md_tree.cpp
    md_yaml.cpp)
target_include_directories(typeset_md PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(typeset_md PUBLIC typeset PRIVATE md4c::md4c)

# 数式・mermaid のハンドラがビルドされていれば使う（無ければ数式は代替テキスト、mermaid はコードのまま）
if(TARGET typeset_microtex)
    target_link_libraries(typeset_md PRIVATE typeset_microtex)
    target_compile_definitions(typeset_md PRIVATE TYPESET_MD_HAS_MICROTEX)
endif()
if(TARGET typeset_mermaid)
    target_link_libraries(typeset_md PRIVATE typeset_mermaid)
    target_compile_definitions(typeset_md PRIVATE TYPESET_MD_HAS_MERMAID)
endif()

# コードブロックの色付け（Lexilla）。vcpkg の lexilla は Windows 専用（msbuild）なので、GitHub の ScintillaOrg/lexilla の
# タグ（scintilla.org の配布 zip と中身は同じ）を FetchContent で取り、字句解析器を静的ライブラリにする。Lexilla が参照する
# Scintilla のヘッダ 3 つは third_party/scintilla に持つ（Scintilla は GitHub に公式の置き場が無いため）。
# OFF なら色付けせずに単色で組む（ダウンロードしない）
option(TYPESET_TOOLS_HIGHLIGHT "Highlight code blocks with Lexilla (downloads Lexilla sources from GitHub)" ON)
if(TYPESET_TOOLS_HIGHLIGHT)
    include(FetchContent)
    FetchContent_Declare(lexilla
        URL https://github.com/ScintillaOrg/lexilla/archive/refs/tags/rel-5-4-6.tar.gz
        URL_HASH SHA256=44ccf9a8db60c9d7e9e16472b3f3c74dedfe8bf2acd2340db673ae81ea72b990
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        SOURCE_SUBDIR "cmake-not-used")
    FetchContent_MakeAvailable(lexilla)
    set(SCINTILLA_INCLUDE_DIR ${CMAKE_CURRENT_SOURCE_DIR}/third_party/scintilla/include)

    file(GLOB LEXILLA_SOURCES CONFIGURE_DEPENDS
        ${lexilla_SOURCE_DIR}/lexlib/*.cxx
        ${lexilla_SOURCE_DIR}/lexers/*.cxx)
    add_library(lexilla_core STATIC ${LEXILLA_SOURCES} ${lexilla_SOURCE_DIR}/src/Lexilla.cxx)
    target_include_directories(lexilla_core
        PUBLIC ${lexilla_SOURCE_DIR}/include ${SCINTILLA_INCLUDE_DIR}
        PRIVATE ${lexilla_SOURCE_DIR}/lexlib)
    target_compile_features(lexilla_core PUBLIC cxx_std_17)
    if(MSVC)
        target_compile_options(lexilla_core PRIVATE /W0 /utf-8)
        target_compile_definitions(lexilla_core PRIVATE _CRT_SECURE_NO_DEPRECATE)
    else()
        target_compile_options(lexilla_core PRIVATE -w)
    endif()
    target_link_libraries(typeset_md PRIVATE lexilla_core)
    target_compile_definitions(typeset_md PRIVATE TYPESET_MD_HAS_LEXILLA)
endif()

if(MSVC)
    target_compile_options(typeset_md PRIVATE /utf-8 /W3 /permissive-)
else()
    target_compile_options(typeset_md PRIVATE -Wall -Wextra)
endif()
