// フォントファイルのメタ情報と、探す場所の決まり（font_files）の検算
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>

#include "typeset/font/font_files.hpp"

using namespace typeset;
namespace fs = std::filesystem;

TEST_CASE("font_files: name / OS/2 を読む") {
    std::vector<font::FontFileFace> faces;
    if (!fs::exists("data/NotoSerifJP-Regular.otf")) return;   // make fontdata していない
    REQUIRE(font::readFontFaces("data/NotoSerifJP-Regular.otf", faces));
    REQUIRE(faces.size() == 1);
    CHECK(faces[0].faceIndex == 0);
    CHECK(faces[0].weight == 400);
    CHECK_FALSE(faces[0].italic);
    CHECK(faces[0].family.find("Noto Serif") == 0);
    if (fs::exists("data/NotoSerif-Italic.ttf")) {
        faces.clear();
        REQUIRE(font::readFontFaces("data/NotoSerif-Italic.ttf", faces));
        CHECK(faces[0].family == "Noto Serif");
        CHECK(faces[0].italic);
    }
    if (fs::exists("data/NotoSerifJP-Bold.otf")) {
        faces.clear();
        REQUIRE(font::readFontFaces("data/NotoSerifJP-Bold.otf", faces));
        CHECK(faces[0].weight == 700);
    }
    faces.clear();
    CHECK_FALSE(font::readFontFaces("data/hyph-en-us.tex", faces));
    CHECK_FALSE(font::readFontFaces("data/no-such-file.otf", faces));
}

TEST_CASE("font_files: フォルダを並べる（同じファイルは 1 度）") {
    if (!fs::exists("data/NotoSerifJP-Regular.otf")) return;
    const std::vector<font::FontFileFace> once = font::scanFontDirs({"data"}, false);
    const std::vector<font::FontFileFace> twice = font::scanFontDirs({"data", "./data", "no-such-dir"}, false);
    CHECK(!once.empty());
    CHECK(once.size() == twice.size());
    CHECK(std::all_of(once.begin(), once.end(), [](const font::FontFileFace& f) { return font::isFontFileName(f.path); }));
    CHECK(font::isFontFileName("a/B.OTF"));
    CHECK(font::isFontFileName("x.ttc"));
    CHECK_FALSE(font::isFontFileName("x.woff2"));
}

TEST_CASE("font_files: 共有フォントフォルダ・OS のフォント・環境変数") {
    const std::vector<std::string> shared = font::sharedFontDirs();
    REQUIRE(shared.size() == 2);
    CHECK(shared[0] == font::userSharedFontDir());
    for (const std::string& d : shared) {
        const fs::path p = fs::u8path(d);
        CHECK(p.filename() == "fonts");
        CHECK(p.parent_path().filename() == "wamsoft");
    }
    for (const std::string& d : font::systemFontDirs()) CHECK(fs::is_directory(fs::u8path(d)));
#ifdef _WIN32
    _putenv_s("TS_TEST_FONT_PATH", "C:\\a\\fonts; D:/b ;;");
    CHECK(font::fontPathFromEnv("TS_TEST_FONT_PATH") == std::vector<std::string>{"C:\\a\\fonts", "D:/b"});
    CHECK_FALSE(font::systemFontDirs().empty());
#else
    setenv("TS_TEST_FONT_PATH", "/a/fonts: /b ;/c", 1);
    CHECK(font::fontPathFromEnv("TS_TEST_FONT_PATH") == std::vector<std::string>{"/a/fonts", "/b", "/c"});
#endif
    CHECK(font::fontPathFromEnv("TS_TEST_NO_SUCH_VAR").empty());
}
