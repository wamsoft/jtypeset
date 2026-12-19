#include "typeset/view/document_text.hpp"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace typeset::view {

namespace {

using page::BlockResult;
using page::ContinuousDocument;
using page::PlacedParagraph;

bool selectable(const PlacedParagraph& pp) {
    return pp.role == PlacedParagraph::Role::Body || pp.role == PlacedParagraph::Role::Footnote;
}

size_t paraStart(const PlacedParagraph& pp) { return pp.frag.charStart; }
size_t paraEnd(const PlacedParagraph& pp) { return pp.frag.charEnd; }

bool vertical(const ContinuousDocument& doc) { return isVertical(doc.writingMode); }

/// ブロックの局所座標の矩形 → 文書座標（横組みは y に top を足し、縦組みは x から top を引く）
Rect toDocument(const ContinuousDocument& doc, Rect r, double top) {
    if (vertical(doc)) r.x = static_cast<Pt>(r.x - top);
    else r.y = static_cast<Pt>(r.y + top);
    return r;
}

/// 文書座標の点 → ブロックの局所座標
Point toLocal(const ContinuousDocument& doc, Point p, double top) {
    if (vertical(doc)) return Point{static_cast<Pt>(p.x + top), p.y};
    return Point{p.x, static_cast<Pt>(p.y - top)};
}

Rect unite(const Rect& a, const Rect& b) {
    if (a.w <= 0.0f && a.h <= 0.0f) return b;
    const Pt x0 = std::min(a.x, b.x), y0 = std::min(a.y, b.y);
    const Pt x1 = std::max(a.right(), b.right()), y1 = std::max(a.bottom(), b.bottom());
    return Rect{x0, y0, x1 - x0, y1 - y0};
}

/// 段落が占める範囲（局所座標）。行送りの箱（中心線の前後 pitch/2）と文字の箱を合わせたもの
Rect paragraphBounds(const PlacedParagraph& pp) {
    const inl::ParagraphFragment& f = pp.frag;
    Rect r{};
    for (size_t li = 0; li < f.lines.size(); ++li) {
        const Point lo = inl::lineOriginOf(f, pp.writingMode, pp.origin, li);
        const Pt half = f.linePitch * 0.5f;
        const Pt extent = f.linePitch + f.lines[li].extraBefore + f.lines[li].extraAfter;
        // 縦組み（右から左）は行送りの前（extraBefore）が右
        Rect line = isVertical(pp.writingMode)
                        ? Rect{lo.x - half - f.lines[li].extraAfter, lo.y, extent, std::max(f.lines[li].length, 1.0f)}
                        : Rect{lo.x, lo.y - half - f.lines[li].extraBefore, std::max(f.lines[li].length, 1.0f), extent};
        r = unite(r, line);
        for (const Rect& c : inl::rectsFor(f, pp.writingMode, pp.origin, f.lines[li].charStart, f.lines[li].charEnd))
            r = unite(r, c);
    }
    return r;
}

double distance(const Rect& r, Point p) {
    const double dx = p.x < r.x ? r.x - p.x : (p.x > r.right() ? p.x - r.right() : 0.0);
    const double dy = p.y < r.y ? r.y - p.y : (p.y > r.bottom() ? p.y - r.bottom() : 0.0);
    return std::hypot(dx, dy);
}

/// hitTest の結果をキャレットの位置に（文字の後半なら次の文字の前）
size_t caretOf(const PlacedParagraph& pp, const inl::HitResult& h) {
    if (!h.after || !h.inside) return h.charIndex;
    const std::vector<inl::CharBox> boxes = inl::charBoxes(pp.frag, pp.writingMode, h.lineIndex);
    for (size_t i = 0; i < boxes.size(); ++i) {
        if (boxes[i].charIndex != h.charIndex) continue;
        // 同じクラスタの箱（合字など）を飛ばして次の文字
        for (size_t j = i + 1; j < boxes.size(); ++j)
            if (boxes[j].charIndex > h.charIndex) return boxes[j].charIndex;
        return pp.frag.lines[h.lineIndex].charEnd;
    }
    return h.charIndex;
}

/// ブロックの中で点に最も近い段落の位置（選択できる段落が無ければ nullopt）
std::optional<TextPos> hitInBlock(const ContinuousDocument& doc, size_t bi, Point p) {
    const BlockResult& b = doc.blocks[bi];
    const Point q = toLocal(doc, p, b.top);
    // 1) 行送りの箱に入っている段落のうち、横に最も近いもの
    std::optional<TextPos> best;
    double bestDist = std::numeric_limits<double>::max();
    for (size_t i = 0; i < b.paragraphs.size(); ++i) {
        const PlacedParagraph& pp = b.paragraphs[i];
        if (!selectable(pp) || pp.frag.lines.empty()) continue;
        const auto h = inl::hitTest(pp.frag, pp.writingMode, pp.origin, q);
        if (!h) continue;
        const double d = distance(paragraphBounds(pp), q);
        if (d < bestDist) {
            bestDist = d;
            best = TextPos{bi, i, caretOf(pp, *h)};
        }
    }
    if (best) return best;
    // 2) 段落の外: 最も近い段落の、範囲の中へ寄せた点
    size_t bestPara = static_cast<size_t>(-1);
    Rect bestRect{};
    for (size_t i = 0; i < b.paragraphs.size(); ++i) {
        const PlacedParagraph& pp = b.paragraphs[i];
        if (!selectable(pp) || pp.frag.lines.empty()) continue;
        const Rect r = paragraphBounds(pp);
        const double d = distance(r, q);
        if (d < bestDist) {
            bestDist = d;
            bestPara = i;
            bestRect = r;
        }
    }
    if (bestPara == static_cast<size_t>(-1)) return std::nullopt;
    const PlacedParagraph& pp = b.paragraphs[bestPara];
    const Pt eps = 0.01f;
    if (vertical(doc)) {
        // 段落より右なら先頭、左なら末尾（縦組み）
        if (q.x >= bestRect.right()) return TextPos{bi, bestPara, paraStart(pp)};
        if (q.x < bestRect.x) return TextPos{bi, bestPara, paraEnd(pp)};
        const Point c{q.x, std::clamp(q.y, bestRect.y + eps, bestRect.bottom() - eps)};
        if (const auto h = inl::hitTest(pp.frag, pp.writingMode, pp.origin, c)) return TextPos{bi, bestPara, caretOf(pp, *h)};
        return TextPos{bi, bestPara, q.y < bestRect.y ? paraStart(pp) : paraEnd(pp)};
    }
    // 段落より上なら先頭、下なら末尾（横組み）
    if (q.y < bestRect.y) return TextPos{bi, bestPara, paraStart(pp)};
    if (q.y >= bestRect.bottom()) return TextPos{bi, bestPara, paraEnd(pp)};
    const Point c{std::clamp(q.x, bestRect.x + eps, bestRect.right() - eps), q.y};
    if (const auto h = inl::hitTest(pp.frag, pp.writingMode, pp.origin, c)) return TextPos{bi, bestPara, caretOf(pp, *h)};
    return TextPos{bi, bestPara, q.x < bestRect.x ? paraStart(pp) : paraEnd(pp)};
}

/// 選択できる段落を文書の順にたどる（from から to まで。両端を含む）
template <class F>
void forEachParagraph(const ContinuousDocument& doc, size_t fromBlock, size_t toBlock, F&& f) {
    for (size_t bi = fromBlock; bi <= toBlock && bi < doc.blocks.size(); ++bi) {
        const BlockResult& b = doc.blocks[bi];
        for (size_t i = 0; i < b.paragraphs.size(); ++i) {
            if (selectable(b.paragraphs[i])) f(bi, i, b.paragraphs[i]);
        }
    }
}

/// 選択範囲 [a, b)（a ≤ b）の段落 (bi, i) の部分 [s, e)。範囲の外の段落なら false
bool rangeIn(const TextPos& a, const TextPos& b, size_t bi, size_t i, const PlacedParagraph& pp, size_t& s,
             size_t& e) {
    const auto key = [](size_t blk, size_t para) { return std::make_pair(blk, para); };
    const auto k = key(bi, i);
    if (k < key(a.block, a.para) || key(b.block, b.para) < k) return false;
    s = k == key(a.block, a.para) ? a.ch : paraStart(pp);
    e = k == key(b.block, b.para) ? b.ch : paraEnd(pp);
    s = std::clamp(s, paraStart(pp), paraEnd(pp));
    e = std::clamp(e, s, paraEnd(pp));
    return true;
}

char16_t foldCase(char16_t c) {
    if (c >= u'A' && c <= u'Z') return static_cast<char16_t>(c - u'A' + u'a');
    if (c >= 0xFF21 && c <= 0xFF3A) return static_cast<char16_t>(c - 0xFF21 + 0xFF41);
    return c;
}

/// 段落の行 li の中心線の行送り方向の位置（局所座標。縦組みは右端からの距離 = −x）
double lineY(const PlacedParagraph& pp, size_t li) {
    const Point o = inl::lineOriginOf(pp.frag, pp.writingMode, pp.origin, li);
    return isVertical(pp.writingMode) ? -o.x : o.y;
}

} // namespace

