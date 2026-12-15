#ifndef TYPESET_TOOLS_MD_YAML_HPP
#define TYPESET_TOOLS_MD_YAML_HPP

#include <string>
#include <utility>
#include <vector>

/**
 * md_yaml — front matter 用の小さな YAML（の部分集合）と、その値
 *
 * 対応: ブロックの mapping / sequence（字下げで入れ子）、flow の [a, b] と {k: v}、
 * 引用符（'..' / ".."）、真偽・数・null、`|` と `>` のブロックスカラー、行末の `# コメント`。
 * アンカー・タグ・複数文書は扱わない（PyYAML の safe_load で読める設定ファイルの範囲を想定）。
 */
namespace typeset::md {

struct Value {
    enum class Type { Null, Bool, Number, String, List, Map };
    Type type = Type::Null;
    bool boolean = false;
    double number = 0.0;
    std::string string;                                 ///< String（Number / Bool も元の文字列を持つ）
    std::vector<Value> list;
    std::vector<std::pair<std::string, Value>> map;     ///< 書いた順

    static Value makeString(std::string s) { Value v; v.type = Type::String; v.string = std::move(s); return v; }
    static Value makeNumber(double d) { Value v; v.type = Type::Number; v.number = d; v.string = std::to_string(d); return v; }
    static Value makeBool(bool b) { Value v; v.type = Type::Bool; v.boolean = b; v.string = b ? "true" : "false"; return v; }
    static Value makeList() { Value v; v.type = Type::List; return v; }
    static Value makeMap() { Value v; v.type = Type::Map; return v; }

    bool isNull() const { return type == Type::Null; }
    bool isMap() const { return type == Type::Map; }
    bool isList() const { return type == Type::List; }
    bool isString() const { return type == Type::String; }
    bool isNumber() const { return type == Type::Number; }
    bool isBool() const { return type == Type::Bool; }

    /// mapping のキー（無ければ nullptr）
    const Value* get(const std::string& key) const;
    /// mapping にキーを足す／置き換える
    void set(const std::string& key, Value v);
    bool has(const std::string& key) const { return get(key) != nullptr; }

    /// 文字列として（数・真偽は元の表記。null は空）
    std::string asString() const;
    double asNumber(double fallback = 0.0) const;
    bool asBool(bool fallback = false) const;
    /// 文字列 1 つなら 1 要素、列ならそれぞれの文字列
    std::vector<std::string> asStringList() const;
};

/// YAML（部分集合）を読む。読めない行は飛ばし、errors に理由を足す
Value parseYaml(const std::string& text, std::vector<std::string>* errors = nullptr);

/// `key: value` 1 つの値の文字列（CLI の上書き指定用）を Value に（数・真偽・flow の [..] / {..} を解釈）
Value parseYamlScalar(const std::string& text);

} // namespace typeset::md

#endif // TYPESET_TOOLS_MD_YAML_HPP
