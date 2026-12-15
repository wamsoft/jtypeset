#include "md_highlight.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <map>
#include <memory>

#ifdef TYPESET_MD_HAS_LEXILLA
#include "ILexer.h"
#include "Lexilla.h"
#include "SciLexer.h"
#endif

namespace typeset::md {

namespace {

std::string lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

// ------------------------------------------------------------------------------
// 言語の表（fence の言語名 → 字句解析器とキーワード）
// ------------------------------------------------------------------------------

struct Language {
    const char* lexer;
    std::vector<const char*> keywords;      ///< WordListSet(n, ...) の n 番目
    std::vector<std::pair<const char*, const char*>> properties;
};

const char* const kCKeywords =
    "auto break case const continue default do else enum extern for goto if inline register restrict return "
    "sizeof static struct switch typedef union volatile while _Alignas _Alignof _Atomic _Bool _Complex _Generic "
    "_Imaginary _Noreturn _Static_assert _Thread_local true false NULL";
const char* const kCTypes =
    "char double float int long short signed unsigned void bool size_t ptrdiff_t int8_t int16_t int32_t int64_t "
    "uint8_t uint16_t uint32_t uint64_t intptr_t uintptr_t wchar_t FILE";
const char* const kCppKeywords =
    "alignas alignof and and_eq asm auto bitand bitor break case catch class compl concept const consteval "
    "constexpr constinit const_cast continue co_await co_return co_yield decltype default delete do dynamic_cast "
    "else enum explicit export extern false final for friend goto if import inline module mutable namespace new "
    "noexcept not not_eq nullptr operator or or_eq override private protected public register reinterpret_cast "
    "requires return sizeof static static_assert static_cast struct switch template this thread_local throw true "
    "try typedef typeid typename union using virtual volatile while xor xor_eq NULL";
const char* const kCppTypes =
    "bool char char8_t char16_t char32_t double float int long short signed unsigned void wchar_t size_t "
    "ptrdiff_t int8_t int16_t int32_t int64_t uint8_t uint16_t uint32_t uint64_t intptr_t uintptr_t";
const char* const kJavaKeywords =
    "abstract assert break case catch class continue default do else enum extends final finally for if "
    "implements import instanceof interface native new package private protected public return static strictfp "
    "super switch synchronized this throw throws transient try volatile while var record yield sealed permits "
    "true false null";
const char* const kJavaTypes = "boolean byte char double float int long short void String Object";
const char* const kCsKeywords =
    "abstract as base break case catch checked class const continue default delegate do else enum event explicit "
    "extern false finally fixed for foreach goto if implicit in interface internal is lock namespace new null "
    "operator out override params private protected public readonly ref return sealed sizeof stackalloc static "
    "struct switch this throw true try typeof unchecked unsafe using virtual volatile while async await var "
    "dynamic record init get set value yield where partial";
const char* const kCsTypes =
    "bool byte char decimal double float int long object sbyte short string uint ulong ushort void nint nuint";
const char* const kJsKeywords =
    "async await break case catch class const continue debugger default delete do else export extends finally "
    "for from function get if import in instanceof let new of return set static super switch this throw try "
    "typeof var void while with yield true false null undefined NaN Infinity";
const char* const kTsKeywords =
    "abstract as async await break case catch class const continue debugger declare default delete do else enum "
    "export extends finally for from function get if implements import in infer instanceof interface is keyof "
    "let namespace new of private protected public readonly return satisfies set static super switch this throw "
    "try type typeof var void while with yield true false null undefined NaN Infinity";
const char* const kTsTypes = "any bigint boolean never number object string symbol unknown void";
const char* const kGoKeywords =
    "break case chan const continue default defer else fallthrough for func go goto if import interface map "
    "package range return select struct switch type var true false nil iota";
const char* const kGoTypes =
    "bool byte complex64 complex128 error float32 float64 int int8 int16 int32 int64 rune string uint uint8 "
    "uint16 uint32 uint64 uintptr any";
const char* const kPythonKeywords =
    "False None True and as assert async await break class continue def del elif else except finally for from "
    "global if import in is lambda nonlocal not or pass raise return try while with yield match case";
const char* const kPythonBuiltins =
    "abs all any ascii bin bool bytearray bytes callable chr classmethod compile complex delattr dict dir divmod "
    "enumerate eval exec filter float format frozenset getattr globals hasattr hash help hex id input int "
    "isinstance issubclass iter len list locals map max memoryview min next object oct open ord pow print "
    "property range repr reversed round set setattr slice sorted staticmethod str sum super tuple type vars zip "
    "Exception ValueError TypeError KeyError IndexError RuntimeError NotImplementedError";
const char* const kRustKeywords =
    "as async await break const continue crate dyn else enum extern false fn for if impl in let loop match mod "
    "move mut pub ref return self Self static struct super trait true type unsafe use where while union";
const char* const kRustTypes =
    "bool char f32 f64 i8 i16 i32 i64 i128 isize str u8 u16 u32 u64 u128 usize String Vec Option Result Box "
    "Some None Ok Err";
const char* const kBashKeywords =
    "if then else elif fi case esac for select while until do done in function time coproc "
    "echo printf read cd export local return exit set unset shift source alias declare eval exec test trap "
    "true false pwd";
const char* const kLuaKeywords =
    "and break do else elseif end false for function goto if in local nil not or repeat return then true until "
    "while";
const char* const kLuaBuiltins =
    "print pairs ipairs type tostring tonumber require setmetatable getmetatable error assert pcall xpcall "
    "select next rawget rawset unpack table string math io os coroutine utf8";
const char* const kRubyKeywords =
    "BEGIN END alias and begin break case class def defined? do else elsif end ensure false for if in module "
    "next nil not or redo rescue retry return self super then true undef unless until when while yield "
    "__FILE__ __LINE__ require require_relative attr_accessor attr_reader attr_writer puts";
const char* const kPerlKeywords =
    "use my our local sub if elsif else unless while until for foreach last next redo return package require "
    "no print say die warn defined undef eq ne lt gt le ge and or not";
const char* const kSqlKeywords =
    "select from where and or not insert into values update set delete create table drop alter index view join "
    "inner left right outer full cross on as group by order having limit offset union all distinct case when "
    "then else end null is in like between exists primary key foreign references default unique check begin "
    "commit rollback transaction with returning asc desc if replace database schema grant revoke trigger "
    "procedure function return declare";
const char* const kSqlTypes =
    "int integer bigint smallint tinyint decimal numeric float real double char varchar text boolean date time "
    "timestamp datetime blob json count sum avg min max cast coalesce";
const char* const kPowerShellKeywords =
    "begin break catch class continue data define do dynamicparam else elseif end enum exit filter finally for "
    "foreach from function if in param process return switch throw trap try until using var while workflow";
const char* const kPowerShellCmdlets =
    "write-host write-output write-error write-warning get-childitem set-location get-location get-content "
    "set-content add-content new-item remove-item copy-item move-item rename-item get-item test-path "
    "invoke-webrequest invoke-restmethod invoke-expression select-object where-object foreach-object "
    "sort-object measure-object group-object get-process start-process stop-process out-file out-null "
    "get-command get-help import-module export-modulemember new-object get-date start-sleep";
const char* const kPowerShellAliases = "cd ls dir cat cp mv rm echo gci gc sc ni ri iwr irm iex select where foreach sort";
const char* const kBatchKeywords =
    "rem set if else goto call echo for in do exist not errorlevel defined exit setlocal endlocal pushd popd cd "
    "md mkdir rd rmdir del copy move start pause shift title cls type ren";
const char* const kCmakeCommands =
    "add_compile_definitions add_compile_options add_custom_command add_custom_target add_definitions "
    "add_dependencies add_executable add_library add_link_options add_subdirectory add_test cmake_minimum_required "
    "cmake_policy configure_file else elseif enable_testing endforeach endfunction endif endmacro endwhile "
    "execute_process file find_library find_package find_path find_program foreach function "
    "get_filename_component get_property get_target_property if include include_directories install list "
    "macro message option project return set set_property set_target_properties string target_compile_definitions "
    "target_compile_features target_compile_options target_include_directories target_link_libraries "
    "target_link_options target_sources unset while fetchcontent_declare fetchcontent_makeavailable";
const char* const kCmakeParameters =
    "public private interface required config static shared module object imported alias all exclude_from_all "
    "version components optional_components quiet module no_default_path paths hints names destination "
    "targets files directory properties cache internal force parent_scope and or not defined strequal equal "
    "matches exists true false on off";
const char* const kJsonKeywords = "true false null";
const char* const kYamlKeywords = "true false yes no null on off True False Yes No Null TRUE FALSE NULL";
const char* const kTomlKeywords = "true false inf nan";
const char* const kCssProperties =
    "align-items animation background background-color background-image border border-bottom border-color "
    "border-left border-radius border-right border-top bottom box-shadow box-sizing clear color column-gap "
    "content cursor display flex flex-direction flex-wrap float font font-family font-size font-style "
    "font-weight gap grid grid-template-columns height justify-content left letter-spacing line-height list-style "
    "margin margin-bottom margin-left margin-right margin-top max-height max-width min-height min-width opacity "
    "outline overflow padding padding-bottom padding-left padding-right padding-top position right row-gap "
    "text-align text-decoration text-transform top transform transition vertical-align visibility white-space "
    "width word-break z-index";

std::map<std::string, Language> buildLanguages() {
    std::map<std::string, Language> m;
    auto add = [&](std::initializer_list<const char*> names, Language l) {
        for (const char* n : names) m[n] = l;
    };
    add({"c", "h"}, {"cpp", {kCKeywords, kCTypes}, {}});
    add({"cpp", "c++", "cc", "cxx", "hpp", "hxx", "h++", "cu", "cuda", "objc", "objective-c", "objectivec", "hlsl", "glsl"},
        {"cpp", {kCppKeywords, kCppTypes}, {}});
    add({"java"}, {"cpp", {kJavaKeywords, kJavaTypes}, {}});
    add({"cs", "csharp", "c#"}, {"cpp", {kCsKeywords, kCsTypes}, {{"lexer.cpp.verbatim.strings.allow.escapes", "0"}}});
    add({"js", "javascript", "jsx", "mjs", "cjs", "node"}, {"cpp", {kJsKeywords}, {{"lexer.cpp.backquoted.strings", "1"}}});
    add({"ts", "typescript", "tsx"}, {"cpp", {kTsKeywords, kTsTypes}, {{"lexer.cpp.backquoted.strings", "1"}}});
    add({"go", "golang"}, {"cpp", {kGoKeywords, kGoTypes}, {{"lexer.cpp.backquoted.strings", "1"}}});
    add({"python", "py", "python3", "py3", "pyi"}, {"python", {kPythonKeywords, kPythonBuiltins}, {}});
    add({"rust", "rs"}, {"rust", {kRustKeywords, kRustTypes}, {}});
    add({"bash", "sh", "shell", "zsh", "ksh"}, {"bash", {kBashKeywords}, {}});
    add({"lua"}, {"lua", {kLuaKeywords, kLuaBuiltins}, {}});
    add({"ruby", "rb"}, {"ruby", {kRubyKeywords}, {}});
    add({"perl", "pl", "pm"}, {"perl", {kPerlKeywords}, {}});
    add({"sql", "mysql", "postgresql", "postgres", "psql", "sqlite", "plsql", "tsql"}, {"sql", {kSqlKeywords, kSqlTypes}, {}});
    add({"powershell", "ps1", "pwsh", "posh", "psm1"}, {"powershell", {kPowerShellKeywords, kPowerShellCmdlets, kPowerShellAliases}, {}});
    add({"bat", "batch", "cmd", "dosbatch", "winbatch"}, {"batch", {kBatchKeywords}, {}});
    add({"cmake"}, {"cmake", {kCmakeCommands, kCmakeParameters}, {}});
    add({"make", "makefile", "mk", "mf", "gnumake"}, {"makefile", {}, {}});
    add({"json", "jsonc", "json5", "geojson"}, {"json", {kJsonKeywords}, {{"lexer.json.allow.comments", "1"}}});
    add({"yaml", "yml"}, {"yaml", {kYamlKeywords}, {}});
    add({"toml"}, {"toml", {kTomlKeywords}, {}});
    add({"ini", "cfg", "conf", "properties", "dosini", "editorconfig", "gitconfig"}, {"props", {}, {}});
    add({"diff", "patch", "udiff"}, {"diff", {}, {}});
    add({"css"}, {"css", {kCssProperties}, {}});
    add({"scss"}, {"css", {kCssProperties}, {{"lexer.css.scss.language", "1"}}});
    add({"less"}, {"css", {kCssProperties}, {{"lexer.css.less.language", "1"}}});
    add({"html", "htm", "xhtml", "vue", "svelte"}, {"hypertext", {}, {}});
    add({"xml", "svg", "xaml", "plist", "xsd", "xsl", "rss", "atom"}, {"xml", {}, {}});
    add({"markdown", "md", "mkd"}, {"markdown", {}, {}});
    return m;
}

const std::map<std::string, Language>& languages() {
    static const std::map<std::string, Language> m = buildLanguages();
    return m;
}

const Language* findLanguage(const std::string& lang) {
    const auto& m = languages();
    auto it = m.find(lower(lang));
    return it == m.end() ? nullptr : &it->second;
}

} // namespace

bool highlightAvailable() {
#ifdef TYPESET_MD_HAS_LEXILLA
    return true;
#else
    return false;
#endif
}

bool highlightSupports(const std::string& lang) { return highlightAvailable() && findLanguage(lang) != nullptr; }

// ------------------------------------------------------------------------------
// 見た目（Pygments の default スタイル）
// ------------------------------------------------------------------------------

namespace {

TokenAppearance ap(uint32_t rgb, bool bold = false, bool italic = false) {
    TokenAppearance a;
    a.hasColor = true;
    a.color = Color{static_cast<uint8_t>(rgb >> 16), static_cast<uint8_t>(rgb >> 8), static_cast<uint8_t>(rgb), 255};
    a.bold = bold;
    a.italic = italic;
    return a;
}

} // namespace

bool highlightStyleSupported(const std::string& style) { return style.empty() || lower(style) == "default"; }

TokenAppearance tokenAppearance(TokenClass cls, const std::string& /*style*/) {
    switch (cls) {
    case TokenClass::Text: return {};
    case TokenClass::Comment: return ap(0x3D7B7B, false, true);
    case TokenClass::Preproc: return ap(0x9C6500);
    case TokenClass::Keyword: return ap(0x008000, true);
    case TokenClass::KeywordType: return ap(0xB00040);
    case TokenClass::Builtin: return ap(0x008000);
    case TokenClass::Function: return ap(0x0000FF);
    case TokenClass::Class: return ap(0x0000FF, true);
    case TokenClass::Decorator: return ap(0xAA22FF);
    case TokenClass::String: return ap(0xBA2121);
    case TokenClass::StringEscape: return ap(0xAA5D1F, true);
    case TokenClass::StringInterp: return ap(0xA45A77, true);
    case TokenClass::Regex: return ap(0xA45A77);
    case TokenClass::Symbol: return ap(0x19177C);
    case TokenClass::Number: return ap(0x666666);
    case TokenClass::Operator: return ap(0x666666);
    case TokenClass::OperatorWord: return ap(0xAA22FF, true);
    case TokenClass::Tag: return ap(0x008000, true);
    case TokenClass::Attribute: return ap(0x687822);
    case TokenClass::Variable: return ap(0x19177C);
    case TokenClass::Constant: return ap(0x880000);
    case TokenClass::Entity: return ap(0x717171, true);
    case TokenClass::Label: return ap(0x767600);
    case TokenClass::Heading: return ap(0x000080, true);
    case TokenClass::Subheading: return ap(0x800080, true);
    case TokenClass::Inserted: return ap(0x008400);
    case TokenClass::Deleted: return ap(0xA00000);
    case TokenClass::Strong: { TokenAppearance a; a.bold = true; return a; }
    case TokenClass::Emph: { TokenAppearance a; a.italic = true; return a; }
    }
    return {};
}

#ifdef TYPESET_MD_HAS_LEXILLA

// ------------------------------------------------------------------------------
// スタイル番号 → 種類
// ------------------------------------------------------------------------------

namespace {

using TC = TokenClass;

struct StyleRule {
    int style;
    TokenClass cls;
};

/// 字句解析器ごとの表（タグより優先）。タグを持たない字句解析器はここに全部書く
const std::map<std::string, std::vector<StyleRule>>& styleTables() {
    static const std::map<std::string, std::vector<StyleRule>> m = {
        {"cpp",
         {{SCE_C_WORD2, TC::KeywordType}, {SCE_C_GLOBALCLASS, TC::Class}, {SCE_C_PREPROCESSOR, TC::Preproc},
          {SCE_C_PREPROCESSORCOMMENT, TC::Comment}, {SCE_C_PREPROCESSORCOMMENTDOC, TC::Comment},
          {SCE_C_ESCAPESEQUENCE, TC::StringEscape}, {SCE_C_REGEX, TC::Regex}, {SCE_C_USERLITERAL, TC::Number},
          {SCE_C_UUID, TC::Number}, {SCE_C_STRINGEOL, TC::String}}},
        {"python",
         {{SCE_P_CLASSNAME, TC::Class}, {SCE_P_DEFNAME, TC::Function}, {SCE_P_WORD2, TC::Builtin},
          {SCE_P_DECORATOR, TC::Decorator}, {SCE_P_STRINGEOL, TC::String}, {SCE_P_ATTRIBUTE, TC::Text}}},
        {"rust",
         {{SCE_RUST_WORD2, TC::KeywordType}, {SCE_RUST_WORD3, TC::Keyword}, {SCE_RUST_MACRO, TC::Function},
          {SCE_RUST_LIFETIME, TC::Label}, {SCE_RUST_LEXERROR, TC::Text}}},
        {"bash",
         {{SCE_SH_SCALAR, TC::Variable}, {SCE_SH_PARAM, TC::Variable}, {SCE_SH_BACKTICKS, TC::StringInterp},
          {SCE_SH_HERE_DELIM, TC::String}, {SCE_SH_HERE_Q, TC::String}, {SCE_SH_ERROR, TC::Text}}},
        {"lua",
         {{SCE_LUA_WORD2, TC::Builtin}, {SCE_LUA_WORD3, TC::Builtin}, {SCE_LUA_WORD4, TC::Builtin},
          {SCE_LUA_LABEL, TC::Label}, {SCE_LUA_LITERALSTRING, TC::String}}},
        {"ruby",
         {{SCE_RB_CLASSNAME, TC::Class}, {SCE_RB_DEFNAME, TC::Function}, {SCE_RB_SYMBOL, TC::Symbol},
          {SCE_RB_INSTANCE_VAR, TC::Variable}, {SCE_RB_CLASS_VAR, TC::Variable}, {SCE_RB_GLOBAL, TC::Variable},
          {SCE_RB_MODULE_NAME, TC::Class}, {SCE_RB_REGEX, TC::Regex}, {SCE_RB_POD, TC::Comment},
          {SCE_RB_ERROR, TC::Text}}},
        {"perl",
         {{SCE_PL_SCALAR, TC::Variable}, {SCE_PL_ARRAY, TC::Variable}, {SCE_PL_HASH, TC::Variable},
          {SCE_PL_POD, TC::Comment}, {SCE_PL_REGEX, TC::Regex}, {SCE_PL_ERROR, TC::Text}}},
        {"makefile",
         {{SCE_MAKE_TARGET, TC::Function}, {SCE_MAKE_PREPROCESSOR, TC::Preproc}, {SCE_MAKE_IDENTIFIER, TC::Variable},
          {SCE_MAKE_IDEOL, TC::Text}}},
        {"hypertext",
         {{SCE_H_TAG, TC::Tag}, {SCE_H_TAGUNKNOWN, TC::Tag}, {SCE_H_TAGEND, TC::Tag},
          {SCE_H_ATTRIBUTE, TC::Attribute}, {SCE_H_ATTRIBUTEUNKNOWN, TC::Attribute}, {SCE_H_DOUBLESTRING, TC::String},
          {SCE_H_SINGLESTRING, TC::String}, {SCE_H_COMMENT, TC::Comment}, {SCE_H_ENTITY, TC::Entity},
          {SCE_H_NUMBER, TC::Number}, {SCE_H_VALUE, TC::String}, {SCE_H_XMLSTART, TC::Preproc},
          {SCE_H_XMLEND, TC::Preproc}, {SCE_H_CDATA, TC::Text}, {SCE_H_SGML_DEFAULT, TC::Preproc},
          {SCE_H_SGML_COMMAND, TC::Preproc}, {SCE_HJ_COMMENT, TC::Comment}, {SCE_HJ_COMMENTLINE, TC::Comment},
          {SCE_HJ_COMMENTDOC, TC::Comment}, {SCE_HJ_NUMBER, TC::Number}, {SCE_HJ_KEYWORD, TC::Keyword},
          {SCE_HJ_DOUBLESTRING, TC::String}, {SCE_HJ_SINGLESTRING, TC::String}, {SCE_HJ_REGEX, TC::Regex},
          {SCE_HJ_TEMPLATELITERAL, TC::String}, {SCE_HJ_SYMBOLS, TC::Operator}}},
        {"json",
         {{SCE_JSON_NUMBER, TC::Number}, {SCE_JSON_STRING, TC::String}, {SCE_JSON_STRINGEOL, TC::String},
          {SCE_JSON_PROPERTYNAME, TC::Tag}, {SCE_JSON_ESCAPESEQUENCE, TC::StringEscape},
          {SCE_JSON_LINECOMMENT, TC::Comment}, {SCE_JSON_BLOCKCOMMENT, TC::Comment}, {SCE_JSON_URI, TC::String},
          {SCE_JSON_COMPACTIRI, TC::String}, {SCE_JSON_KEYWORD, TC::Keyword}, {SCE_JSON_LDKEYWORD, TC::Keyword}}},
        {"yaml",
         {{SCE_YAML_COMMENT, TC::Comment}, {SCE_YAML_IDENTIFIER, TC::Tag}, {SCE_YAML_KEYWORD, TC::Keyword},
          {SCE_YAML_NUMBER, TC::Number}, {SCE_YAML_REFERENCE, TC::Label}, {SCE_YAML_DOCUMENT, TC::Subheading},
          {SCE_YAML_TEXT, TC::String}, {SCE_YAML_OPERATOR, TC::Operator}}},
        {"toml",
         {{SCE_TOML_COMMENT, TC::Comment}, {SCE_TOML_KEYWORD, TC::Keyword}, {SCE_TOML_NUMBER, TC::Number},
          {SCE_TOML_TABLE, TC::Keyword}, {SCE_TOML_KEY, TC::Attribute}, {SCE_TOML_OPERATOR, TC::Operator},
          {SCE_TOML_STRING_SQ, TC::String}, {SCE_TOML_STRING_DQ, TC::String},
          {SCE_TOML_TRIPLE_STRING_SQ, TC::String}, {SCE_TOML_TRIPLE_STRING_DQ, TC::String},
          {SCE_TOML_ESCAPECHAR, TC::StringEscape}, {SCE_TOML_DATETIME, TC::Number}, {SCE_TOML_STRINGEOL, TC::String}}},
        {"props",
         {{SCE_PROPS_COMMENT, TC::Comment}, {SCE_PROPS_SECTION, TC::Keyword}, {SCE_PROPS_ASSIGNMENT, TC::Operator},
          {SCE_PROPS_DEFVAL, TC::Constant}, {SCE_PROPS_KEY, TC::Attribute}}},
        {"diff",
         {{SCE_DIFF_COMMENT, TC::Text}, {SCE_DIFF_COMMAND, TC::Heading}, {SCE_DIFF_HEADER, TC::Subheading},
          {SCE_DIFF_POSITION, TC::Subheading}, {SCE_DIFF_DELETED, TC::Deleted}, {SCE_DIFF_ADDED, TC::Inserted},
          {SCE_DIFF_CHANGED, TC::Constant}, {SCE_DIFF_PATCH_ADD, TC::Inserted}, {SCE_DIFF_PATCH_DELETE, TC::Deleted},
          {SCE_DIFF_REMOVED_PATCH_ADD, TC::Deleted}, {SCE_DIFF_REMOVED_PATCH_DELETE, TC::Deleted}}},
        {"css",
         {{SCE_CSS_TAG, TC::Tag}, {SCE_CSS_CLASS, TC::Class}, {SCE_CSS_ID, TC::Class},
          {SCE_CSS_PSEUDOCLASS, TC::Decorator}, {SCE_CSS_UNKNOWN_PSEUDOCLASS, TC::Decorator},
          {SCE_CSS_PSEUDOELEMENT, TC::Decorator}, {SCE_CSS_EXTENDED_PSEUDOCLASS, TC::Decorator},
          {SCE_CSS_EXTENDED_PSEUDOELEMENT, TC::Decorator}, {SCE_CSS_OPERATOR, TC::Operator},
          {SCE_CSS_IDENTIFIER, TC::Builtin}, {SCE_CSS_IDENTIFIER2, TC::Builtin}, {SCE_CSS_IDENTIFIER3, TC::Builtin},
          {SCE_CSS_UNKNOWN_IDENTIFIER, TC::Builtin}, {SCE_CSS_EXTENDED_IDENTIFIER, TC::Builtin},
          {SCE_CSS_COMMENT, TC::Comment}, {SCE_CSS_IMPORTANT, TC::Preproc}, {SCE_CSS_DIRECTIVE, TC::Keyword},
          {SCE_CSS_GROUP_RULE, TC::Keyword}, {SCE_CSS_DOUBLESTRING, TC::String}, {SCE_CSS_SINGLESTRING, TC::String},
          {SCE_CSS_ATTRIBUTE, TC::Attribute}, {SCE_CSS_VARIABLE, TC::Variable}}},
        {"powershell",
         {{SCE_POWERSHELL_COMMENT, TC::Comment}, {SCE_POWERSHELL_STRING, TC::String},
          {SCE_POWERSHELL_CHARACTER, TC::String}, {SCE_POWERSHELL_NUMBER, TC::Number},
          {SCE_POWERSHELL_VARIABLE, TC::Variable}, {SCE_POWERSHELL_OPERATOR, TC::Operator},
          {SCE_POWERSHELL_KEYWORD, TC::Keyword}, {SCE_POWERSHELL_CMDLET, TC::Builtin},
          {SCE_POWERSHELL_ALIAS, TC::Builtin}, {SCE_POWERSHELL_FUNCTION, TC::Function},
          {SCE_POWERSHELL_COMMENTSTREAM, TC::Comment}, {SCE_POWERSHELL_HERE_STRING, TC::String},
          {SCE_POWERSHELL_HERE_CHARACTER, TC::String}, {SCE_POWERSHELL_COMMENTDOCKEYWORD, TC::Comment}}},
        {"batch",
         {{SCE_BAT_COMMENT, TC::Comment}, {SCE_BAT_WORD, TC::Keyword}, {SCE_BAT_LABEL, TC::Label},
          {SCE_BAT_HIDE, TC::Operator}, {SCE_BAT_COMMAND, TC::Builtin}, {SCE_BAT_IDENTIFIER, TC::Variable},
          {SCE_BAT_OPERATOR, TC::Operator}}},
        {"cmake",
         {{SCE_CMAKE_COMMENT, TC::Comment}, {SCE_CMAKE_STRINGDQ, TC::String}, {SCE_CMAKE_STRINGLQ, TC::String},
          {SCE_CMAKE_STRINGRQ, TC::String}, {SCE_CMAKE_COMMANDS, TC::Builtin}, {SCE_CMAKE_PARAMETERS, TC::Constant},
          {SCE_CMAKE_VARIABLE, TC::Variable}, {SCE_CMAKE_USERDEFINED, TC::Function}, {SCE_CMAKE_WHILEDEF, TC::Keyword},
          {SCE_CMAKE_FOREACHDEF, TC::Keyword}, {SCE_CMAKE_IFDEFINEDEF, TC::Keyword}, {SCE_CMAKE_MACRODEF, TC::Keyword},
          {SCE_CMAKE_STRINGVAR, TC::StringInterp}, {SCE_CMAKE_NUMBER, TC::Number}}},
        {"sql",
         {{SCE_SQL_COMMENT, TC::Comment}, {SCE_SQL_COMMENTLINE, TC::Comment}, {SCE_SQL_COMMENTDOC, TC::Comment},
          {SCE_SQL_COMMENTLINEDOC, TC::Comment}, {SCE_SQL_COMMENTDOCKEYWORD, TC::Comment},
          {SCE_SQL_NUMBER, TC::Number}, {SCE_SQL_WORD, TC::Keyword}, {SCE_SQL_WORD2, TC::Builtin},
          {SCE_SQL_STRING, TC::String}, {SCE_SQL_CHARACTER, TC::String}, {SCE_SQL_OPERATOR, TC::Operator},
          {SCE_SQL_QUOTEDIDENTIFIER, TC::Variable}, {SCE_SQL_SQLPLUS, TC::Keyword}, {SCE_SQL_USER1, TC::Builtin},
          {SCE_SQL_USER2, TC::Builtin}, {SCE_SQL_USER3, TC::Builtin}, {SCE_SQL_USER4, TC::Builtin}}},
        {"markdown",
         {{SCE_MARKDOWN_STRONG1, TC::Strong}, {SCE_MARKDOWN_STRONG2, TC::Strong}, {SCE_MARKDOWN_EM1, TC::Emph},
          {SCE_MARKDOWN_EM2, TC::Emph}, {SCE_MARKDOWN_HEADER1, TC::Heading}, {SCE_MARKDOWN_HEADER2, TC::Heading},
          {SCE_MARKDOWN_HEADER3, TC::Subheading}, {SCE_MARKDOWN_HEADER4, TC::Subheading},
          {SCE_MARKDOWN_HEADER5, TC::Subheading}, {SCE_MARKDOWN_HEADER6, TC::Subheading},
          {SCE_MARKDOWN_ULIST_ITEM, TC::Keyword}, {SCE_MARKDOWN_OLIST_ITEM, TC::Keyword},
          {SCE_MARKDOWN_BLOCKQUOTE, TC::Comment}, {SCE_MARKDOWN_STRIKEOUT, TC::Deleted},
          {SCE_MARKDOWN_HRULE, TC::Operator}, {SCE_MARKDOWN_LINK, TC::Variable}, {SCE_MARKDOWN_CODE, TC::String},
          {SCE_MARKDOWN_CODE2, TC::String}, {SCE_MARKDOWN_CODEBK, TC::String}}},
    };
    return m;
}

/// lexical class のタグ（空白区切り）から種類を決める
TokenClass classFromTags(const char* tags) {
    if (!tags || !*tags) return TC::Text;
    const std::string t = std::string(" ") + tags + " ";
    auto has = [&](const char* w) { return t.find(std::string(" ") + w + " ") != std::string::npos; };
    if (has("comment")) return TC::Comment;
    if (has("regex")) return TC::Regex;
    if (has("escapesequence")) return TC::StringEscape;
    if (has("literal") && has("numeric")) return TC::Number;
    if (has("literal") && has("string")) return TC::String;
    if (has("literal")) return TC::Number;
    if (has("keyword")) return TC::Keyword;
    if (has("preprocessor")) return TC::Preproc;
    if (has("operator")) return TC::Operator;
    if (has("tag")) return TC::Tag;
    if (has("attribute")) return TC::Attribute;
    if (has("entity")) return TC::Entity;
    return TC::Text;
}

// ------------------------------------------------------------------------------
// Lexilla に渡す文書（読み取り専用のテキスト＋スタイルの置き場）
// ------------------------------------------------------------------------------

class Document final : public Scintilla::IDocument {
public:
    explicit Document(const std::string& text) : text_(text), styles_(text.size(), 0) {
        lineStarts_.push_back(0);
        for (size_t i = 0; i < text.size(); ++i)
            if (text[i] == '\n') lineStarts_.push_back(static_cast<Sci_Position>(i + 1));
        levels_.assign(lineStarts_.size() + 1, 0x400);
        lineStates_.assign(lineStarts_.size() + 1, 0);
    }