size_t blockAt(const ContinuousDocument& doc, double y) {
    if (doc.blocks.empty()) return 0;
    const auto it = std::upper_bound(doc.blocks.begin(), doc.blocks.end(), y,
                                     [](double v, const BlockResult& b) { return v < b.top; });
    if (it == doc.blocks.begin()) return 0;
    return static_cast<size_t>(it - doc.blocks.begin()) - 1;
}

double positionOf(const ContinuousDocument& doc, Point p) { return vertical(doc) ? -p.x : p.y; }

std::optional<TextPos> hitText(const ContinuousDocument& doc, Point p) {
    if (doc.blocks.empty()) return std::nullopt;
    const size_t bi = blockAt(doc, positionOf(doc, p));
    if (auto r = hitInBlock(doc, bi, p)) return r;
    // 段落の無いブロック（図・罫）: 後ろのブロックの先頭、無ければ前のブロックの末尾
    for (size_t j = bi + 1; j < doc.blocks.size(); ++j) {
        const BlockResult& b = doc.blocks[j];
        for (size_t i = 0; i < b.paragraphs.size(); ++i)
            if (selectable(b.paragraphs[i])) return TextPos{j, i, paraStart(b.paragraphs[i])};
    }
    for (size_t j = bi; j-- > 0;) {
        const BlockResult& b = doc.blocks[j];
        for (size_t i = b.paragraphs.size(); i-- > 0;)
            if (selectable(b.paragraphs[i])) return TextPos{j, i, paraEnd(b.paragraphs[i])};
    }
    return std::nullopt;
}

