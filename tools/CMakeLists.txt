# ツール（任意ターゲット。TYPESET_BUILD_TOOLS=ON。md4c は vcpkg の feature "tools"）
#
#   md/      typeset_md   Markdown（md4c）→ block::Flow の変換器。md2pdf とビューワーが共有する
#   md2pdf/  md2pdf       Markdown → PDF のコマンドライン（Python 版 jtypeset-md の C++ 版）

add_subdirectory(md)
add_subdirectory(md2pdf)
