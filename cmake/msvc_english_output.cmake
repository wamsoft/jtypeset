# MSVC の /showIncludes を英語に固定する（Ninja がヘッダの依存を記録できるように）
#
# Ninja は cl の /showIncludes の行を、configure 時に測った接頭辞（rules.ninja の
# msvc_deps_prefix。英語なら "Note: including file:"）で見分ける。cl の表示言語は VSLANG
# （無ければ OS / Visual Studio の表示言語）で決まるので、configure とビルドで言語が違うと
# 接頭辞が合わず、ヘッダの依存が 1 つも記録されない（ヘッダを変えても .cpp が再コンパイルされない）。
#
# そこで 2 段で英語に揃える:
#   1. project() より前に include する … VSLANG=1033 を環境に立て、configure 中の測定を英語にする
#   2. project() の後で typeset_msvc_english_output() を呼ぶ … コンパイラを
#      `cmake -E env VSLANG=1033` 経由で起動する（CMAKE_<LANG>_COMPILER_LAUNCHER）。
#      cmake --build / ninja 直叩き / IDE のどれでもビルド時の出力が英語になる
#
# 接頭辞は build ディレクトリに焼かれて再 configure でも測り直さないので、日本語で測った
# build ディレクトリには警告を出す（build/<preset>/CMakeFiles/<版>/CMake*Compiler.cmake を消して configure し直す）。
if(CMAKE_HOST_WIN32)
    set(ENV{VSLANG} 1033)
endif()

function(typeset_msvc_english_output)
    if(NOT MSVC OR NOT CMAKE_GENERATOR MATCHES "Ninja")
        return()
    endif()
    foreach(lang C CXX)
        # launcher が既に決まっている（利用者の指定や sccache など）ときは触らない。そのときは環境で VSLANG=1033 を立てる
        if(NOT DEFINED CMAKE_${lang}_COMPILER_LAUNCHER)
            set(CMAKE_${lang}_COMPILER_LAUNCHER "${CMAKE_COMMAND};-E;env;VSLANG=1033" PARENT_SCOPE)
        endif()
        if(CMAKE_${lang}_CL_SHOWINCLUDES_PREFIX AND NOT CMAKE_${lang}_CL_SHOWINCLUDES_PREFIX MATCHES "^Note: ")
            message(WARNING
                "${lang} の /showIncludes の接頭辞が英語ではありません（\"${CMAKE_${lang}_CL_SHOWINCLUDES_PREFIX}\"）。"
                "このままではヘッダの依存が記録されません。${CMAKE_BINARY_DIR}/CMakeFiles/<CMake の版>/CMake${lang}Compiler.cmake を消して configure し直してください")
        endif()
    endforeach()
endfunction()