    const std::vector<char>& styles() const { return styles_; }

    int SCI_METHOD Version() const override { return Scintilla::dvRelease4; }
    void SCI_METHOD SetErrorStatus(int) override {}
    Sci_Position SCI_METHOD Length() const override { return static_cast<Sci_Position>(text_.size()); }
    void SCI_METHOD GetCharRange(char* buffer, Sci_Position position, Sci_Position length) const override {
        const Sci_Position n = Length();
        for (Sci_Position i = 0; i < length; ++i) {
            const Sci_Position p = position + i;
            buffer[i] = (p >= 0 && p < n) ? text_[static_cast<size_t>(p)] : '\0';
        }
    }
    char SCI_METHOD StyleAt(Sci_Position position) const override {
        return (position >= 0 && position < Length()) ? styles_[static_cast<size_t>(position)] : 0;
    }
    Sci_Position SCI_METHOD LineFromPosition(Sci_Position position) const override {
        if (position <= 0) return 0;
        auto it = std::upper_bound(lineStarts_.begin(), lineStarts_.end(), position);
        return static_cast<Sci_Position>(it - lineStarts_.begin()) - 1;
    }
    Sci_Position SCI_METHOD LineStart(Sci_Position line) const override {
        if (line <= 0) return 0;
        if (line >= static_cast<Sci_Position>(lineStarts_.size())) return Length();
        return lineStarts_[static_cast<size_t>(line)];
    }
    int SCI_METHOD GetLevel(Sci_Position line) const override { return at(levels_, line, 0x400); }
    int SCI_METHOD SetLevel(Sci_Position line, int level) override { return set(levels_, line, level); }
    int SCI_METHOD GetLineState(Sci_Position line) const override { return at(lineStates_, line, 0); }
    int SCI_METHOD SetLineState(Sci_Position line, int state) override { return set(lineStates_, line, state); }
    void SCI_METHOD StartStyling(Sci_Position position) override { cursor_ = position; }
    bool SCI_METHOD SetStyleFor(Sci_Position length, char style) override {
        for (Sci_Position i = 0; i < length; ++i, ++cursor_)
            if (cursor_ >= 0 && cursor_ < Length()) styles_[static_cast<size_t>(cursor_)] = style;
        return true;
    }
    bool SCI_METHOD SetStyles(Sci_Position length, const char* styles) override {
        for (Sci_Position i = 0; i < length; ++i, ++cursor_)
            if (cursor_ >= 0 && cursor_ < Length()) styles_[static_cast<size_t>(cursor_)] = styles[i];
        return true;
    }
    void SCI_METHOD DecorationSetCurrentIndicator(int) override {}
    void SCI_METHOD DecorationFillRange(Sci_Position, int, Sci_Position) override {}
    void SCI_METHOD ChangeLexerState(Sci_Position, Sci_Position) override {}
    int SCI_METHOD CodePage() const override { return 65001; }   // UTF-8
    bool SCI_METHOD IsDBCSLeadByte(char) const override { return false; }
    const char* SCI_METHOD BufferPointer() override { return text_.c_str(); }
    int SCI_METHOD GetLineIndentation(Sci_Position line) override {
        int indent = 0;
        for (Sci_Position p = LineStart(line); p < Length(); ++p) {
            const char c = text_[static_cast<size_t>(p)];
            if (c == ' ') ++indent;
            else if (c == '\t') indent = (indent / 8 + 1) * 8;
            else break;
        }
        return indent;
    }
    Sci_Position SCI_METHOD LineEnd(Sci_Position line) const override {
        if (line + 1 >= static_cast<Sci_Position>(lineStarts_.size())) return Length();
        Sci_Position e = lineStarts_[static_cast<size_t>(line + 1)] - 1;   // '\n'
        if (e > 0 && text_[static_cast<size_t>(e - 1)] == '\r') --e;
        return e;
    }
    Sci_Position SCI_METHOD GetRelativePosition(Sci_Position start, Sci_Position offset) const override {
        Sci_Position p = start;
        while (offset > 0) {
            if (p >= Length()) return -1;
            Sci_Position w = 1;
            GetCharacterAndWidth(p, &w);
            p += w;
            --offset;
        }
        while (offset < 0) {
            if (p <= 0) return -1;
            --p;
            while (p > 0 && (static_cast<unsigned char>(text_[static_cast<size_t>(p)]) & 0xC0) == 0x80) --p;
            ++offset;
        }
        return p;
    }
    int SCI_METHOD GetCharacterAndWidth(Sci_Position position, Sci_Position* width) const override {
        if (position < 0 || position >= Length()) {
            // 範囲外は Scintilla と同じく幅 1 の NUL（幅 0 を返すと StyleContext が末尾で進まなくなる）
            if (width) *width = 1;
            return 0;
        }
        const auto* s = reinterpret_cast<const unsigned char*>(text_.data());
        const size_t n = text_.size();
        const size_t i = static_cast<size_t>(position);
        const unsigned char c = s[i];
        int len = 1;
        int cp = c;
        if (c >= 0xF0 && c < 0xF8) { len = 4; cp = c & 0x07; }
        else if (c >= 0xE0) { len = 3; cp = c & 0x0F; }
        else if (c >= 0xC0) { len = 2; cp = c & 0x1F; }
        if (len > 1) {
            if (i + len > n) {
                len = 1;
                cp = c;
            } else {
                for (int k = 1; k < len; ++k) {
                    if ((s[i + k] & 0xC0) != 0x80) {
                        len = 1;
                        cp = c;
                        break;
                    }
                    cp = (cp << 6) | (s[i + k] & 0x3F);
                }
            }
        }
        if (width) *width = len;
        return cp;
    }

private:
    static int at(const std::vector<int>& v, Sci_Position line, int fallback) {
        return (line >= 0 && line < static_cast<Sci_Position>(v.size())) ? v[static_cast<size_t>(line)] : fallback;
    }
    static int set(std::vector<int>& v, Sci_Position line, int value) {
        if (line < 0) return 0;
        if (line >= static_cast<Sci_Position>(v.size())) v.resize(static_cast<size_t>(line) + 1, 0);
        v[static_cast<size_t>(line)] = value;
        return value;
    }

