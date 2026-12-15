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

# コードブロックの色付け（Lexilla）。vcpkg の lexilla は Windows 専用なので、scintilla.org の配布 zip を
# FetchContent で取り（ハッシュは vcpkg のポートと同じ）、字句解析器を静的ライブラリにする。
# OFF なら色付けせずに単色で組む（ダウンロードしない）
option(TYPESET_TOOLS_HIGHLIGHT "Highlight code blocks with Lexilla (downloads Lexilla/Scintilla sources)" ON)
if(TYPESET_TOOLS_HIGHLIGHT)
    include(FetchContent)
    FetchContent_Declare(lexilla
        URL https://www.scintilla.org/lexilla546.zip
        URL_HASH SHA512=7290de2acbe9e52cac31aa3bf89dae66faa2040b45e715a2e18d2dd5804b2486dac8ae1cec68d8dc9215fc953628d492dbf57e61751011d17c3d70899a47dec0
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        SOURCE_SUBDIR "cmake-not-used")
    FetchContent_Declare(scintilla
        URL https://www.scintilla.org/scintilla558.zip
        URL_HASH SHA512=b1cb0249426331c9fa14e3d3908be629814b10cba552f40ee7e7fe93957994a49550dd0ecb5a3d21d44f91ae9ba91f5fc3c1248700ddebcc7cd41334dc41adaf
        DOWNLOAD_EXTRACT_TIMESTAMP TRUE
        SOURCE_SUBDIR "cmake-not-used")
    FetchContent_MakeAvailable(lexilla scintilla)

    file(GLOB LEXILLA_SOURCES CONFIGURE_DEPENDS
        ${lexilla_SOURCE_DIR}/lexlib/*.cxx
        ${lexilla_SOURCE_DIR}/lexers/*.cxx)
    add_library(lexilla_core STATIC ${LEXILLA_SOURCES} ${lexilla_SOURCE_DIR}/src/Lexilla.cxx)
    target_include_directories(lexilla_core
        PUBLIC ${lexilla_SOURCE_DIR}/include ${scintilla_SOURCE_DIR}/include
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
