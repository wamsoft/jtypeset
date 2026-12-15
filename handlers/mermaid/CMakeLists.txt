# mermaid ハンドラ（任意ターゲット。追加の依存なし。本体 typeset には依存を足さない）
#
#   cmake -DTYPESET_HANDLER_MERMAID=ON ...（既定 ON）
#
# mermaid の図（flowchart / sequenceDiagram のサブセット）を解析し、層状配置で組んで
# 表示リスト（Path / RectItem / GlyphRun）で返す。文字の寸法は typeset のシェイパで測る。

add_library(typeset_mermaid STATIC
    mermaid_parse.cpp
    mermaid_layout.cpp
    mermaid_handler.cpp
    mermaid_pie.cpp
    mermaid_state.cpp
    mermaid_class.cpp
    mermaid_er.cpp
    mermaid_gantt.cpp)
target_include_directories(typeset_mermaid PUBLIC ${CMAKE_CURRENT_SOURCE_DIR})
target_link_libraries(typeset_mermaid PUBLIC typeset)
if(MSVC)
    target_compile_options(typeset_mermaid PRIVATE /utf-8)
endif()

if(TYPESET_BUILD_SAMPLES)
    add_executable(sample_mermaid sample_mermaid.cpp)
    target_link_libraries(sample_mermaid PRIVATE typeset_mermaid)
    target_include_directories(sample_mermaid PRIVATE ${CMAKE_SOURCE_DIR}/samples)
    if(MSVC)
        target_compile_options(sample_mermaid PRIVATE /utf-8)
    endif()
endif()
