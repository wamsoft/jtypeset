# md2pdf — Markdown → PDF（Python 版 jtypeset-md と同じ指定を受ける）
add_executable(md2pdf main.cpp)
target_link_libraries(md2pdf PRIVATE typeset_md)
if(MSVC)
    target_compile_options(md2pdf PRIVATE /utf-8)
endif()
