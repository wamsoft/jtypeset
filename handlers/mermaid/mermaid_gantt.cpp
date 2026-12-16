/**
 * mermaid_gantt.cpp — gantt の解析（日付の解決）・配置・描画
 *
 *   gantt
 *       title 計画
 *       dateFormat YYYY-MM-DD
 *       axisFormat %m/%d
 *       excludes weekends
 *       section 設計
 *       要件定義 :done, a1, 2026-01-05, 5d
 *       設計     :active, a2, after a1, 1w
 *       section 実装
 *       実装     :crit, 2026-01-19, 2026-01-30
 *       リリース :milestone, after a2, 0d
 *
 * タスクの書き方は mermaid と同じ（タグ done / active / crit / milestone の後に、項目が 1 つなら期間、
 * 2 つなら開始と終了（期間）、3 つなら id・開始・終了）。開始は日付か `after id …`、終了は日付・期間・`until id`。
 * 時間軸の目盛りの間隔は範囲から選び、axisFormat（strftime 風）で書く。
 */

#include <algorithm>
#include <cmath>
#include <cstdio>

#include "mermaid_diagrams.hpp"
#include "mermaid_draw.hpp"
#include "mermaid_text.hpp"
#include "typeset/text/utf.hpp"

namespace typeset::handlers::mermaid {

namespace {

long long daysFromCivil(long long y, unsigned m, unsigned d) {
    y -= m <= 2;
    const long long era = (y >= 0 ? y : y - 399) / 400;
    const unsigned yoe = static_cast<unsigned>(y - era * 400);
    const unsigned doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    const unsigned doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    return era * 146097 + static_cast<long long>(doe) - 719468;
}

void civilFromDays(long long z, int& y, int& m, int& d) {
    z += 719468;
    const long long era = (z >= 0 ? z : z - 146096) / 146097;
    const unsigned doe = static_cast<unsigned>(z - era * 146097);
    const unsigned yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    const unsigned doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    const unsigned mp = (5 * doy + 2) / 153;
    d = static_cast<int>(doy - (153 * mp + 2) / 5 + 1);
    m = static_cast<int>(mp < 10 ? mp + 3 : mp - 9);
    y = static_cast<int>(static_cast<long long>(yoe) + era * 400 + (m <= 2));
}

/// 0 = 日曜
/// 図の範囲（日）の上限。これより長い期間や範囲は受け付けない（目盛りを並べるのが終わらなくなる。
/// stod は inf・nan・1e300 も読むので、有限で常識的な大きさかを見る）
constexpr double kMaxSpanDays = 365.25 * 1000.0;

bool saneDays(double d) { return std::isfinite(d) && std::fabs(d) <= kMaxSpanDays * 100.0; }

int weekday(double days) {
    const long long z = static_cast<long long>(std::floor(days));
    return static_cast<int>(((z + 4) % 7 + 7) % 7);
}

/// dateFormat（YYYY YY MM M DD D HH H mm m ss s、X = Unix 秒、x = Unix ミリ秒）で日付を読む
bool parseDateWith(const std::u16string& text, const std::u16string& fmt, double& out) {
    const std::u16string t = trim(text);
    if (fmt == u"X" || fmt == u"x") {
        try {
            const double v = std::stod(text::utf16ToUtf8(t));
            out = (fmt == u"X" ? v : v / 1000.0) / 86400.0;
            return saneDays(out);
        } catch (...) {
            return false;
        }
    }
    int y = 1970, mo = 1, d = 1, h = 0, mi = 0, s = 0;
    size_t i = 0, f = 0;
    auto digits = [&](int minN, int maxN, int& v) {
        int n = 0;
        v = 0;
        while (n < maxN && i < t.size() && t[i] >= u'0' && t[i] <= u'9') {
            v = v * 10 + (t[i] - u'0');
            ++i;
            ++n;
        }
        return n >= minN;
    };
    while (f < fmt.size()) {
        auto tok = [&](const char16_t* w) { return fmt.compare(f, std::char_traits<char16_t>::length(w), w) == 0; };
        if (tok(u"YYYY")) { if (!digits(4, 4, y)) return false; f += 4; }
        else if (tok(u"YY")) { if (!digits(2, 2, y)) return false; y += 2000; f += 2; }
        else if (tok(u"MM")) { if (!digits(2, 2, mo)) return false; f += 2; }
        else if (tok(u"M")) { if (!digits(1, 2, mo)) return false; f += 1; }
        else if (tok(u"DD")) { if (!digits(2, 2, d)) return false; f += 2; }
        else if (tok(u"D")) { if (!digits(1, 2, d)) return false; f += 1; }
        else if (tok(u"HH")) { if (!digits(2, 2, h)) return false; f += 2; }
        else if (tok(u"H")) { if (!digits(1, 2, h)) return false; f += 1; }
        else if (tok(u"mm")) { if (!digits(2, 2, mi)) return false; f += 2; }
        else if (tok(u"m")) { if (!digits(1, 2, mi)) return false; f += 1; }
        else if (tok(u"ss")) { if (!digits(2, 2, s)) return false; f += 2; }
        else if (tok(u"s")) { if (!digits(1, 2, s)) return false; f += 1; }
        else {
            if (i >= t.size() || t[i] != fmt[f]) return false;
            ++i;
            ++f;
        }
    }
    if (i != t.size() || mo < 1 || mo > 12 || d < 1 || d > 31) return false;
    out = static_cast<double>(daysFromCivil(y, static_cast<unsigned>(mo), static_cast<unsigned>(d))) +
          (h * 3600.0 + mi * 60.0 + s) / 86400.0;
    return true;
}

bool parseDate(const std::u16string& text, const std::u16string& fmt, double& out) {
    return parseDateWith(text, fmt, out) || parseDateWith(text, u"YYYY-MM-DD", out) ||
           parseDateWith(text, u"YYYY-MM-DD HH:mm", out) || parseDateWith(text, u"YYYY-MM-DDTHH:mm:ss", out);
}

/// 期間（3d / 1.5h / 2w / 30m / 10s / 500ms）。日数で返し、unitDays に日単位以上かを返す
bool parseDuration(const std::u16string& text, double& days, bool& dayUnit) {
    const std::string s = text::utf16ToUtf8(trim(text));
    size_t used = 0;
    double v = 0.0;
    try {
        v = std::stod(s, &used);
    } catch (...) {
        return false;
    }
    std::string unit = s.substr(used);
    while (!unit.empty() && unit[0] == ' ') unit.erase(0, 1);
    dayUnit = false;
    if (unit == "ms") days = v / 86400000.0;
    else if (unit == "s") days = v / 86400.0;
    else if (unit == "m" || unit == "min") days = v / 1440.0;
    else if (unit == "h") days = v / 24.0;
    else if (unit == "d") { days = v; dayUnit = true; }
    else if (unit == "w") { days = v * 7.0; dayUnit = true; }
    else return false;
    return std::isfinite(days) && std::fabs(days) <= kMaxSpanDays;
}

struct RawTask {
    std::vector<std::u16string> items;  // タグを除いた項目
    size_t line = 0;
};

} // namespace

std::u16string formatGanttDate(double days, const std::u16string& fmt) {
    static const char* months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    static const char* wdays[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    const long long z = static_cast<long long>(std::floor(days + 1e-9));
    int y, m, d;
    civilFromDays(z, y, m, d);
    const double frac = days - static_cast<double>(z);
    const int secs = static_cast<int>(std::lround(frac * 86400.0));
    const int hh = secs / 3600, mi = secs / 60 % 60, ss = secs % 60;
    std::string out;
    char buf[32];
    const std::string f = text::utf16ToUtf8(fmt);
    for (size_t i = 0; i < f.size(); ++i) {
        if (f[i] != '%' || i + 1 == f.size()) {
            out.push_back(f[i]);
            continue;
        }
        const char c = f[++i];
        switch (c) {
        case 'Y': std::snprintf(buf, sizeof(buf), "%04d", y); break;
        case 'y': std::snprintf(buf, sizeof(buf), "%02d", y % 100); break;
        case 'm': std::snprintf(buf, sizeof(buf), "%02d", m); break;
        case 'd': std::snprintf(buf, sizeof(buf), "%02d", d); break;
        case 'e': std::snprintf(buf, sizeof(buf), "%d", d); break;
        case 'H': std::snprintf(buf, sizeof(buf), "%02d", hh); break;
        case 'M': std::snprintf(buf, sizeof(buf), "%02d", mi); break;
        case 'S': std::snprintf(buf, sizeof(buf), "%02d", ss); break;
        case 'b': std::snprintf(buf, sizeof(buf), "%s", months[m - 1]); break;
        case 'a': std::snprintf(buf, sizeof(buf), "%s", wdays[weekday(days)]); break;
        case 'j':
            std::snprintf(buf, sizeof(buf), "%03lld", z - daysFromCivil(y, 1, 1) + 1);
            break;
        case '%': std::snprintf(buf, sizeof(buf), "%%"); break;
        default: std::snprintf(buf, sizeof(buf), "%%%c", c); break;
        }
        out += buf;
    }
    return text::utf8ToUtf16(out);
}

bool parseGantt(const std::u16string& src, GanttChart& out, std::string& error) {
    out = GanttChart{};
    std::u16string dateFormat = u"YYYY-MM-DD";
    bool excludesWeekends = false, inclusiveEnd = false, header = false;
    std::vector<RawTask> raws;
    int section = -1;
    const std::vector<std::u16string> lines = splitRawLines(src);
    for (size_t ln = 0; ln < lines.size(); ++ln) {
        const std::u16string s = trim(lines[ln]);
        if (s.empty() || s.compare(0, 2, u"%%") == 0) continue;
        const std::u16string w = firstWord(s);
        if (!header) {
            if (w != u"gantt") {
                error = lineError(ln, "gantt expected");
                return false;
            }
            header = true;
            continue;
        }
        if (w == u"title") { out.title = cleanLabel(restAfterWord(s)); continue; }
        if (w == u"dateformat") { dateFormat = restAfterWord(s); continue; }
        if (w == u"axisformat") { out.axisFormat = restAfterWord(s); continue; }
        if (w == u"excludes") {
            std::u16string r = restAfterWord(s);
            for (char16_t& c : r) c = lower(c);
            if (r.find(u"weekend") != std::u16string::npos) excludesWeekends = true;
            continue;
        }
        if (w == u"inclusiveenddates") { inclusiveEnd = true; continue; }
        if (w == u"section") {
            out.sections.push_back(cleanLabel(restAfterWord(s)));
            section = static_cast<int>(out.sections.size()) - 1;
            continue;
        }
        if (w == u"todaymarker" || w == u"includes" || w == u"weekday" || w == u"tickinterval" ||
            w == u"displaymode" || w == u"topaxis" || w == u"click" || w.compare(0, 3, u"acc") == 0)
            continue;
        // タスク: 名前 : メタデータ
        const size_t colon = s.find(u':');
        if (colon == std::u16string::npos) {
            error = lineError(ln, "task 'name : metadata' expected");
            return false;
        }
        GanttTask t;
        t.name = decodeEntities(trim(s.substr(0, colon)));
        t.section = section;
        RawTask raw;
        raw.line = ln;
        for (const std::u16string& item : splitComma(s.substr(colon + 1))) {
            std::u16string lw = item;
            for (char16_t& c : lw) c = lower(c);
            if (raw.items.empty() && lw == u"done") t.done = true;
            else if (raw.items.empty() && lw == u"active") t.active = true;
            else if (raw.items.empty() && lw == u"crit") t.crit = true;
            else if (raw.items.empty() && lw == u"milestone") t.milestone = true;
            else raw.items.push_back(item);
        }
        if (raw.items.empty() || raw.items.size() > 3) {
            error = lineError(ln, "task needs 1 to 3 items after the tags");
            return false;
        }
        if (raw.items.size() == 3) {
            t.id = raw.items[0];
            raw.items.erase(raw.items.begin());
        }
        out.tasks.push_back(t);
        raws.push_back(raw);
    }
    if (!header) {
        error = "empty diagram";
        return false;
    }
    // 日付を解決する（after / until は後ろのタスクを指してもよいので、決まるまで繰り返す）
    const size_t n = out.tasks.size();
    std::vector<bool> startOk(n, false), endOk(n, false);
    auto findId = [&](const std::u16string& id) -> int {
        for (size_t k = 0; k < n; ++k)
            if (out.tasks[k].id == id) return static_cast<int>(k);
        return -1;
    };
    auto addDuration = [&](double start, double dur, bool dayUnit) {
        if (!excludesWeekends || !dayUnit) return start + dur;
        double t = start, left = dur;
        int guard = 0;
        while (left > 1e-9 && guard++ < 100000) {
            const int wd = weekday(t);
            if (wd == 0 || wd == 6) {
                t = std::floor(t) + 1.0;
                continue;
            }
            const double step = std::min(left, std::floor(t) + 1.0 - t);
            t += step;
            left -= step;
        }
        return t;
    };
    for (int pass = 0; pass < static_cast<int>(n) + 2; ++pass) {
        bool progress = false;
        for (size_t k = 0; k < n; ++k) {
            GanttTask& t = out.tasks[k];
            const RawTask& r = raws[k];
            if (!startOk[k]) {
                if (r.items.size() == 1) {
                    // 開始は前のタスクの終了（最初のタスクなら今日ではなく 0 日目）
                    if (k == 0) { t.start = 0.0; startOk[k] = true; }
                    else if (endOk[k - 1]) { t.start = out.tasks[k - 1].end; startOk[k] = true; }
                } else {
                    const std::u16string& st = r.items[0];
                    if (startsWithNoCase(st, 0, u"after ")) {
                        double latest = -1e300;
                        bool ok = true;
                        for (const std::u16string& id : splitComma(std::u16string(st.substr(6)))) {
                            // after a b（空白区切り）も受ける
                            std::u16string rest = id;
                            while (!rest.empty()) {
                                const std::u16string one = firstWordRaw(rest);
                                rest = restAfterWord(rest);
                                const int j = findId(one);
                                if (j < 0) {
                                    error = lineError(r.line, "unknown task id '" + text::utf16ToUtf8(one) + "'");
                                    return false;
                                }
                                if (!endOk[j]) ok = false;
                                else latest = std::max(latest, out.tasks[j].end);
                            }
                        }
                        if (ok) { t.start = latest; startOk[k] = true; }
                    } else {
                        if (!parseDate(st, dateFormat, t.start)) {
                            error = lineError(r.line, "bad date '" + text::utf16ToUtf8(st) + "'");
                            return false;
                        }
                        startOk[k] = true;
                    }
                }
                if (startOk[k]) progress = true;
            }
            if (startOk[k] && !endOk[k]) {
                const std::u16string& en = r.items.back();
                double dur = 0.0;
                bool dayUnit = false;
                if (startsWithNoCase(en, 0, u"until ")) {
                    const int j = findId(trim(en.substr(6)));
                    if (j < 0) {
                        error = lineError(r.line, "unknown task id in until");
                        return false;
                    }
                    if (startOk[j]) { t.end = out.tasks[j].start; endOk[k] = true; }
                } else if (parseDuration(en, dur, dayUnit)) {
                    t.end = addDuration(t.start, dur, dayUnit);
                    endOk[k] = true;
                } else if (parseDate(en, dateFormat, t.end)) {
                    if (inclusiveEnd) t.end += 1.0;
                    endOk[k] = true;
                } else {
                    error = lineError(r.line, "bad end '" + text::utf16ToUtf8(en) + "'");
                    return false;
                }
                if (endOk[k]) progress = true;
            }
        }
        if (!progress) break;
    }
    for (size_t k = 0; k < n; ++k)
        if (!startOk[k] || !endOk[k]) {
            error = lineError(raws[k].line, "cannot resolve task dates (circular after / until?)");
            return false;
        }
    // 図全体の範囲（期間の積み重ねや after で長くなる）
    double lo = 0.0, hi = 0.0;
    for (size_t k = 0; k < n; ++k) {
        const GanttTask& t = out.tasks[k];
        if (!saneDays(t.start) || !saneDays(t.end)) {
            error = lineError(raws[k].line, "date out of range");
            return false;
        }
        lo = k == 0 ? std::min(t.start, t.end) : std::min({lo, t.start, t.end});
        hi = k == 0 ? std::max(t.start, t.end) : std::max({hi, t.start, t.end});
    }
    if (hi - lo > kMaxSpanDays) {
        error = "gantt: the chart spans more than 1000 years";
        return false;
    }
    // 1 項目のタスクだけで日付が無いときの 0 日目は、最初の日付つきのタスクに合わせる…ことはせず、そのまま
    return true;
}

GanttLayout layoutGantt(const GanttChart& g, const MeasureFn& measure, float fs) {
    GanttLayout L;
    const float m = fs * 0.6f;
    float y = m;
    if (!g.title.empty()) {
        const Size ts = measure(g.title);
        L.titleBox = Rect{0, y, ts.w, ts.h};
        y += ts.h + fs * 0.8f;
    }
    float labelW = 0.0f;
    for (const auto& s : g.sections) labelW = std::max(labelW, measure(s).w);
    const float left = m + (labelW > 0.0f ? labelW + fs * 1.2f : 0.0f);
    const float W = fs * 42.0f;
    const float rowH = fs * 2.0f, barH = fs * 1.4f;
    const size_t n = g.tasks.size();
    L.chart = Rect{left, y, W, rowH * static_cast<float>(std::max<size_t>(n, 1))};

    double t0 = 1e300, t1 = -1e300;
    for (const GanttTask& t : g.tasks) {
        t0 = std::min(t0, t.start);
        t1 = std::max(t1, std::max(t.start, t.end));
    }
    if (n == 0) { t0 = 0.0; t1 = 1.0; }
    if (t1 - t0 < 1e-9) t1 = t0 + 1.0;
    L.t0 = t0;
    L.t1 = t1;
    auto xOf = [&](double t) { return left + static_cast<float>((t - t0) / (t1 - t0)) * W; };

    float right = left + W;
    for (size_t k = 0; k < n; ++k) {
        const GanttTask& t = g.tasks[k];
        const float ry = y + rowH * static_cast<float>(k);
        const float by = ry + (rowH - barH) * 0.5f;
        Rect bar;
        if (t.milestone) bar = Rect{xOf(t.start) - barH * 0.5f, by, barH, barH};
        else bar = Rect{xOf(t.start), by, std::max(xOf(t.end) - xOf(t.start), fs * 0.15f), barH};
        L.bars.push_back(bar);
        const Size ts = measure(t.name);
        const bool inside = !t.milestone && ts.w + fs * 0.8f <= bar.w;
        Rect tr;
        if (inside) tr = Rect{bar.x + (bar.w - ts.w) * 0.5f, by + (barH - ts.h) * 0.5f, ts.w, ts.h};
        else if (bar.right() + fs * 0.4f + ts.w <= left + W || bar.x - fs * 0.4f - ts.w < left)
            tr = Rect{bar.right() + fs * 0.4f, by + (barH - ts.h) * 0.5f, ts.w, ts.h};
        else tr = Rect{bar.x - fs * 0.4f - ts.w, by + (barH - ts.h) * 0.5f, ts.w, ts.h};
        L.taskText.push_back(tr);
        L.textInside.push_back(inside);
        right = std::max(right, tr.right());
    }
    // 区分の帯（続いた行をまとめる）
    for (size_t k = 0; k < n;) {
        size_t e = k;
        while (e < n && g.tasks[e].section == g.tasks[k].section) ++e;
        const int sec = g.tasks[k].section;
        if (sec >= 0) {
            const Rect band{m, y + rowH * static_cast<float>(k), 0.0f, rowH * static_cast<float>(e - k)};
            L.sectionBands.push_back(band);
            const Size ts = measure(g.sections[sec]);
            L.sectionText.push_back(Rect{m + fs * 0.5f, band.y + (band.h - ts.h) * 0.5f, ts.w, ts.h});
        }
        k = e;
    }
    // 目盛り: 範囲に合わせて間隔を選ぶ
    const float labelSample = measure(formatGanttDate(t0, g.axisFormat)).w + fs * 1.2f;
    const int maxTicks = std::max(2, static_cast<int>(W / labelSample));
    static const double steps[] = {1.0 / 24, 3.0 / 24, 6.0 / 24, 12.0 / 24, 1, 2, 7, 14, 30.4375, 91.3125, 182.625, 365.25};
    double step = steps[sizeof(steps) / sizeof(steps[0]) - 1];
    for (double st : steps)
        if ((t1 - t0) / st <= maxTicks) { step = st; break; }
    std::vector<double> ticks;
    if (step >= 28.0) {
        // 月の初め（3・6・12 か月ごとはそれに合わせる）
        const int months = step < 60 ? 1 : step < 120 ? 3 : step < 200 ? 6 : 12;
        int yy, mm, dd;
        civilFromDays(static_cast<long long>(std::floor(t0)), yy, mm, dd);
        int idx = yy * 12 + (mm - 1);
        idx = (idx + months - 1) / months * months;
        if (dd > 1 && idx == yy * 12 + (mm - 1)) idx += months;
        for (;; idx += months) {
            const double t = static_cast<double>(daysFromCivil(idx / 12, static_cast<unsigned>(idx % 12 + 1), 1));
            if (t > t1 + 1e-9) break;
            if (t >= t0 - 1e-9) ticks.push_back(t);
        }
    } else if (step >= 7.0) {
        // 日曜始まりの週（d3 の timeWeek と同じ）
        double t = std::floor(t0);
        while (weekday(t) != 0) t += 1.0;
        if (t - 7.0 >= t0 - 1e-9) t -= 7.0;
        for (; t <= t1 + 1e-9; t += step) ticks.push_back(t);
    } else {
        double t = std::ceil(t0 / step - 1e-9) * step;
        for (; t <= t1 + 1e-9; t += step) ticks.push_back(t);
    }
    const float axisY = L.chart.bottom() + fs * 0.3f;
    float bottom = axisY;
    for (double t : ticks) {
        const float x = xOf(t);
        const std::u16string lab = formatGanttDate(t, g.axisFormat);
        const Size ts = measure(lab);
        L.tickX.push_back(x);
        L.tickLabel.push_back(lab);
        const Rect tr{x - ts.w * 0.5f, axisY + fs * 0.45f, ts.w, ts.h};
        L.tickText.push_back(tr);
        bottom = std::max(bottom, tr.bottom());
        right = std::max(right, tr.right());
    }
    float width = right + m;
    if (!g.title.empty()) {
        width = std::max(width, L.titleBox.w + 2 * m);
        L.titleBox.x = (width - L.titleBox.w) * 0.5f;
    }
    for (Rect& b : L.sectionBands) b.w = width - m - b.x;
    L.size = Size{width, bottom + m};
    return L;
}

obj::ObjectResult renderGantt(Canvas& cv, const GanttChart& g, const Theme& th) {
    const float fs = cv.fontSize();
    const GanttLayout L = layoutGantt(g, [&](const std::u16string& s) { return cv.measure(s); }, fs);
    const float lw = std::max(0.5f, fs * 0.08f);
    const bool neutral = th.nodeFill == hex(0xEEEEEE);
    if (!g.title.empty())
        cv.text(g.title, Point{L.titleBox.x + L.titleBox.w * 0.5f, L.titleBox.y + L.titleBox.h * 0.5f}, th.text, true);
    // 区分の帯
    static const uint32_t bandColors[] = {0xE6E6FF, 0xFFFFFF, 0xFFF8C8, 0xFFFFFF};
    for (size_t k = 0; k < L.sectionBands.size(); ++k) {
        cv.rect(L.sectionBands[k], neutral ? hex(k % 2 == 0 ? 0xF0F0F0 : 0xFFFFFF) : hex(bandColors[k % 4]));
        const Rect& t = L.sectionText[k];
        size_t sec = 0;
        // 帯の番号と区分の番号は同じ順（区分の名前は帯から引く）
        int seen = -1;
        for (size_t i = 0; i < g.tasks.size(); ++i) {
            if (i == 0 || g.tasks[i].section != g.tasks[i - 1].section) {
                if (g.tasks[i].section >= 0) ++seen;
                if (seen == static_cast<int>(k) && g.tasks[i].section >= 0) {
                    sec = static_cast<size_t>(g.tasks[i].section);
                    break;
                }
            }
        }
        cv.text(g.sections[sec], Point{t.x + t.w * 0.5f, t.y + t.h * 0.5f}, th.text);
    }
    // 目盛りの縦線と軸
    Path grid;
    for (float x : L.tickX) grid.addLine({x, L.chart.y}, {x, L.chart.bottom()});
    cv.fillStroke(grid, std::nullopt, hex(0xD8D8D8), lw * 0.6f);
    Path axis;
    const float axisY = L.chart.bottom() + fs * 0.3f;
    axis.addLine({L.chart.x, axisY}, {L.chart.right(), axisY});
    for (float x : L.tickX) axis.addLine({x, axisY}, {x, axisY + fs * 0.3f});
    cv.fillStroke(axis, std::nullopt, th.edge, lw * 0.8f);
    for (size_t k = 0; k < L.tickX.size(); ++k) {
        const Rect& t = L.tickText[k];
        cv.text(L.tickLabel[k], Point{t.x + t.w * 0.5f, t.y + t.h * 0.5f}, th.text);
    }
    // 棒
    for (size_t k = 0; k < g.tasks.size(); ++k) {
        const GanttTask& t = g.tasks[k];
        Color fill = neutral ? hex(0xBBBBBB) : hex(0x8A90DD), stroke = neutral ? hex(0x777777) : hex(0x534FBC);
        Color text = hex(0xFFFFFF);
        if (t.done) { fill = hex(0xD3D3D3); stroke = hex(0x808080); text = th.text; }
        else if (t.active) { fill = neutral ? hex(0xDDDDDD) : hex(0xBFC7FF); text = th.text; }
        if (t.crit) {
            stroke = hex(0xFF0000);
            if (!t.done && !t.active) { fill = hex(0xFF8888); text = th.text; }
        }
        const Rect& b = L.bars[k];
        Path p;
        if (t.milestone) {
            const std::vector<Point> poly = nodeOutline(NodeShape::Diamond, b);
            p.moveTo(poly[0].x, poly[0].y);
            for (size_t i = 1; i < poly.size(); ++i) p.lineTo(poly[i].x, poly[i].y);
            p.close();
        } else {
            roundRectPath(p, b, fs * 0.15f);
        }
        cv.fillStroke(p, fill, stroke, lw);
        const Rect& tr = L.taskText[k];
        cv.text(t.name, Point{tr.x + tr.w * 0.5f, tr.y + tr.h * 0.5f}, L.textInside[k] ? text : th.text);
    }
    return obj::makeResult(L.size, 0.0f, std::move(cv.items));
}

} // namespace typeset::handlers::mermaid
