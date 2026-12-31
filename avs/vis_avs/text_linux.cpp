#include "text.h"
#include "text_encoding.h"
#include "text_linux_fontlibs.h"

#include "../platform.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <set>
#include <tuple>

namespace {
struct FontLibraries {
    LibFontconfig fc;
    LibFreetype ft;
    std::mutex face_lock;
};

FontLibraries& font_libraries() {
    static FontLibraries libraries;
    return libraries;
}

int avs_weight_to_fc_weight(uint32_t weight) {
    switch (weight / 100 * 100) {
        case FONT_WEIGHT_THIN: return FC_WEIGHT_THIN;
        case FONT_WEIGHT_EXTRALIGHT: return FC_WEIGHT_EXTRALIGHT;
        case FONT_WEIGHT_LIGHT: return FC_WEIGHT_LIGHT;
        default:
        case FONT_WEIGHT_DONTCARE:
        case FONT_WEIGHT_REGULAR: return FC_WEIGHT_REGULAR;
        case FONT_WEIGHT_MEDIUM: return FC_WEIGHT_MEDIUM;
        case FONT_WEIGHT_SEMIBOLD: return FC_WEIGHT_DEMIBOLD;
        case FONT_WEIGHT_BOLD: return FC_WEIGHT_BOLD;
        case FONT_WEIGHT_EXTRABOLD: return FC_WEIGHT_EXTRABOLD;
        case FONT_WEIGHT_BLACK: return FC_WEIGHT_BLACK;
    }
}

const char* family_name(FontFamily family) {
    switch (family) {
        default:
        case FONT_FAMILY_DONTCARE: return "sans-serif";
        case FONT_FAMILY_SERIF: return "serif";
        case FONT_FAMILY_SANSSERIF: return "sans-serif";
        case FONT_FAMILY_MONOSPACE: return "monospace";
        case FONT_FAMILY_CURSIVE: return "cursive";
        case FONT_FAMILY_FANTASY: return "fantasy";
    }
}

struct FontFace {
    std::string family;
    std::string name;
    std::string file;
    int index = 0;
    int weight = FC_WEIGHT_REGULAR;
    int slant = FC_SLANT_ROMAN;
    bool style_known = false;
    FontNameMatch match;
    unsigned style_distance = 0;
};

std::string pattern_string(FcPattern* pattern, const char* property) {
    FcChar8* value = nullptr;
    return font_libraries().fc.PatternGetString(pattern, property, 0, &value)
                   == FcResultMatch
               ? (const char*)value
               : "";
}

FontFace describe_face(FcPattern* pattern) {
    auto& fc = font_libraries().fc;
    FontFace face;
    face.family = pattern_string(pattern, FC_FAMILY);
    face.name = pattern_string(pattern, FC_FULLNAME);
    face.file = pattern_string(pattern, FC_FILE);
    fc.PatternGetInteger(pattern, FC_INDEX, 0, &face.index);
    const bool weight_known =
        fc.PatternGetInteger(pattern, FC_WEIGHT, 0, &face.weight) == FcResultMatch;
    const bool slant_known =
        fc.PatternGetInteger(pattern, FC_SLANT, 0, &face.slant) == FcResultMatch;
    face.style_known = weight_known && slant_known;
    if (face.name.empty()) {
        face.name = face.family;
    }
    return face;
}

std::vector<FontFace> find_faces(const AVS_Font& font) {
    auto& fc = font_libraries().fc;
    std::vector<FontFace> faces;
    std::string requested = font.name;
    // Empty LOGFONT face names invoke the GDI mapper, unlike Text's explicit
    // Fixedsys default. The zero-filled legacy record maps to Arial in the reference.
    if (requested.empty()) {
        switch (font.family) {
            case FONT_FAMILY_DONTCARE:
            case FONT_FAMILY_SANSSERIF: requested = "Arial"; break;
            case FONT_FAMILY_SERIF: requested = "Times New Roman"; break;
            case FONT_FAMILY_MONOSPACE: requested = "Courier New"; break;
            default: return faces;
        }
    }
    std::unique_ptr<FcPattern, decltype(fc.PatternDestroy)> pattern(fc.PatternCreate(),
                                                                    fc.PatternDestroy);
    std::unique_ptr<FcObjectSet, decltype(fc.ObjectSetDestroy)> properties(
        fc.ObjectSetBuild(FC_FAMILY,
                          FC_FULLNAME,
                          FC_POSTSCRIPT_NAME,
                          FC_FILE,
                          FC_INDEX,
                          FC_WEIGHT,
                          FC_SLANT,
                          nullptr),
        fc.ObjectSetDestroy);
    if (!pattern || !properties) {
        return faces;
    }
    std::unique_ptr<FcFontSet, decltype(fc.FontSetDestroy)> fonts(
        fc.FontList(fc.fc, pattern.get(), properties.get()), fc.FontSetDestroy);
    if (!fonts) {
        return faces;
    }
    for (int i = 0; i < fonts->nfont; ++i) {
        FontFace face = describe_face(fonts->fonts[i]);
        for (const char* property : {FC_FAMILY, FC_FULLNAME, FC_POSTSCRIPT_NAME}) {
            FcChar8* name = nullptr;
            for (int j = 0; fc.PatternGetString(fonts->fonts[i], property, j, &name)
                            == FcResultMatch;
                 ++j) {
                const FontNameMatch match =
                    font_name_match(requested, (const char*)name);
                if (match.score > face.match.score) {
                    face.match = match;
                }
            }
        }
        if (face.match.result == FONT_LOAD_FAILURE || face.file.empty()) {
            continue;
        }
        face.style_distance =
            unsigned(std::abs(face.weight - avs_weight_to_fc_weight(font.weight)))
            + (((face.slant != FC_SLANT_ROMAN) != font.italic) ? 1000 : 0)
            + (face.style_known ? 0 : 1000);
        faces.push_back(std::move(face));
    }
    std::sort(faces.begin(), faces.end(), [](const FontFace& a, const FontFace& b) {
        if (a.match.score != b.match.score) {
            return a.match.score > b.match.score;
        }
        if (a.style_distance != b.style_distance) {
            return a.style_distance < b.style_distance;
        }
        if (a.file.size() != b.file.size()) {
            return a.file.size() < b.file.size();
        }
        return std::tie(a.file, a.index) < std::tie(b.file, b.index);
    });
    if (!faces.empty() && faces.front().match.score < 70) {
        const auto best_score = faces.front().match.score;
        const auto best_family = font_name_key(faces.front().family);
        for (const auto& face : faces) {
            if (face.match.score == best_score
                && font_name_key(face.family) != best_family) {
                faces.clear();
                break;
            }
        }
    }
    return faces;
}

struct FTFontData {
    FT_Face face = nullptr;
    int64_t ascent = 0;
    int64_t descent = 0;
    int64_t scale = 1;
    int64_t underline_position = 0;
    int64_t underline_thickness = 1;
    int64_t strike_position = 0;
    int64_t strike_thickness = 1;
    bool synthetic_bold = false;
    bool synthetic_italic = false;

