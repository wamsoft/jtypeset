/**
 * sfnt_info.cpp
 */

#include "sfnt_info.hpp"

#include <algorithm>

namespace typeset::backend {

namespace {

inline uint16_t readU16(const uint8_t* p) {
    return static_cast<uint16_t>((p[0] << 8) | p[1]);
}
inline int16_t readS16(const uint8_t* p) {
    return static_cast<int16_t>(readU16(p));
}
inline uint32_t readU32(const uint8_t* p) {
    return (static_cast<uint32_t>(p[0]) << 24) | (static_cast<uint32_t>(p[1]) << 16) |
           (static_cast<uint32_t>(p[2]) << 8) | static_cast<uint32_t>(p[3]);
}

constexpr uint32_t tag(char a, char b, char c, char d) {
    return (static_cast<uint32_t>(static_cast<uint8_t>(a)) << 24) |
           (static_cast<uint32_t>(static_cast<uint8_t>(b)) << 16) |
           (static_cast<uint32_t>(static_cast<uint8_t>(c)) << 8) |
           static_cast<uint32_t>(static_cast<uint8_t>(d));
}

struct Table {
    uint32_t offset = 0;
    uint32_t length = 0;
    bool found = false;
};

Table findTable(const uint8_t* data, size_t size, uint32_t wanted, size_t dir = 0) {
    Table out;
    if (size < dir + 12) return out;
    const uint16_t numTables = readU16(data + dir + 4);
    const size_t dirEnd = dir + 12 + static_cast<size_t>(numTables) * 16;
    if (dirEnd > size) return out;

    for (uint16_t i = 0; i < numTables; ++i) {
        const uint8_t* rec = data + dir + 12 + static_cast<size_t>(i) * 16;
        if (readU32(rec) != wanted) continue;
        const uint32_t off = readU32(rec + 8);
        const uint32_t len = readU32(rec + 12);
        if (off > size) return out;
        out.offset = off;
        out.length = len;
        out.found = true;
        return out;
    }
    return out;
}

/// CFF の INDEX。count と各要素の [begin, end)（data 先頭からの位置）
struct CffIndex {
    uint32_t count = 0;
    size_t end = 0;                       ///< INDEX の直後
    std::vector<uint32_t> offsets;        ///< count + 1 個（data 先頭からの位置）
};

bool readCffIndex(const uint8_t* d, size_t size, size_t pos, CffIndex& out) {
    out = CffIndex{};
    if (pos + 2 > size) return false;
    out.count = readU16(d + pos);
    if (out.count == 0) {
        out.end = pos + 2;
        return true;
    }
    if (pos + 3 > size) return false;
    const uint8_t offSize = d[pos + 2];
    if (offSize < 1 || offSize > 4) return false;
    const size_t offArray = pos + 3;
    const size_t dataBase = offArray + static_cast<size_t>(out.count + 1) * offSize - 1;
    if (dataBase + 1 > size) return false;
    out.offsets.resize(out.count + 1);
    for (uint32_t i = 0; i <= out.count; ++i) {
        uint32_t v = 0;
        for (uint8_t k = 0; k < offSize; ++k) v = (v << 8) | d[offArray + i * offSize + k];
        out.offsets[i] = static_cast<uint32_t>(dataBase + v);
        if (out.offsets[i] > size) return false;
    }
    out.end = out.offsets[out.count];
    return true;
}

/**
 * CID-keyed CFF なら charset を読んで GID → CID を out に入れる。
 * 名前付きの CFF、GID と CID が一致するときは out を空のままにする
 */
void readCffCharset(const uint8_t* d, size_t size, std::vector<uint16_t>& out) {
    out.clear();
    if (size < 4) return;
    CffIndex names, top;
    if (!readCffIndex(d, size, d[2], names) || !readCffIndex(d, size, names.end, top) ||
        top.count < 1) {
        return;
    }

    // Top DICT から ROS（12 30）、charset（15）、CharStrings（17）を拾う
    bool ros = false;
    long charsetOff = 0, charStringsOff = -1;
    long operands[48];
    int n = 0;
    const size_t end = top.offsets[1];
    for (size_t p = top.offsets[0]; p < end;) {
        const uint8_t b0 = d[p];
        if (b0 <= 21) {
            int op = b0;
            ++p;
            if (b0 == 12) {
                if (p >= end) return;
                op = 1200 + d[p++];
            }
            if (op == 1230) ros = true;
            else if (op == 15 && n >= 1) charsetOff = operands[n - 1];
            else if (op == 17 && n >= 1) charStringsOff = operands[n - 1];
            n = 0;
            continue;
        }
        long v = 0;
        if (b0 == 28) {
            if (p + 3 > end) return;
            v = readS16(d + p + 1);
            p += 3;
        } else if (b0 == 29) {
            if (p + 5 > end) return;
            v = static_cast<int32_t>(readU32(d + p + 1));
            p += 5;
        } else if (b0 == 30) {
            // 実数は値を使わないので読み飛ばす（下位ニブルが 0xF で終わる）
            ++p;
            while (p < end && (d[p] & 0x0F) != 0x0F && (d[p] & 0xF0) != 0xF0) ++p;
            ++p;
        } else if (b0 >= 32 && b0 <= 246) {
            v = b0 - 139;
            ++p;
        } else if (b0 >= 247 && b0 <= 250) {
            if (p + 2 > end) return;
            v = (b0 - 247) * 256 + d[p + 1] + 108;
            p += 2;
        } else if (b0 >= 251 && b0 <= 254) {
            if (p + 2 > end) return;
            v = -(b0 - 251) * 256 - d[p + 1] - 108;
            p += 2;
        } else {
            return;   // 予約
        }
        if (n < 48) operands[n++] = v;
    }
    // 定義済みの charset（0〜2）は CID-keyed では使われない。その場合は GID をそのまま CID とみなす
    if (!ros || charStringsOff <= 0 || charsetOff <= 2) return;

    CffIndex cs;
    if (!readCffIndex(d, size, static_cast<size_t>(charStringsOff), cs) || cs.count == 0) return;
    const uint32_t numGlyphs = cs.count;

    std::vector<uint16_t> map(numGlyphs, 0);   // GID 0（.notdef）は CID 0
    size_t p = static_cast<size_t>(charsetOff);
    if (p >= size) return;
    const uint8_t format = d[p++];
    uint32_t gid = 1;
    if (format == 0) {
        for (; gid < numGlyphs; ++gid, p += 2) {
            if (p + 2 > size) return;
            map[gid] = readU16(d + p);
        }
    } else if (format == 1 || format == 2) {
        while (gid < numGlyphs) {
            const size_t rec = (format == 1) ? 3 : 4;
            if (p + rec > size) return;
            const uint32_t first = readU16(d + p);
            const uint32_t nLeft = (format == 1) ? d[p + 2] : readU16(d + p + 2);
            p += rec;
            for (uint32_t k = 0; k <= nLeft && gid < numGlyphs; ++k, ++gid) {
                map[gid] = static_cast<uint16_t>(first + k);
            }
        }
    } else {
        return;
    }

    for (uint32_t g = 0; g < numGlyphs; ++g) {
        if (map[g] != g) {
            out = std::move(map);
            return;
        }
    }
}

} // namespace

bool parseSfnt(const uint8_t* data, size_t size, SfntInfo& out, int faceIndex) {
    out = SfntInfo{};
    if (!data || size < 12) return false;

    size_t dir = 0;
    uint32_t sfntVersion = readU32(data);
    if (sfntVersion == tag('t', 't', 'c', 'f')) {
        // TTC: 表ディレクトリは face ごと。表のオフセットはファイル先頭からなので dir を差し替えるだけでよい
        out.isCollection = true;
        const uint32_t numFonts = readU32(data + 8);
        if (faceIndex < 0 || static_cast<uint32_t>(faceIndex) >= numFonts ||
            12 + static_cast<size_t>(faceIndex) * 4 + 4 > size) {
            return false;
        }
        dir = readU32(data + 12 + static_cast<size_t>(faceIndex) * 4);
        if (dir + 12 > size) return false;
        sfntVersion = readU32(data + dir);
    }
    if (sfntVersion != 0x00010000 && sfntVersion != tag('O', 'T', 'T', 'O') &&
        sfntVersion != tag('t', 'r', 'u', 'e')) {
        return false;
    }
    out.dirOffset = static_cast<uint32_t>(dir);

    const Table cff = findTable(data, size, tag('C', 'F', 'F', ' '), dir);
    out.isCFF = cff.found;
    if (cff.found && cff.offset < size) {
        const size_t len = std::min<size_t>(cff.length, size - cff.offset);
        readCffCharset(data + cff.offset, len, out.cidOfGid);
    }

    const Table head = findTable(data, size, tag('h', 'e', 'a', 'd'), dir);
    if (head.found && head.offset + 54 <= size) {
        const uint8_t* p = data + head.offset;
        out.unitsPerEm = readU16(p + 18);
        out.xMin = readS16(p + 36);
        out.yMin = readS16(p + 38);
        out.xMax = readS16(p + 40);
        out.yMax = readS16(p + 42);
    }
    if (out.unitsPerEm == 0) out.unitsPerEm = 1000;

    const Table hhea = findTable(data, size, tag('h', 'h', 'e', 'a'), dir);
    if (hhea.found && hhea.offset + 36 <= size) {
        const uint8_t* p = data + hhea.offset;
        out.ascender = readS16(p + 4);
        out.descender = readS16(p + 6);
    }

    const Table post = findTable(data, size, tag('p', 'o', 's', 't'), dir);
    if (post.found && post.offset + 32 <= size) {
        const uint8_t* p = data + post.offset;
        const int32_t fixed = static_cast<int32_t>(readU32(p + 4));   // 16.16
        out.italicAngle = static_cast<float>(fixed) / 65536.0f;
        out.isFixedPitch = readU32(p + 12) != 0;
    }

    const Table os2 = findTable(data, size, tag('O', 'S', '/', '2'), dir);
    if (os2.found && os2.offset + 96 <= size) {
        const uint8_t* p = data + os2.offset;
        const uint16_t version = readU16(p);
        out.fsType = readU16(p + 8);
        const uint8_t familyType = p[32];
        const uint8_t serifStyle = p[33];
        out.isSerif = (familyType == 2) && (serifStyle >= 2 && serifStyle <= 10);
        if (version >= 2 && os2.offset + 90 <= size) {
            out.capHeight = readS16(p + 88);
        }
    }

    out.valid = true;
    return true;
}

} // namespace typeset::backend
