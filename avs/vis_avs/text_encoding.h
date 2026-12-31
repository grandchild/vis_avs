#pragma once

#include <cstdint>
#include <string>

namespace text_encoding {
inline uint32_t next(const std::string& text, size_t& pos) {
    const uint8_t first = uint8_t(text[pos++]);
    if (first < 0x80) {
        return first;
    }
    const unsigned count = first >= 0xc2 && first <= 0xdf   ? 1
                           : first >= 0xe0 && first <= 0xef ? 2
                           : first >= 0xf0 && first <= 0xf4 ? 3
                                                            : 0;
    if (count == 0 || count > text.size() - pos) {
        return 0xfffd;
    }
    uint32_t value = first & (0x7f >> (count + 1));
    for (unsigned i = 0; i < count; ++i) {
        const uint8_t byte = uint8_t(text[pos + i]);
        if ((byte & 0xc0) != 0x80) {
            return 0xfffd;
        }
        value = (value << 6) | (byte & 0x3f);
    }
    if (value < (count == 1   ? 0x80u
                 : count == 2 ? 0x800u
                              : 0x10000u)
        || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff)) {
        return 0xfffd;
    }
    pos += count;
    return value;
}

inline void append(std::string& text, uint32_t value) {
    if (value < 0x80) {
        text += char(value);
    } else if (value < 0x800) {
        text += char(0xc0 | (value >> 6));
        text += char(0x80 | (value & 0x3f));
    } else if (value < 0x10000) {
        text += char(0xe0 | (value >> 12));
        text += char(0x80 | ((value >> 6) & 0x3f));
        text += char(0x80 | (value & 0x3f));
    } else {
        text += char(0xf0 | (value >> 18));
        text += char(0x80 | ((value >> 12) & 0x3f));
        text += char(0x80 | ((value >> 6) & 0x3f));
        text += char(0x80 | (value & 0x3f));
    }
}

inline size_t prefix_length(const std::string& text,
                            size_t limit,
                            size_t characters = SIZE_MAX) {
    size_t pos = 0;
    size_t length = 0;
    size_t count = 0;
    while (pos < text.size() && count < characters) {
        next(text, pos);
        if (pos > limit) {
            break;
        }
        length = pos;
        ++count;
    }
    return length;
}

inline uint32_t legacy_codepoint(uint8_t byte, uint32_t charset) {
    static constexpr uint16_t cp1252[32] = {
        0x20ac, 0x0081, 0x201a, 0x0192, 0x201e, 0x2026, 0x2020, 0x2021,
        0x02c6, 0x2030, 0x0160, 0x2039, 0x0152, 0x008d, 0x017d, 0x008f,
        0x0090, 0x2018, 0x2019, 0x201c, 0x201d, 0x2022, 0x2013, 0x2014,
        0x02dc, 0x2122, 0x0161, 0x203a, 0x0153, 0x009d, 0x017e, 0x0178};
    static constexpr uint16_t cp437[128] = {
        0x00c7, 0x00fc, 0x00e9, 0x00e2, 0x00e4, 0x00e0, 0x00e5, 0x00e7, 0x00ea, 0x00eb,
        0x00e8, 0x00ef, 0x00ee, 0x00ec, 0x00c4, 0x00c5, 0x00c9, 0x00e6, 0x00c6, 0x00f4,
        0x00f6, 0x00f2, 0x00fb, 0x00f9, 0x00ff, 0x00d6, 0x00dc, 0x00a2, 0x00a3, 0x00a5,
        0x20a7, 0x0192, 0x00e1, 0x00ed, 0x00f3, 0x00fa, 0x00f1, 0x00d1, 0x00aa, 0x00ba,
        0x00bf, 0x2310, 0x00ac, 0x00bd, 0x00bc, 0x00a1, 0x00ab, 0x00bb, 0x2591, 0x2592,
        0x2593, 0x2502, 0x2524, 0x2561, 0x2562, 0x2556, 0x2555, 0x2563, 0x2551, 0x2557,
        0x255d, 0x255c, 0x255b, 0x2510, 0x2514, 0x2534, 0x252c, 0x251c, 0x2500, 0x253c,
        0x255e, 0x255f, 0x255a, 0x2554, 0x2569, 0x2566, 0x2560, 0x2550, 0x256c, 0x2567,
        0x2568, 0x2564, 0x2565, 0x2559, 0x2558, 0x2552, 0x2553, 0x256b, 0x256a, 0x2518,
        0x250c, 0x2588, 0x2584, 0x258c, 0x2590, 0x2580, 0x03b1, 0x00df, 0x0393, 0x03c0,
        0x03a3, 0x03c3, 0x00b5, 0x03c4, 0x03a6, 0x0398, 0x03a9, 0x03b4, 0x221e, 0x03c6,
        0x03b5, 0x2229, 0x2261, 0x00b1, 0x2265, 0x2264, 0x2320, 0x2321, 0x00f7, 0x2248,
        0x00b0, 0x2219, 0x00b7, 0x221a, 0x207f, 0x00b2, 0x25a0, 0x00a0};
    if (charset == 255 && byte >= 0x80) {
        return cp437[byte - 0x80];
    }
    return byte >= 0x80 && byte < 0xa0 ? cp1252[byte - 0x80] : byte;
}

inline std::string from_legacy(const std::string& bytes, uint32_t charset = 0) {
    std::string text;
    text.reserve(bytes.size());
    for (uint8_t byte : bytes) {
        append(text, legacy_codepoint(byte, charset));
    }
    return text;
}

inline bool to_legacy(const std::string& text, uint32_t charset, std::string& bytes) {
    bytes.clear();
    for (size_t pos = 0; pos < text.size();) {
        const uint32_t value = next(text, pos);
        unsigned byte = 0;
        while (byte < 256 && legacy_codepoint(uint8_t(byte), charset) != value) {
            ++byte;
        }
        if (byte == 256) {
            bytes.clear();
            return false;
        }
        bytes += char(byte);
    }
    return true;
}

inline std::wstring to_utf16(const std::string& text) {
    std::wstring wide;
    for (size_t pos = 0; pos < text.size();) {
        uint32_t value = next(text, pos);
        if (value > 0xffff) {
            value -= 0x10000;
            wide += wchar_t(0xd800 | (value >> 10));
            value = 0xdc00 | (value & 0x3ff);
        }
        wide += wchar_t(value);
    }
    return wide;
}

inline std::string from_utf16(const std::wstring& wide) {
    std::string text;
    for (size_t pos = 0; pos < wide.size(); ++pos) {
        uint32_t value = uint16_t(wide[pos]);
        if (value >= 0xd800 && value <= 0xdbff && pos + 1 < wide.size()
            && uint16_t(wide[pos + 1]) >= 0xdc00 && uint16_t(wide[pos + 1]) <= 0xdfff) {
            value = 0x10000 + ((value - 0xd800) << 10) + uint16_t(wide[++pos]) - 0xdc00;
        } else if (value >= 0xd800 && value <= 0xdfff) {
            value = 0xfffd;
        }
        append(text, value);
    }
    return text;
}
}  // namespace text_encoding
