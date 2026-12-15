/**
 * mermaid_pie.cpp — pie（円グラフ）の解析・配置・描画
 *
 *   pie showData
 *       title 題
 *       "ラベル" : 42.5
 *
 * 扇は値の大きい順に 12 時から時計回り（d3.pie の既定と同じ）。百分率は扇の中（半径の 0.75 倍）、凡例は右。
 */

#include <cmath>
#include <cstdio>
#include <numeric>

#include "mermaid_diagrams.hpp"
#include "mermaid_draw.hpp"
#include "mermaid_text.hpp"
#include "typeset/text/utf.hpp"

namespace typeset::handlers::mermaid {

namespace {

constexpr float kPi = 3.14159265358979f;

std::u16string formatNumber(double v) {
    char buf[64];
    std::snprintf(buf, sizeof(buf), "%.6g", v);
    return text::utf8ToUtf16(buf);
}

} // namespace

bool parsePie(const std::u16string& src, PieChart& out, std::string& error) {
    out = PieChart{};
    bool header = false;
    const std::vector<std::u16string> lines = splitRawLines(src);
    for (size_t ln = 0; ln < lines.size(); ++ln) {
        std::u16string line = trim(lines[ln]);
        if (line.empty() || line.compare(0, 2, u"%%") == 0) continue;
        if (!header) {
            if (firstWord(line) != u"pie") {
                error = lineError(ln, "pie expected");
                return false;
            }
            header = true;
            line = restAfterWord(line);
            if (startsWithNoCase(line, 0, u"showdata")) {
                out.showData = true;
                line = restAfterWord(line);
            }
            if (line.empty()) continue;
        }
        const std::u16string w = firstWord(line);
        if (w == u"title") {
            out.title = cleanLabel(restAfterWord(line));
            continue;
        }
        if (w == u"showdata") {
            out.showData = true;
            continue;
        }
        if (w.compare(0, 3, u"acc") == 0) continue;
        // "label" : value
        if (line[0] != u'"') {
            error = lineError(ln, "\"label\" : value expected");
            return false;
        }
        const size_t q = line.find(u'"', 1);
        const size_t colon = q == std::u16string::npos ? q : line.find(u':', q);
        if (colon == std::u16string::npos) {
            error = lineError(ln, "\"label\" : value expected");
            return false;
        }
        PieSlice s;
        s.label = decodeEntities(line.substr(1, q - 1));
        const std::string num = text::utf16ToUtf8(trim(line.substr(colon + 1)));
        try {
            size_t used = 0;
            s.value = std::stod(num, &used);
            if (used != num.size()) throw 0;
        } catch (...) {
            error = lineError(ln, "number expected");
            return false;
        }
        if (s.value < 0.0) {
            error = lineError(ln, "negative value");
            return false;
        }
        out.slices.push_back(s);
    }
    if (!header) {
        error = "empty diagram";
        return false;
    }
    return true;
}

PieLayout layoutPie(const PieChart& pie, const MeasureFn& measure, float fs) {
    PieLayout L;
    const float m = fs * 0.6f;
    const float r = fs * 6.5f;
    float y = m;
    if (!pie.title.empty()) {
        const Size ts = measure(pie.title);
        L.titleBox = Rect{0, y, ts.w, ts.h};
        y += ts.h + fs * 0.8f;
    }
    L.radius = r;
    L.center = Point{m + r, y + r};

    const double total = std::accumulate(pie.slices.begin(), pie.slices.end(), 0.0,
                                         [](double a, const PieSlice& s) { return a + s.value; });
    std::vector<int> order(pie.slices.size());
    std::iota(order.begin(), order.end(), 0);
    std::stable_sort(order.begin(), order.end(),
                     [&](int a, int b) { return pie.slices[a].value > pie.slices[b].value; });
    float a = 0.0f;
    for (int k : order) {
        PieLayout::Slice s;
        s.color = k;
        const double frac = total > 0.0 ? pie.slices[k].value / total : 0.0;
        s.a0 = a;
        s.a1 = a + static_cast<float>(frac * 2.0 * kPi);
        a = s.a1;
        const float mid = (s.a0 + s.a1) * 0.5f;
        s.labelPos = Point{L.center.x + std::sin(mid) * r * 0.75f, L.center.y - std::cos(mid) * r * 0.75f};
        s.percent = formatNumber(std::round(frac * 100.0)) + u"%";
        s.showLabel = frac >= 0.03;
        L.slices.push_back(s);
    }

    // 凡例（右。円の中心の高さにそろえる）
    const float sw = fs * 0.9f;
    const float rowH = std::max(sw, fs * 1.25f) + fs * 0.35f;
    const float lx = L.center.x + r + fs * 2.0f;
    float ly = L.center.y - rowH * static_cast<float>(pie.slices.size()) * 0.5f;
    float right = L.center.x + r + m;
    for (const PieSlice& s : pie.slices) {
        std::u16string text = s.label;
        if (pie.showData) text += u" [" + formatNumber(s.value) + u"]";
        const Size ts = measure(text);
        const float cy = ly + rowH * 0.5f;
        L.swatches.push_back(Rect{lx, cy - sw * 0.5f, sw, sw});
        L.legendText.push_back(Rect{lx + sw + fs * 0.5f, cy - ts.h * 0.5f, ts.w, ts.h});
        L.legend.push_back(text);
        right = std::max(right, lx + sw + fs * 0.5f + ts.w + m);
        ly += rowH;
    }
    float bottom = L.center.y + r + m;
    if (!L.legendText.empty()) bottom = std::max(bottom, L.legendText.back().bottom() + m);
    float width = right;
    if (!pie.title.empty()) {
        width = std::max(width, L.titleBox.w + 2 * m);
        L.titleBox.x = (width - L.titleBox.w) * 0.5f;
    }
    // 凡例が円より上にはみ出すときは全体を下げる
    const float top = L.legendText.empty() ? m : std::min(m, L.swatches.front().y - m);
    if (top < m) {
        const float dy = m - top;
        L.center.y += dy;
        for (auto& s : L.slices) s.labelPos.y += dy;
        for (auto& s : L.swatches) s.y += dy;
        for (auto& t : L.legendText) t.y += dy;
        bottom += dy;
    }
    L.size = Size{width, bottom};
    return L;
}

namespace {

/// 12 時から時計回りの角 a の円周上の点
Point onCircle(Point c, float r, float a) { return Point{c.x + std::sin(a) * r, c.y - std::cos(a) * r}; }

/// 中心から a0 → a1 の扇（90° ごとに 3 次ベジェ）
Path wedge(Point c, float r, float a0, float a1) {
    Path p;
    const bool full = a1 - a0 >= 2.0f * kPi - 1e-4f;
    if (!full) p.moveTo(c.x, c.y);
    const Point s = onCircle(c, r, a0);
    if (full) p.moveTo(s.x, s.y);
    else p.lineTo(s.x, s.y);
    const int n = std::max(1, static_cast<int>(std::ceil((a1 - a0) / (kPi * 0.5f) - 1e-4f)));
    const float d = (a1 - a0) / static_cast<float>(n);
    const float k = 4.0f / 3.0f * std::tan(d / 4.0f) * r;
    for (int i = 0; i < n; ++i) {
        const float t0 = a0 + d * static_cast<float>(i), t1 = t0 + d;
        const Point p0 = onCircle(c, r, t0), p1 = onCircle(c, r, t1);
        // 接線（時計回り）: (cos, sin)
        p.cubicTo(p0.x + std::cos(t0) * k, p0.y + std::sin(t0) * k, p1.x - std::cos(t1) * k, p1.y - std::sin(t1) * k,
                  p1.x, p1.y);
    }
    p.close();
    return p;
}

} // namespace

obj::ObjectResult renderPie(Canvas& cv, const PieChart& pie, const Theme& th) {
    const float fs = cv.fontSize();
    const PieLayout L = layoutPie(pie, [&](const std::u16string& s) { return cv.measure(s); }, fs);
    const float lw = std::max(0.5f, fs * 0.08f);
    auto color = [&](int k) { return th.palette[static_cast<size_t>(k) % th.palette.size()]; };
    if (!pie.title.empty())
        cv.text(pie.title, Point{L.titleBox.x + L.titleBox.w * 0.5f, L.titleBox.y + L.titleBox.h * 0.5f}, th.text,
                true);
    for (const PieLayout::Slice& s : L.slices) {
        if (s.a1 - s.a0 <= 1e-6f) continue;
        cv.fillStroke(wedge(L.center, L.radius, s.a0, s.a1), color(s.color), th.edge, lw);
    }
    Path ring;
    ring.addEllipse(Rect{L.center.x - L.radius, L.center.y - L.radius, 2 * L.radius, 2 * L.radius});
    cv.fillStroke(ring, std::nullopt, th.edge, lw * 1.5f);
    for (const PieLayout::Slice& s : L.slices)
        if (s.showLabel) cv.text(s.percent, s.labelPos, th.text);
    for (size_t k = 0; k < L.swatches.size(); ++k) {
        Path sw;
        sw.addRect(L.swatches[k]);
        cv.fillStroke(sw, color(static_cast<int>(k)), th.edge, lw * 0.5f);
        const Rect& t = L.legendText[k];
        cv.text(L.legend[k], Point{t.x + t.w * 0.5f, t.y + t.h * 0.5f}, th.text);
    }
    return obj::makeResult(L.size, 0.0f, std::move(cv.items));
}

} // namespace typeset::handlers::mermaid