    bool load_glyph(uint32_t c, bool render) const {
        auto& ft = font_libraries().ft;
        if (ft.Load_Char(this->face, c, FT_LOAD_DEFAULT)) {
            return false;
        }
        if (this->synthetic_italic) {
            ft.GlyphSlot_Oblique(this->face->glyph);
        }
        if (this->synthetic_bold) {
            ft.GlyphSlot_Embolden(this->face->glyph);
        }
        return !render || !ft.Render_Glyph(this->face->glyph, FT_RENDER_MODE_NORMAL);
    }

    int64_t pixels(int64_t units) const {
        const int64_t value = units * this->face->size->metrics.y_ppem;
        const int64_t magnitude =
            (std::abs(value) + this->face->units_per_EM / 2) / this->face->units_per_EM;
        return value < 0 ? -magnitude : magnitude;
    }
    ~FTFontData() {
        if (this->face) {
            auto& libraries = font_libraries();
            std::lock_guard<std::mutex> guard(libraries.face_lock);
            libraries.ft.Done_Face(this->face);
        }
    }
};

std::unique_ptr<FTFontData> open_face(const FontFace& description,
                                      const AVS_Font& font) {
    const int64_t requested_height = font.height;
    auto& ft = font_libraries().ft;
    auto data = std::make_unique<FTFontData>();
    if (description.file.empty() || requested_height > INT32_MAX
        || requested_height < -INT32_MAX) {
        return nullptr;
    }
    {
        std::lock_guard<std::mutex> guard(font_libraries().face_lock);
        if (ft.New_Face(
                ft.ft, description.file.c_str(), description.index, &data->face)) {
            return nullptr;
        }
    }
    data->synthetic_bold = font.weight >= FONT_WEIGHT_BOLD
                           && !(data->face->style_flags & FT_STYLE_FLAG_BOLD);
    data->synthetic_italic =
        font.italic && !(data->face->style_flags & FT_STYLE_FLAG_ITALIC);
    const auto os2 = static_cast<TT_OS2*>(ft.Get_Sfnt_Table(data->face, FT_SFNT_OS2));
    const bool windows_metrics = os2 && os2->version != 0xffff
                                 && data->face->units_per_EM != 0
                                 && (os2->usWinAscent || os2->usWinDescent);
    uint32_t height = uint32_t(std::abs(requested_height));
    if (requested_height <= 0) {
        const int64_t cell_height = requested_height == 0 ? 16 : -requested_height;
        const int64_t units_height = windows_metrics
                                         ? os2->usWinAscent + os2->usWinDescent
                                         : data->face->ascender - data->face->descender;
        height =
            uint32_t(units_height > 0 && data->face->units_per_EM != 0
                         ? std::max<int64_t>(
                               1, cell_height * data->face->units_per_EM / units_height)
                         : cell_height);
    }
    if (ft.Set_Pixel_Sizes(data->face, 0, height)) {
        if (data->face->num_fixed_sizes == 0) {
            return nullptr;
        }
        int best = -1;
        int64_t best_distance = INT64_MAX;
        for (int i = 0; i < data->face->num_fixed_sizes; ++i) {
            const int64_t cell = data->face->available_sizes[i].height;
            if (cell <= 0) {
                continue;
            }
            const int64_t scale = std::max<int64_t>(1, (height + cell / 2) / cell);
            const int64_t distance = std::abs(cell * scale - height);
            if (distance < best_distance
                || (distance == best_distance && scale < data->scale)) {
                best = i;
                best_distance = distance;
                data->scale = scale;
            }
        }
        if (best < 0 || ft.Select_Size(data->face, best)) {
            return nullptr;
        }
    }
    if (windows_metrics) {
        data->ascent = data->pixels(os2->usWinAscent);
        data->descent = data->pixels(os2->usWinDescent);
    } else {
        data->ascent = data->face->size->metrics.ascender >> 6;
        data->descent = -(data->face->size->metrics.descender >> 6);
    }
    data->ascent *= data->scale;
    data->descent *= data->scale;
    data->underline_position = data->face->units_per_EM
                                   ? data->pixels(data->face->underline_position)
                                   : -std::max<int64_t>(1, data->descent / 2);
    data->underline_thickness =
        data->face->units_per_EM
            ? std::max<int64_t>(1, data->pixels(data->face->underline_thickness))
            : data->scale;
    data->strike_position = os2 && os2->version != 0xffff && data->face->units_per_EM
                                ? data->pixels(os2->yStrikeoutPosition)
                                : data->ascent / 3;
    data->strike_thickness =
        os2 && os2->version != 0xffff && data->face->units_per_EM
            ? std::max<int64_t>(1, data->pixels(os2->yStrikeoutSize))
            : data->underline_thickness;
    if (ft.Select_Charmap(data->face, FT_ENCODING_UNICODE)
        && data->face->num_charmaps > 0) {
        ft.Set_Charmap(data->face, data->face->charmaps[0]);
    }
    return data;
}

void blend_pixel(pixel_rgb0_8* dst, pixel_rgb0_8 color, uint8_t a) {
    if (a == 0) {
        return;
    }
    const float alpha = a / 255.0f;
    const float inverse = 1 - alpha;
    uint32_t blended = 0;
    for (unsigned shift = 0; shift < 24; shift += 8) {
        const uint32_t channel =
            ((*dst >> shift) & 255) * inverse + ((color >> shift) & 255) * alpha;
        blended |= channel << shift;
    }
    *dst = blended;
}

void draw_text_at_position(const FTFontData& data,
                           const AVS_Font& font,
                           const std::string& text,
                           pixel_rgb0_8* buffer,
                           size_t w,
                           size_t h,
                           int64_t x_pos,
                           int64_t y_pos,
                           pixel_rgb0_8 color) {
    auto face = data.face;
    const bool shear_bitmap = data.synthetic_italic && !FT_IS_SCALABLE(face);
    int64_t pen_x = x_pos;
    for (size_t pos = 0; pos < text.size();) {
        const uint32_t c = text_encoding::next(text, pos);
        if (!data.load_glyph(c, true)) {
            continue;
        }
        const auto& bitmap = face->glyph->bitmap;
        const int64_t left = pen_x + face->glyph->bitmap_left * data.scale;
        const int64_t top = y_pos + face->glyph->bitmap_top * data.scale;
        const int64_t right = left + bitmap.width * data.scale;
        const int64_t bottom = top - bitmap.rows * data.scale;
        for (int64_t py = std::max<int64_t>(0, bottom); py < std::min<int64_t>(h, top);
             ++py) {
            const int64_t y = (top - 1 - py) / data.scale;
            const auto row = bitmap.buffer + ptrdiff_t(y) * bitmap.pitch;
            const int64_t shear = shear_bitmap ? (py - y_pos) / 4 : 0;
            for (int64_t px = std::max<int64_t>(0, left + shear);
                 px < std::min<int64_t>(w, right + shear);
                 ++px) {
                const int64_t x = (px - left - shear) / data.scale;
                const uint8_t coverage =
                    bitmap.pixel_mode == FT_PIXEL_MODE_MONO
                        ? ((row[x / 8] & (0x80 >> (x % 8))) ? 255 : 0)
                    : bitmap.pixel_mode == FT_PIXEL_MODE_GRAY ? row[x]
                                                              : 0;
                blend_pixel(buffer + size_t(py) * w + px, color, coverage);
            }
        }
        pen_x += (face->glyph->advance.x >> 6) * data.scale;
    }
    const auto rule = [&](int64_t bottom, int64_t thickness) {
        const int64_t left = std::max<int64_t>(0, x_pos);
        const int64_t right = std::min<int64_t>(w, pen_x);
        for (int64_t y = std::max<int64_t>(0, bottom);
             y < std::min<int64_t>(h, bottom + thickness);
             ++y) {
            for (int64_t x = left; x < right; ++x) {
                buffer[size_t(y) * w + x] = color;
            }
        }
    };
    if (font.underline) {
        rule(y_pos + data.underline_position - data.underline_thickness,
             data.underline_thickness);
    }
    if (font.strike_out) {
        rule(y_pos + data.strike_position - (data.strike_thickness + 1) / 2,
             data.strike_thickness);
    }
}
}  // namespace

