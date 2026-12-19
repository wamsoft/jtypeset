#ifndef TYPESET_PAGE_FLOW_LAYOUTER_HPP
#define TYPESET_PAGE_FLOW_LAYOUTER_HPP

#include <map>
#include <string>
#include <vector>

#include "typeset/block/block.hpp"
#include "typeset/obj/object.hpp"
#include "typeset/font/font_set.hpp"
#include "typeset/page/page.hpp"

/**
 * page/flow_layouter — Flow をページ列へ流し込む
 *
 *  - ページ → 段（Region）の順に埋める。段落は段に入るだけ組み、残りは次の段へ続きから
 *  - orphans / widows、keepWithNext（見出し）、breakBefore（改段・改ページ）、
 *    spaceBefore / spaceAfter、段抜き（spanColumns）、ラベル付き段落、罫線
 *  - 柱・ノンブルはページ確定後に `{page}` 等を置換して組む
 *
 * 制限（Phase 2）: 段抜きブロックは段に内容があるとページを改める（段の途中での
 * 段抜き＝段のバランス取りは後回し）。SectionBlock の段数変更も次のページから効く。
 */
namespace typeset::page {

struct FlowLayoutOptions {
    /// `{title}` 等の置換フィールド（`{page}` `{pages}` は自動。本文中の `{ref:ラベル}` `{page:ラベル}` `{fig}` `{table}` も置換する）
    std::map<std::u16string, std::u16string> fields;
    /// 版面・段の枠を薄く描く（デバッグ用）
    bool drawGuides = false;
    /// 最終ページ（段組）の段の高さを揃える
    bool balanceLastPage = true;
    /// 見出し番号の後ろに付ける区切り
    std::u16string headingNumberSeparator = u" ";
    /// 図番号・表番号の書式（`{n}` が番号）
    std::u16string figureFormat = u"図 {n}";
    std::u16string tableFormat = u"表 {n}";
    /// 式番号の書式
    std::u16string equationFormat = u"({n})";
    /// 脚注: 本文中の記号と注の頭の書式（`{n}` が番号。文書を通して連番）
    std::u16string footnoteMarkerFormat = u"{n}";
    std::u16string footnoteLabelFormat = u"{n} ";
    /// 脚注の番号をページごとに 1 から振り直す（false なら文書を通して連番）
    bool footnotePerPage = false;
    /// 脚注: 本文との間（罫の上）、罫の長さ（行長に対する比）と太さ、罫と注の間
    Pt footnoteGap = 6.0f;
    float footnoteRuleLength = 0.3f;
    Pt footnoteRuleThickness = 0.4f;
    Pt footnoteRuleGap = 3.0f;
    /// 外部オブジェクト（数式など）のハンドラ。null なら ObjectBlock / 行内オブジェクトは代替テキストになる
    obj::ObjectRegistry* objects = nullptr;
};

/// 連続モードの脚注の置き方
enum class NotePlacement {
    End,        ///< 文書の最後にまとめる（文末注）
    Section,    ///< ContinuousOptions::sectionLevel 以下の見出しの直前（節の終わり）にその節の注をまとめる
    None,       ///< 本文に置かない（本文中の番号だけ。注はポップアップ等で見せる）
};

/// 連続モード（layoutContinuous）の設定
struct ContinuousOptions {
    NotePlacement notes = NotePlacement::End;
    int sectionLevel = 1;
    /// 改ページ・改段の代わりに入れるアキ
    Pt breakSpace = 24.0f;
    /// 注のブロックの前のアキ（この後に罫と FlowLayoutOptions::footnoteRuleGap）
    Pt notesSpace = 18.0f;

