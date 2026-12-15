# md_viewer — Markdown ビューワー（段 1 の試作: 縦長の 1 ページに組んで SDL3 の窓に見えている所を描く）
# TYPESET_BUILD_VIEWER=ON のときだけ。SDL3 は vcpkg の feature "viewer"
find_package(SDL3 CONFIG REQUIRED)

add_executable(md_viewer main.cpp)
target_link_libraries(md_viewer PRIVATE typeset_md SDL3::SDL3)
if(MSVC)
    target_compile_options(md_viewer PRIVATE /utf-8)
endif()