std::vector<AVS_Font> AVS_Font::get_fonts() {
    std::vector<AVS_Font> fonts;
    auto& fc = font_libraries().fc;
    if (!fc.loaded || !fc.fc) {
        return fonts;
    }
    std::unique_ptr<FcPattern, decltype(fc.PatternDestroy)> pattern(fc.PatternCreate(),
                                                                    fc.PatternDestroy);
    std::unique_ptr<FcObjectSet, decltype(fc.ObjectSetDestroy)> properties(
        fc.ObjectSetBuild(FC_FAMILY, nullptr), fc.ObjectSetDestroy);
    if (!pattern || !properties) {
        return fonts;
    }
    std::unique_ptr<FcFontSet, decltype(fc.FontSetDestroy)> set(
        fc.FontList(fc.fc, pattern.get(), properties.get()), fc.FontSetDestroy);
    if (!set) {
        return fonts;
    }
    std::set<std::string> seen;
    for (int i = 0; i < set->nfont; ++i) {
        const auto name = pattern_string(set->fonts[i], FC_FAMILY);
        if (!name.empty() && seen.insert(name).second) {
            AVS_Font font;
            font.name = name;
            font.weight = FONT_WEIGHT_REGULAR;
            font.height = 12;
            fonts.push_back(font);
        }
    }
    return fonts;
}