    const std::string& text_;
    std::vector<char> styles_;
    std::vector<Sci_Position> lineStarts_;
    std::vector<int> levels_;
    std::vector<int> lineStates_;
    Sci_Position cursor_ = 0;
};

struct LexerDeleter {
    void operator()(Scintilla::ILexer5* l) const {
        if (l) l->Release();
    }
};

} // namespace

bool highlightCode(const std::string& code, const std::string& lang, std::vector<HighlightSpan>& out) {
    out.clear();
    const Language* language = findLanguage(lang);
    if (!language) return false;
    std::unique_ptr<Scintilla::ILexer5, LexerDeleter> lexer(CreateLexer(language->lexer));
    if (!lexer) return false;
    if (std::strcmp(language->lexer, "cpp") == 0) lexer->PropertySet("lexer.cpp.escape.sequence", "1");
    for (const auto& [k, v] : language->properties) lexer->PropertySet(k, v);
    for (size_t i = 0; i < language->keywords.size(); ++i)
        lexer->WordListSet(static_cast<int>(i), language->keywords[i]);
    Document doc(code);
    if (!code.empty()) lexer->Lex(0, doc.Length(), 0, &doc);

    // スタイル番号 → 種類（表を優先し、無ければタグ）
    std::map<int, TokenClass> table;
    auto tit = styleTables().find(language->lexer);
    if (tit != styleTables().end())
        for (const StyleRule& r : tit->second) table[r.style] = r.cls;
    const int named = lexer->NamedStyles();
    std::map<int, TokenClass> cache;
    auto classOf = [&](int style) {
        auto c = cache.find(style);
        if (c != cache.end()) return c->second;
        TokenClass cls = TC::Text;
        auto it = table.find(style);
        if (it != table.end()) cls = it->second;
        else if (style < named) cls = classFromTags(lexer->TagsOfStyle(style));
        cache[style] = cls;
        return cls;
    };

    const std::vector<char>& st = doc.styles();
    size_t i = 0;
    while (i < code.size()) {
        const TokenClass cls = classOf(static_cast<unsigned char>(st[i]));
        size_t j = i + 1;
        while (j < code.size() && classOf(static_cast<unsigned char>(st[j])) == cls) ++j;
        if (!out.empty() && out.back().cls == cls) out.back().end = j;
        else out.push_back({i, j, cls});
        i = j;
    }
    // Python の語の演算子は Pygments では Operator.Word（キーワードとは別の色）
    if (std::strcmp(language->lexer, "python") == 0) {
        static const char* const words[] = {"and", "or", "not", "in", "is"};
        for (HighlightSpan& sp : out) {
            if (sp.cls != TC::Keyword) continue;
            const std::string w = code.substr(sp.begin, sp.end - sp.begin);
            for (const char* op : words)
                if (w == op) sp.cls = TC::OperatorWord;
        }
    }
    return true;
}

#else

bool highlightCode(const std::string&, const std::string&, std::vector<HighlightSpan>& out) {
    out.clear();
    return false;
}

#endif

} // namespace typeset::md
