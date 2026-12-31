#pragma once

#include <algorithm>
#include <cstddef>
#include <string>
#include <vector>

enum FontLoadResult {
    FONT_LOAD_SUCCESS,
    FONT_LOAD_FAILURE,
    FONT_LOAD_CLOSE_MATCH,
};

struct FontNameMatch {
    FontLoadResult result = FONT_LOAD_FAILURE;
    unsigned score = 0;
};

inline std::string font_name_fold(const std::string& name) {
    std::string result;
    bool space = false;
    for (unsigned char c : name) {
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            space = !result.empty();
            continue;
        }
        if (space) {
            result += ' ';
            space = false;
        }
        result += char(c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c);
    }
    return result;
}

inline std::string font_name_key(const std::string& name) {
    std::string result;
    for (unsigned char c : font_name_fold(name)) {
        if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c >= 128) {
            result += char(c);
        }
    }
    return result;
}

inline bool font_name_alias(const std::string& a, const std::string& b) {
    static const char* const aliases[][2] = {
        {"fixedsys", "fixedsysexcelsior"},
        {"terminal", "classicconsole"},
        {"arial", "liberationsans"},
        {"arialnarrow", "liberationsansnarrow"},
        {"timesnewroman", "liberationserif"},
        {"couriernew", "liberationmono"},
        {"courier", "couriernew"},
        {"couriernewcyr", "couriernew"},
        {"mssansserif", "microsoftsansserif"},
        {"bitstreamverasans", "dejavusans"},
        {"bitstreamverasansmono", "dejavusansmono"},
        {"bitstreamveraserif", "dejavuserif"},
    };
    for (const auto& alias : aliases) {
        if ((a == alias[0] && b == alias[1]) || (a == alias[1] && b == alias[0])) {
            return true;
        }
    }
    return false;
}

inline std::string font_name_numbers(const std::string& name) {
    std::string result;
    bool digit = false;
    for (unsigned char c : name) {
        if (c >= '0' && c <= '9') {
            if (!digit) {
                result += ':';
            }
            result += char(c);
            digit = true;
        } else {
            digit = false;
        }
    }
    return result;
}

inline unsigned font_name_distance(const std::string& a, const std::string& b) {
    std::vector<unsigned> previous(b.size() + 1);
    std::vector<unsigned> current(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) {
        previous[j] = unsigned(j);
    }
    for (size_t i = 0; i < a.size(); ++i) {
        current[0] = unsigned(i + 1);
        for (size_t j = 0; j < b.size(); ++j) {
            current[j + 1] =
                std::min(previous[j + 1] + 1,
                         std::min(current[j] + 1, previous[j] + (a[i] != b[j])));
        }
        previous.swap(current);
    }
    return previous.back();
}

inline FontNameMatch font_name_match(const std::string& requested,
                                     const std::string& candidate) {
    if (requested.size() > 256 || candidate.size() > 256) {
        return {};
    }
    const std::string a = font_name_fold(requested);
    const std::string b = font_name_fold(candidate);
    if (a.empty() || b.empty()) {
        return {};
    }
    if (a == b) {
        return {FONT_LOAD_SUCCESS, 100};
    }
    const std::string key_a = font_name_key(a);
    const std::string key_b = font_name_key(b);
    if (key_a.empty() || key_b.empty()) {
        return {};
    }
    const bool same_numbers = font_name_numbers(a) == font_name_numbers(b);
    if (key_a == key_b && same_numbers) {
        return {FONT_LOAD_CLOSE_MATCH, 90};
    }
    if (font_name_alias(key_a, key_b)) {
        return {FONT_LOAD_CLOSE_MATCH, 80};
    }
    const size_t length = std::max(key_a.size(), key_b.size());
    const size_t shorter = std::min(key_a.size(), key_b.size());
    const unsigned limit = length >= 16 ? 2 : 1;
    if (shorter < 8 || length - shorter > limit || !same_numbers) {
        return {};
    }
    const unsigned distance = font_name_distance(key_a, key_b);
    return distance <= limit ? FontNameMatch{FONT_LOAD_CLOSE_MATCH, 60 - distance}
                             : FontNameMatch{};
}
