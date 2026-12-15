# typeset_md — Markdown → block::Flow（md4c で解析し、脚注・front matter・{#label}・ルビは前後処理で足す）
find_package(md4c CONFIG REQUIRED)

add_library(typeset_md STATIC
    md_convert.cpp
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

if(MSVC)
    target_compile_options(typeset_md PRIVATE /utf-8 /W3 /permissive-)
else()
    target_compile_options(typeset_md PRIVATE -Wall -Wextra)
endif()