    /**
     * 範囲だけ組む（見えている所から組み直す。ビューワー化検討.md §7.4）: Flow のブロック [firstBlock, endBlock)。
     * firstBlock > 0 なら resumeFrom（同じ Flow を前に組んだ結果。幅は違ってよい）のそのブロックの再開点
     * （BlockResult::resume。採番の状態）から組む。再開点が無ければ先頭から組んで範囲の分だけ返す。
     * 範囲を組むときは注のブロックを作らない。top は resumeFrom のそのブロックの top から（無ければ 0 から）
     */
    size_t firstBlock = 0;
    size_t endBlock = static_cast<size_t>(-1);
    const struct ContinuousDocument* resumeFrom = nullptr;
};

/// 連続モードでブロックを組み始める時点の採番の状態（中身は flow_layouter.cpp。範囲の組み直しの再開点）
struct ContinuousResume;

/// 文書内リンクの行き先（連続モード）。名前は BlockStyle::label / anchors、見出しの通し番号 "heading:N"（目次の項目が
/// リンクする。0 始まり）、脚注の "fn:N"（注）と "fnref:N"（本文の記号）
struct Anchor {
    std::string name;
    Pt pos = 0.0f;              ///< ブロックの局所座標での行送り方向の位置
};

/**
 * 連続モードで組んだブロック 1 つ。dl と paragraphs はブロックの局所座標（行送り方向の始端が 0）。
 *  - 横組み: y = 0 がブロックの上端で y ∈ [0, height]。x はページ座標のまま（左の余白を含む）。dl.page = {文書の幅, height}
 *  - 縦組み（右から左）: x = 0 がブロックの右端で x ∈ [−height, 0]。y はページ座標のまま（上の余白を含む）。
 *    dl.page = {height, 文書の高さ}
 * 文書座標へは、横組みは y に top を足し、縦組みは x から top を引く（文書座標の x は右端が 0 で、左へ負に伸びる）
 */
struct BlockResult {
    enum class Kind : uint8_t {
        Block,      ///< Flow のブロック（blockIndex）
        Notes,      ///< 注のブロック（文末注・節末注。blockIndex は直後に来るブロック。文書の最後なら blocks.size()）
    };
    Kind kind = Kind::Block;
    size_t blockIndex = 0;
    double top = 0.0;           ///< 文書での行送り方向の始端からの位置（spaceBefore の始まり。縦組みは右端からの距離）
    Pt height = 0.0f;           ///< spaceBefore / spaceAfter を含めた占有量
    dl::DisplayList dl;
    std::vector<PlacedParagraph> paragraphs;
    std::vector<Anchor> anchors;
    /// このブロックを組み始める時点の採番の状態（Kind::Block だけ。ContinuousOptions::resumeFrom で使う）
    std::shared_ptr<const ContinuousResume> resume;
};

/// 連続モードの見出し（目次用。文書の順）。行き先は Anchor の "heading:N"（N はこの並びの添字）
struct ContinuousHeading {
    std::u16string title;       ///< 番号込み（目次の項目と同じ）
    int level = 1;
    size_t blockIndex = 0;      ///< Flow のブロック
};

/// 連続モードの結果。ブロックは top の昇順に並び、隙間なく続く（次の top = top + height）
struct ContinuousDocument {
    /// 横組みは {文書の幅, 文書の高さ（float に丸めたもの）}、縦組みは {文書の幅（行送り方向の長さ）, 文書の高さ}
    Size pageSize;
    double height = 0.0;        ///< 行送り方向の文書の長さ（始端と終端の余白を含む。縦組みなら横幅）
    WritingMode writingMode = WritingMode::HorizontalTb;
    std::vector<BlockResult> blocks;
    /// 文書の全部の見出し（範囲だけ組んだときも全部。組む前の採番の走査で決める）
    std::vector<ContinuousHeading> headings;
};

class FlowLayouter {
public:
    explicit FlowLayouter(font::FontSet& fonts) : fonts_(fonts) {}

    /// シェイピングのキャッシュを使う（幅を変えて組み直すときに使い回す。nullptr で使わない）
    void setShapeCache(std::shared_ptr<inl::ShapeCache> cache) { shapeCache_ = std::move(cache); }
    const std::shared_ptr<inl::ShapeCache>& shapeCache() const { return shapeCache_; }

    std::vector<Page> layout(const block::Flow& flow, const PageSequence& seq,
                             const FlowLayoutOptions& opts = {});

    /**
     * 連続モード: ページに分けず、master の幅（左右の余白を含む）で文書全体を 1 本に組み、最上位のブロックごとに
     * 切って返す（ビューワー用）。上下の余白は文書の始めと終わりに付く。
     *
     *  - 1 パス。見出し・図・表・式の番号と `{ref:}`・目次は組む前の採番の走査で決める（前方参照も解ける）
     *  - 改ページ・改段は ContinuousOptions::breakSpace のアキ。段数の変更（SectionBlock）・柱・ノンブルは無視
     *  - 目次はページ番号を書かない。`{page:}` は空。索引（IndexBlock）は置かない
     *  - 脚注は ContinuousOptions::notes の置き方（番号は文書を通した連番）
     *  - 縦組みは右から左（VerticalRl）で組む。ブロックは右から左へ並び、行の長さは master の高さから上下の余白を
     *    引いたもの。VerticalLr は横組みで組む
     */
    ContinuousDocument layoutContinuous(const block::Flow& flow, const PageMaster& master,
                                        const FlowLayoutOptions& opts = {},
                                        const ContinuousOptions& copts = {});

private:
    font::FontSet& fonts_;
    std::shared_ptr<inl::ShapeCache> shapeCache_;
};

} // namespace typeset::page

#endif // TYPESET_PAGE_FLOW_LAYOUTER_HPP