void selectionRects(const ContinuousDocument& doc, TextPos a, TextPos b, double y0, double y1,
                    std::vector<Rect>& out) {
    out.clear();
    if (b < a) std::swap(a, b);
    if (a == b || doc.blocks.empty()) return;
    const size_t from = std::max(a.block, blockAt(doc, y0));
    const size_t to = std::min(b.block, blockAt(doc, y1));
    if (from > to) return;
    forEachParagraph(doc, from, to, [&](size_t bi, size_t i, const PlacedParagraph& pp) {
        size_t s = 0, e = 0;
        if (!rangeIn(a, b, bi, i, pp, s, e) || s >= e) return;
        for (const Rect& r : inl::rectsFor(pp.frag, pp.writingMode, pp.origin, s, e))
            out.push_back(toDocument(doc, r, doc.blocks[bi].top));
    });
}

std::u16string selectedText(const ContinuousDocument& doc, TextPos a, TextPos b) {
    if (b < a) std::swap(a, b);
    std::u16string out;
    if (a == b || doc.blocks.empty()) return out;
    bool first = true;
    size_t prevBlock = 0;
    int prevRow = -1, prevCol = -1;
    forEachParagraph(doc, a.block, b.block, [&](size_t bi, size_t i, const PlacedParagraph& pp) {
        size_t s = 0, e = 0;
        if (!rangeIn(a, b, bi, i, pp, s, e)) return;
        if (!first) {
            const bool sameTable = bi == prevBlock && pp.row >= 0 && prevRow >= 0;
            if (sameTable && pp.row == prevRow) out += (pp.col == prevCol) ? u' ' : u'\t';
            else out += u'\n';
        }
        first = false;
        prevBlock = bi;
        prevRow = pp.row;
        prevCol = pp.col;
        if (pp.frag.text && e > s) {
            std::u16string t = pp.frag.text->substr(s, e - s);
            // 行内オブジェクト（U+FFFC）は落とし、表のセルの中のタブ・改行は空白に
            t.erase(std::remove(t.begin(), t.end(), u'￼'), t.end());
            if (pp.row >= 0) std::replace_if(t.begin(), t.end(), [](char16_t c) { return c == u'\t' || c == u'\n'; }, u' ');
            out += t;
        }
    });
    return out;
}

TextPos documentStart(const ContinuousDocument& doc) {
    TextPos r;
    bool found = false;
    forEachParagraph(doc, 0, doc.blocks.empty() ? 0 : doc.blocks.size() - 1,
                     [&](size_t bi, size_t i, const PlacedParagraph& pp) {
                         if (!found) r = TextPos{bi, i, paraStart(pp)};
                         found = true;
                     });
    return r;
}

TextPos documentEnd(const ContinuousDocument& doc) {
    TextPos r;
    forEachParagraph(doc, 0, doc.blocks.empty() ? 0 : doc.blocks.size() - 1,
                     [&](size_t bi, size_t i, const PlacedParagraph& pp) { r = TextPos{bi, i, paraEnd(pp)}; });
    return r;
}

std::vector<LinkHit> linksIn(const ContinuousDocument& doc, size_t bi) {
    std::vector<LinkHit> out;
    if (bi >= doc.blocks.size()) return out;
    const BlockResult& b = doc.blocks[bi];
    for (const PlacedParagraph& pp : b.paragraphs) {
        for (const inl::LinkSpan& l : pp.frag.links) {
            const size_t s = std::max(l.start, pp.frag.charStart), e = std::min(l.end, pp.frag.charEnd);
            if (s >= e) continue;
            LinkHit h;
            h.href = l.href;
            for (const Rect& r : inl::rectsFor(pp.frag, pp.writingMode, pp.origin, s, e))
                h.rects.push_back(toDocument(doc, r, b.top));
            if (!h.rects.empty()) out.push_back(std::move(h));
        }
    }
    return out;
}

