// フォントファイルのメタ情報と、探す場所の決まり（font_files）の検算
#include <doctest/doctest.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>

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

TEST_CASE("font_files: 設定ファイルの fonts") {
    const fs::path dir = fs::temp_directory_path() / "typeset_test_config";
    fs::remove_all(dir);
    fs::create_directories(dir);
    auto write = [&](const char* name, const std::string& text) {
        std::ofstream(dir / name, std::ios::binary) << text;
        return (dir / name).u8string();
    };
    const fs::path base = dir.lexically_normal();
    auto rel = [&](const char* p) { return (base / fs::u8path(p)).lexically_normal().u8string(); };
    std::string err;

    // コメント・末尾のカンマ・ほかのキー・BOM・\u のエスケープ
    const std::string a = write("a.json",
                                "\xEF\xBB\xBF{\n"
                                "  // tools の中のフォント\n"
                                "  \"other\": {\"x\": [1, 2.5, true, null, \"s\"]},\n"
                                "  /* 複数行の\n     コメント */\n"
                                "  \"fonts\": [\"mdyomu/data\", \"../fonts\", \"\\u30d5\\u30a9\\u30f3\\u30c8\",],\n"
                                "}\n");
    const std::vector<std::string> got = font::fontPathFromConfig(a, &err);
    CHECK(err.empty());
    REQUIRE(got.size() == 3);
    CHECK(got[0] == rel("mdyomu/data"));
    CHECK(got[1] == rel("../fonts"));
    CHECK(got[2] == rel(u8"フォント"));

    // 文字列 1 つ・絶対パス
#ifdef _WIN32
    const std::string absDir = "C:/abs/fonts";
#else
    const std::string absDir = "/abs/fonts";
#endif
    CHECK(font::fontPathFromConfig(write("b.json", "{\"fonts\": \"" + absDir + "\"}"), &err) ==
          std::vector<std::string>{fs::u8path(absDir).lexically_normal().u8string()});
    CHECK(font::fontPathFromConfig(write("c.json", "{\"name\": 1}"), &err).empty());
    CHECK(err.empty());

    // 無いファイルはエラーにしない・書式の誤りは行番号つきで
    CHECK(font::fontPathFromConfig((dir / "none.json").u8string(), &err).empty());
    CHECK(err.empty());
    CHECK(font::fontPathFromConfig(write("d.json", "{\n\"fonts\": [1]\n}"), &err).empty());
    CHECK(err.find("2 行目") == 0);
    CHECK(font::fontPathFromConfig(write("e.json", "[\"x\"]"), &err).empty());
    CHECK_FALSE(err.empty());
    CHECK(font::fontPathFromConfig(write("f.json", "{\"fonts\": [\"x\"]} x"), &err).empty());
    CHECK_FALSE(err.empty());

    // ファイル名をフォルダの順に探す
    write("x.ttf", "");
    fs::create_directories(dir / "sub");
    std::ofstream(dir / "sub" / "x.ttf", std::ios::binary) << "";
    CHECK(fs::u8path(font::findFontFile("x.ttf", {(dir / "none").u8string(), (dir / "sub").u8string(), dir.u8string()})) ==
          dir / "sub" / "x.ttf");
    CHECK(font::findFontFile("y.ttf", {dir.u8string()}).empty());
    CHECK(font::findFontFile("sub", {dir.u8string()}).empty());   // フォルダは返さない

    // 環境変数 → 設定ファイル（このテストの実行ファイルの隣には置かない）
#ifdef _WIN32
    _putenv_s("TS_TEST_APP_FONTS", "C:\\env\\fonts");
    const std::vector<std::string> app = font::appFontDirs("TS_TEST_APP_FONTS", &err);
    REQUIRE(!app.empty());
    CHECK(app[0] == "C:\\env\\fonts");
    _putenv_s("TS_TEST_APP_FONTS", "");
#endif

    // 実行ファイルの隣の「実行ファイル名.json」
    const fs::path cfg = fs::u8path(font::appConfigPath());
    CHECK(cfg.extension() == ".json");
    CHECK(fs::is_directory(cfg.parent_path()));
    fs::remove_all(dir);
}