FontLoadResult AVS_Font::load() {
    delete static_cast<FTFontData*>(this->platform_font);
    this->platform_font = nullptr;
    this->matched_name.clear();
    this->load_result = FONT_LOAD_FAILURE;
    const char* requested_name =
        this->name.empty() ? "<GDI mapper>" : this->name.c_str();
    auto& libraries = font_libraries();
    if (!libraries.fc.loaded || !libraries.fc.fc || !libraries.ft.loaded
        || !libraries.ft.ft) {
        return this->load_result;
    }
    auto faces = find_faces(*this);
    for (const auto& face : faces) {
        auto data = open_face(face, *this);
        if (!data) {
            continue;
        }
        this->matched_name = face.name;
        const bool same_size =
            this->height == 0
            || (this->height > 0 && data->face->size->metrics.y_ppem == this->height)
            || (this->height < 0 && data->ascent + data->descent == -this->height);
        const bool same_weight =
            this->weight == 0
            || (this->weight <= FONT_WEIGHT_BLACK && this->weight % 100 == 0
                && face.weight == avs_weight_to_fc_weight(this->weight));
        const bool same_style = face.style_known && same_weight
                                && (face.slant != FC_SLANT_ROMAN) == this->italic;
        this->load_result = same_style && same_size && !this->name.empty()
                                ? face.match.result
                                : FONT_LOAD_CLOSE_MATCH;
        this->platform_font = data.release();
        if (this->load_result == FONT_LOAD_CLOSE_MATCH) {
            log_warn("Font close match: '%s' -> '%s' (%s)",
                     requested_name,
                     this->matched_name.c_str(),
                     face.file.c_str());
        }
        return this->load_result;
    }
    auto& fc = libraries.fc;
    std::unique_ptr<FcPattern, decltype(fc.PatternDestroy)> pattern(fc.PatternCreate(),
                                                                    fc.PatternDestroy);
    if (pattern) {
        if (!this->name.empty()) {
            fc.PatternAddString(
                pattern.get(), FC_FAMILY, (const FcChar8*)this->name.c_str());
        }
        fc.PatternAddString(
            pattern.get(), FC_FAMILY, (const FcChar8*)family_name(this->family));
        fc.PatternAddInteger(
            pattern.get(), FC_WEIGHT, avs_weight_to_fc_weight(this->weight));
        fc.PatternAddInteger(
            pattern.get(), FC_SLANT, this->italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
        fc.ConfigSubstitute(fc.fc, pattern.get(), FcMatchPattern);
        fc.DefaultSubstitute(pattern.get());
        FcResult result;
        std::unique_ptr<FcPattern, decltype(fc.PatternDestroy)> match(
            fc.FontMatch(fc.fc, pattern.get(), &result), fc.PatternDestroy);
        if (match) {
            const auto face = describe_face(match.get());
            auto data = open_face(face, *this);
            if (data) {
                this->matched_name = face.name;
                this->platform_font = data.release();
                if (this->name.empty()) {
                    this->load_result = FONT_LOAD_CLOSE_MATCH;
                }
            }
        }
    }
    if (this->load_result == FONT_LOAD_CLOSE_MATCH) {
        log_warn("Font close match: '<GDI mapper>' -> '%s'",
                 this->matched_name.c_str());
    } else {
        log_warn("Font unavailable: '%s'; fallback: '%s'",
                 this->name.c_str(),
                 this->matched_name.c_str());
    }
    return this->load_result;
}

AVS_Font::~AVS_Font() { delete static_cast<FTFontData*>(this->platform_font); }

AVS_Text::AVS_Text() {
    const auto& libraries = font_libraries();
    if (!libraries.fc.loaded || !libraries.fc.fc) {
        this->error = "Fontconfig initialization failed";
    } else if (!libraries.ft.loaded || !libraries.ft.ft) {
        this->error = "FreeType initialization failed";
    }
}

AVS_Text::~AVS_Text() = default;

void AVS_Text::unregister_font() { this->last_font = nullptr; }

bool AVS_Text::prepare_font(AVS_Font* font) {
    if (!font) {
        return false;
    }
    if (this->last_font != font) {
        font->load();
        this->last_font = font;
    }
    return font->platform_font != nullptr;
}

void AVS_Text::get_text_render_size(std::string string,
                                    AVS_Font* font,
                                    size_t,
                                    size_t,
                                    size_t* out_w,
                                    size_t* out_h) {
    if (out_w) {
        *out_w = 0;
    }
    if (out_h) {
        *out_h = 0;
    }
    if (!this->prepare_font(font)) {
        return;
    }
    const auto& data = *static_cast<FTFontData*>(font->platform_font);
    auto face = data.face;
    int64_t width = 0;
    for (size_t pos = 0; pos < string.size();) {
        const uint32_t c = text_encoding::next(string, pos);
        if (data.load_glyph(c, false)) {
            width += (face->glyph->advance.x >> 6) * data.scale;
        }
    }
    if (out_w) {
        *out_w = size_t(std::max<int64_t>(0, width));
    }
    if (out_h) {
        *out_h = size_t(std::max<int64_t>(0, data.ascent + data.descent));
    }
}

void AVS_Text::render(std::string string,
                      AVS_Font* font,
                      pixel_rgb0_8* buffer,
                      size_t w,
                      size_t h,
                      Horizontal_Positions h_align,
                      Vertical_Positions v_align,
                      int32_t shift_x,
                      int32_t shift_y,
                      pixel_rgb0_8 color,
                      TextBorderMode border,
                      pixel_rgb0_8 border_color,
                      uint32_t border_size) {
    if (string.empty() || !buffer || !font || w == 0 || h == 0) {
        return;
    }
    size_t width = 0;
    this->get_text_render_size(string, font, w, h, &width, nullptr);
    if (!font->platform_font) {
        return;
    }
    const auto& data = *static_cast<FTFontData*>(font->platform_font);
    int64_t x_pos = h_align == HPOS_LEFT    ? 0
                    : h_align == HPOS_RIGHT ? int64_t(w) - int64_t(width)
                                            : (int64_t(w) - int64_t(width)) / 2;
    const int64_t line_height = data.ascent + data.descent;
    const int64_t top = v_align == VPOS_TOP      ? 0
                        : v_align == VPOS_BOTTOM ? int64_t(h) - line_height
                                                 : (int64_t(h) - line_height) / 2;
    int64_t y_pos = int64_t(h) - top - data.ascent;
    x_pos += shift_x;
    y_pos -= shift_y;
    if (border == TEXT_BORDER_OUTLINE) {
        for (int dy = -int(border_size); dy <= int(border_size); ++dy) {
            for (int dx = -int(border_size); dx <= int(border_size); ++dx) {
                if (dx || dy) {
                    draw_text_at_position(data,
                                          *font,
                                          string,
                                          buffer,
                                          w,
                                          h,
                                          x_pos + dx,
                                          y_pos + dy,
                                          border_color);
                }
            }
        }
    } else if (border == TEXT_BORDER_SHADOW) {
        draw_text_at_position(data,
                              *font,
                              string,
                              buffer,
                              w,
                              h,
                              x_pos + border_size,
                              y_pos - border_size,
                              border_color);
    }
    draw_text_at_position(data, *font, string, buffer, w, h, x_pos, y_pos, color);
}