std::optional<LinkHit> linkAt(const ContinuousDocument& doc, Point p) {
    if (doc.blocks.empty()) return std::nullopt;
    const size_t bi = blockAt(doc, positionOf(doc, p));
    for (LinkHit& h : linksIn(doc, bi)) {
        for (const Rect& r : h.rects)
            if (p.x >= r.x && p.x < r.right() && p.y >= r.y && p.y < r.bottom()) return std::move(h);
    }
    return std::nullopt;
}

std::optional<double> anchorPosition(const ContinuousDocument& doc, const std::string& name) {
    const std::string key = !name.empty() && name[0] == '#' ? name.substr(1) : name;
    for (const BlockResult& b : doc.blocks)
        for (const page::Anchor& a : b.anchors)
            if (a.name == key) return b.top + a.pos;
    return std::nullopt;
}

std::vector<TextRange> findText(const ContinuousDocument& doc, const std::u16string& query, bool ignoreCase) {
    std::vector<TextRange> out;
    if (query.empty() || doc.blocks.empty()) return out;
    std::u16string q = query;
    if (ignoreCase) std::transform(q.begin(), q.end(), q.begin(), foldCase);
    std::u16string hay;
    forEachParagraph(doc, 0, doc.blocks.size() - 1, [&](size_t bi, size_t i, const PlacedParagraph& pp) {
        if (!pp.frag.text) return;
        const size_t s = paraStart(pp), e = std::min(paraEnd(pp), pp.frag.text->size());
        if (e <= s || e - s < q.size()) return;
        hay.assign(pp.frag.text->begin() + static_cast<ptrdiff_t>(s), pp.frag.text->begin() + static_cast<ptrdiff_t>(e));
        if (ignoreCase) std::transform(hay.begin(), hay.end(), hay.begin(), foldCase);
        for (size_t at = hay.find(q); at != std::u16string::npos; at = hay.find(q, at + q.size()))
            out.push_back(TextRange{TextPos{bi, i, s + at}, TextPos{bi, i, s + at + q.size()}});
    });
    return out;
}

ScrollAnchor scrollAnchorAt(const ContinuousDocument& doc, double y) {
    ScrollAnchor a;
    if (doc.blocks.empty()) return a;
    for (size_t bi = blockAt(doc, y); bi < doc.blocks.size(); ++bi) {
        const BlockResult& b = doc.blocks[bi];
        // y より下で最初の行（段落の順は描いた順なので、全段落を見て最も上のものを取る）
        double bestY = std::numeric_limits<double>::max();
        for (size_t i = 0; i < b.paragraphs.size(); ++i) {
            const PlacedParagraph& pp = b.paragraphs[i];
            if (pp.role == PlacedParagraph::Role::Running) continue;
            for (size_t li = 0; li < pp.frag.lines.size(); ++li) {
                const double ly = b.top + lineY(pp, li);
                if (ly < y || ly >= bestY) continue;
                bestY = ly;
                a.valid = true;
                a.kind = b.kind;
                a.blockIndex = b.blockIndex;
                a.para = i;
                a.ch = pp.frag.lines[li].charStart;
                a.offset = ly - y;
            }
        }
        if (a.valid) return a;
        if (b.paragraphs.empty() && b.height > 0.0f && y < b.top + b.height) {
            // 段落の無いブロック（図など）の中
            a.valid = true;
            a.kind = b.kind;
            a.blockIndex = b.blockIndex;
            a.ratio = std::clamp((y - b.top) / b.height, 0.0, 1.0);
            return a;
        }
    }
    return a;
}

std::optional<double> resolveScrollAnchor(const ContinuousDocument& doc, const ScrollAnchor& a) {
    if (!a.valid) return std::nullopt;
    for (const BlockResult& b : doc.blocks) {
        if (b.kind != a.kind || b.blockIndex != a.blockIndex) continue;
        if (a.para == static_cast<size_t>(-1) || a.para >= b.paragraphs.size()) {
            return b.top + a.ratio * b.height;
        }
        const PlacedParagraph& pp = b.paragraphs[a.para];
        if (pp.frag.lines.empty()) return b.top;
        size_t li = pp.frag.lines.size() - 1;
        for (size_t j = 0; j < pp.frag.lines.size(); ++j) {
            if (a.ch < pp.frag.lines[j].charEnd) {
                li = j;
                break;
            }
        }
        return b.top + lineY(pp, li) - a.offset;
    }
    return std::nullopt;
}

} // namespace typeset::view
