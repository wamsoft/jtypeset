#ifndef TYPESET_FONT_FONT_FILES_HPP
#define TYPESET_FONT_FONT_FILES_HPP

//---------------------------------------------------------------------------
// font_files — フォントファイルを探して、family・ウェイトなどのメタ情報を読む
//
// FontSet へ登録する前の「どこにどのフォントがあるか」を受け持つ。アプリはここで得た一覧を
// FontDeclaration にして FontSet::declare する（実際に使う face しか開かない）。
//
// 探す場所の決まり（アプリ共通。順に優先）:
//   1. 環境変数 JTYPESET_FONT_PATH（fontPathFromEnv）
//   2. 文書・案件のフォント（アプリが決める）
//   3. アプリ自身の data/（アプリが決める）
//   4. 共有フォントフォルダ（sharedFontDirs。ユーザーごと → マシン全体）
//   5. OS のフォント（systemFontDirs。システム ＋ ユーザーフォント）
// 共有フォントフォルダは、同じフォントを使う複数のアプリが 1 組だけ持つための場所:
//   Windows  %LOCALAPPDATA%\wamsoft\fonts             / %ProgramData%\wamsoft\fonts
//   macOS    ~/Library/Application Support/wamsoft/fonts / /Library/Application Support/wamsoft/fonts
//   Linux    $XDG_DATA_HOME/wamsoft/fonts（既定 ~/.local/share）/ /usr/share/wamsoft/fonts
//
// パスはすべて UTF-8。
//---------------------------------------------------------------------------

#include <string>
#include <vector>

namespace typeset::font {

/// フォントファイルの中の 1 face
struct FontFileFace {
    std::string path;
    int faceIndex = 0;        ///< TTC / OTC の何番目か
    std::string family;       ///< name ID 16（無ければ 1）
    std::string subfamily;    ///< name ID 17（無ければ 2）
    int weight = 400;         ///< OS/2 usWeightClass
    bool italic = false;
};

/// 拡張子が .ttf / .otf / .ttc / .otc か
bool isFontFileName(const std::string& path);

/// sfnt（TTC を含む）の name / OS/2 を読む。ファイル全体は読まず、必要な表だけ読む。
/// face が 1 つも読めなければ false
bool readFontFaces(const std::string& path, std::vector<FontFileFace>& out);

/// フォルダの中のフォントを並べる（recursive なら下の階層も）。無いフォルダは飛ばす。
/// 同じファイルは 1 度だけ（フォルダが重なっていても）
std::vector<FontFileFace> scanFontDirs(const std::vector<std::string>& dirs, bool recursive = true);

/// 共有フォントフォルダ（ユーザーごと → マシン全体。まだ無くても返す）
std::vector<std::string> sharedFontDirs();
/// フォントを入れる先（ユーザーごとの共有フォントフォルダ。管理者の権限が要らない方）
std::string userSharedFontDir();

/// OS のフォントのフォルダ（システム ＋ ユーザーフォント。あるものだけ）
std::vector<std::string> systemFontDirs();

/// 環境変数のフォルダの並び（Windows は ';'、ほかは ':' か ';' で区切る）。無ければ空
std::vector<std::string> fontPathFromEnv(const char* name = "JTYPESET_FONT_PATH");

} // namespace typeset::font

#endif // TYPESET_FONT_FONT_FILES_HPP
