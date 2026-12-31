#include "text.h"
#include "text_encoding.h"

#include "../platform.h"

#include <windows.h>

#define FONT_NAME_MAX_LEN 32

int family_to_win32_family(FontFamily family) {
    switch (family) {
        default:
        case FONT_FAMILY_DONTCARE: return 0;
        case FONT_FAMILY_SERIF: return 1;
        case FONT_FAMILY_SANSSERIF: return 2;
        case FONT_FAMILY_MONOSPACE: return 3;
        case FONT_FAMILY_CURSIVE: return 4;
        case FONT_FAMILY_FANTASY: return 5;
    }
}

FontFamily win32_pitchfamily_to_family(int pitch_and_family) {
    switch (pitch_and_family >> 4) {
        default:
        case 0: return FONT_FAMILY_DONTCARE;
        case 1: return FONT_FAMILY_SERIF;
        case 2: return FONT_FAMILY_SANSSERIF;
        case 3: return FONT_FAMILY_MONOSPACE;
        case 4: return FONT_FAMILY_CURSIVE;
        case 5: return FONT_FAMILY_FANTASY;
    }
}

uint32_t valign_to_dt(Vertical_Positions valign) {
    switch (valign) {
        case VPOS_TOP: return DT_TOP;
        default:
        case VPOS_CENTER: return DT_VCENTER;
        case VPOS_BOTTOM: return DT_BOTTOM;
    }
}

uint32_t halign_to_dt(Horizontal_Positions halign) {
    switch (halign) {
        case HPOS_LEFT: return DT_LEFT;
        default:
        case HPOS_CENTER: return DT_CENTER;
        case HPOS_RIGHT: return DT_RIGHT;
    }
}

AVS_Font avs_font_from_logfont(const LOGFONTW* logfont) {
    if (logfont == nullptr) {
        return {};
    }
    return {text_encoding::from_utf16(logfont->lfFaceName),
            (uint32_t)logfont->lfWeight,
            -int64_t(logfont->lfHeight),
            (bool)logfont->lfItalic,
            (bool)logfont->lfUnderline,
            (bool)logfont->lfStrikeOut,
            (uint32_t)logfont->lfCharSet,
            win32_pitchfamily_to_family(logfont->lfPitchAndFamily)};
}

int CALLBACK enum_font_fam_ex_proc(const LOGFONTW* logfont,
                                   const TEXTMETRICW*,
                                   DWORD,
                                   LPARAM font_list) {
    ((std::vector<AVS_Font>*)font_list)->push_back(avs_font_from_logfont(logfont));
    return 1;  // return nonzero to continue enumerating more fonts
}

std::vector<AVS_Font> AVS_Font::get_fonts() {
    std::vector<AVS_Font> font_list;

    LOGFONTW match_all_fonts = {};
    // TODO [compat]: Find out if using ANSI_CHARSETS excludes fonts. Setting lfCharSet
    // to DEFAULT_CHARSET matches every font several times for all available charsets.
    // This is creates a lot of duplicates since AVS_Font doesn't have the concept of
    // "char sets".
    match_all_fonts.lfCharSet = ANSI_CHARSET;
    match_all_fonts.lfPitchAndFamily = 0;
    match_all_fonts.lfFaceName[0] = '\0';
    HDC device = GetDC(nullptr);
    if (device != nullptr) {
        EnumFontFamiliesExW(
            device, &match_all_fonts, enum_font_fam_ex_proc, (LPARAM)&font_list, 0);
        ReleaseDC(nullptr, device);
    }
    return font_list;
}

FontLoadResult AVS_Font::load() {
    DeleteObject(this->platform_font);
    this->platform_font = nullptr;
    this->load_result = FONT_LOAD_FAILURE;
    this->matched_name.clear();
    if (this->height > INT32_MAX || this->height < -INT32_MAX) {
        return this->load_result;
    }
    std::string selected = this->name;
    FontNameMatch best;
    bool ambiguous = false;
    if (!selected.empty()) {
        for (const auto& font : AVS_Font::get_fonts()) {
            const auto match = font_name_match(this->name, font.name);
            if (match.score > best.score) {
                best = match;
                selected = font.name;
                ambiguous = false;
            } else if (match.score != 0 && match.score == best.score && match.score < 70
                       && font_name_key(selected) != font_name_key(font.name)) {
                ambiguous = true;
            }
        }
        if (ambiguous) {
            selected = this->name;
        }
    }
    LOGFONTW lf = {
        /*lfHeight*/ -(LONG)this->height,
        /*lfWidth*/ 0,
        /*lfEscapement*/ 0,
        /*lfOrientation*/ 0,
        /*lfWeight*/ (LONG)this->weight,
        /*lfItalic*/ (BYTE)this->italic,
        /*lfUnderline*/ (BYTE)this->underline,
        /*lfStrikeOut*/ (BYTE)this->strike_out,
        /*lfCharSet*/ (BYTE)this->char_set,
        /*lfOutPrecision*/ OUT_DEFAULT_PRECIS,
        /*lfClipPrecision*/ CLIP_DEFAULT_PRECIS,
        /*lfQuality*/ DEFAULT_QUALITY,
        /*lfPitchAndFamily*/
        (BYTE)((family_to_win32_family(this->family) << 4) | DEFAULT_PITCH),
        /*lfFaceName*/ {0},
    };
    const auto selected_wide = text_encoding::to_utf16(selected);
    wcsncpy(lf.lfFaceName, selected_wide.c_str(), FONT_NAME_MAX_LEN - 1);
    if (lf.lfFaceName[FONT_NAME_MAX_LEN - 2] >= 0xd800
        && lf.lfFaceName[FONT_NAME_MAX_LEN - 2] <= 0xdbff) {
        lf.lfFaceName[FONT_NAME_MAX_LEN - 2] = 0;
    }
    this->platform_font = CreateFontIndirectW(&lf);
    if (!this->platform_font) {
        return this->load_result;
    }
    HDC device = CreateCompatibleDC(nullptr);
    if (!device) {
        return this->load_result;
    }
    HGDIOBJ previous = SelectObject(device, this->platform_font);
    if (!previous || previous == HGDI_ERROR) {
        DeleteDC(device);
        return this->load_result;
    }
    wchar_t actual[LF_FACESIZE] = {};
    TEXTMETRICW metrics = {};
    if (GetTextFaceW(device, LF_FACESIZE, actual) > 0) {
        this->matched_name = text_encoding::from_utf16(actual);
        this->load_result =
            this->name.empty() ? FONT_LOAD_SUCCESS
            : ambiguous        ? FONT_LOAD_FAILURE
                               : font_name_match(this->name, this->matched_name).result;
        if (this->load_result == FONT_LOAD_SUCCESS) {
            if (!GetTextMetricsW(device, &metrics)) {
                this->load_result = FONT_LOAD_FAILURE;
            } else if (this->italic != bool(metrics.tmItalic)
                       || (this->weight != 0
                           && this->weight != uint32_t(metrics.tmWeight))
                       || (this->height > 0
                           && this->height
                                  != metrics.tmHeight - metrics.tmInternalLeading)
                       || (this->height < 0 && -this->height != metrics.tmHeight)) {
                this->load_result = FONT_LOAD_CLOSE_MATCH;
            }
        }
    }
    SelectObject(device, previous);
    DeleteDC(device);
    if (this->load_result != FONT_LOAD_SUCCESS) {
        log_warn(
            "Font %s: '%s' -> '%s'",
            this->load_result == FONT_LOAD_CLOSE_MATCH ? "close match" : "unavailable",
            this->name.c_str(),
            this->matched_name.c_str());
    }
    return this->load_result;
}

AVS_Font::~AVS_Font() {
    if (this->platform_font) {
        DeleteObject((HFONT)this->platform_font);
        this->platform_font = nullptr;
    }
}

struct TextPlatformContext {
    HDC device = nullptr;
    HBITMAP bitmap = nullptr;
    BITMAPINFO bm_info;
    RECT rect;
    HBITMAP previous_bitmap = nullptr;
    HFONT previous_font = nullptr;

    TextPlatformContext(size_t w, size_t h);
    ~TextPlatformContext();
};

TextPlatformContext::TextPlatformContext(size_t w, size_t h)
    : device(CreateCompatibleDC(nullptr)), bm_info() {
    HDC screen = GetDC(nullptr);
    if (screen) {
        this->bitmap = CreateCompatibleBitmap(screen, w, h);
        ReleaseDC(nullptr, screen);
    }
    this->previous_bitmap = (HBITMAP)SelectObject(this->device, this->bitmap);
    this->bm_info.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    this->bm_info.bmiHeader.biWidth = w;
    this->bm_info.bmiHeader.biHeight = h;
    this->bm_info.bmiHeader.biPlanes = 1;
    this->bm_info.bmiHeader.biBitCount = 32;
    this->bm_info.bmiHeader.biCompression = BI_RGB;
    this->rect.left = 0;
    this->rect.top = 0;
    this->rect.right = w;
    this->rect.bottom = h;
    SetBkMode(this->device, TRANSPARENT);
    SetBkColor(this->device, 0);
}

TextPlatformContext::~TextPlatformContext() {
    if (this->previous_bitmap) {
        SelectObject(this->device, this->previous_bitmap);
    }
    if (this->bitmap != nullptr) {
        DeleteObject(this->bitmap);
    }
    if (this->previous_font) {
        SelectObject(this->device, this->previous_font);
    }
    if (this->device != nullptr) {
        DeleteDC(this->device);
    }
}

AVS_Text::AVS_Text() {}
AVS_Text::~AVS_Text() { delete this->context; }

void AVS_Text::unregister_font() {
    if (this->context && this->context->previous_font) {
        SelectObject(this->context->device, this->context->previous_font);
        this->context->previous_font = nullptr;
    }
    this->last_font = nullptr;
}

bool AVS_Text::prepare_font(AVS_Font* font) {
    if (!font || !this->context || !this->context->device) {
        return false;
    }
    if (this->last_font != font) {
        this->unregister_font();
        font->load();
        if (!font->platform_font) {
            return false;
        }
        HGDIOBJ previous = SelectObject(this->context->device, font->platform_font);
        if (!previous || previous == HGDI_ERROR) {
            return false;
        }
        this->context->previous_font = (HFONT)previous;
        this->last_font = font;
    }
    return font->platform_font != nullptr;
}

void AVS_Text::get_text_render_size(std::string string,
                                    AVS_Font* font,
                                    size_t w,
                                    size_t h,
                                    size_t* out_w,
                                    size_t* out_h) {
    if (out_w) {
        *out_w = 0;
    }
    if (out_h) {
        *out_h = 0;
    }
    if (!this->context || this->last_h != h || this->last_w != w) {
        this->reset(w, h);
        this->last_w = w;
        this->last_h = h;
    }
    if (!this->prepare_font(font) || (!out_w && !out_h)) {
        return;
    }
    const auto wide = text_encoding::to_utf16(string);
    if (wide.size() > INT32_MAX) {
        return;
    }
    SIZE size = {0, 0};
    GetTextExtentPoint32W(this->context->device, wide.c_str(), int(wide.size()), &size);
    if (out_w) {
        *out_w = size.cx;
    }
    if (out_h) {
        *out_h = size.cy;
    }
}

#define RGB_TO_BGR(color) \
    (((color) & 0xff0000) >> 16 | ((color) & 0xff00) | ((color) & 0xff) << 16)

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
    if (string.empty() || buffer == nullptr || w == 0 || h == 0) {
        return;
    }
    if (!this->context || this->last_h != h || this->last_w != w) {
        this->reset(w, h);
        this->last_w = w;
        this->last_h = h;
    }
    if (!this->prepare_font(font)) {
        return;
    }

    auto device = this->context->device;
    auto bitmap = this->context->bitmap;
    auto bm_info = this->context->bm_info;
    auto rect = this->context->rect;
    rect.left += shift_x;
    rect.right += shift_x;
    rect.top += shift_y;
    rect.bottom += shift_y;

    const auto wide = text_encoding::to_utf16(string);
    if (wide.size() > INT32_MAX || border_size > INT32_MAX) {
        return;
    }
    const int alignment =
        valign_to_dt(v_align) | halign_to_dt(h_align) | DT_NOCLIP | DT_SINGLELINE;
    const auto draw = [&](int dx, int dy) {
        RECT shifted = rect;
        OffsetRect(&shifted, dx, dy);
        DrawTextW(device, wide.c_str(), int(wide.size()), &shifted, alignment);
    };
    SetDIBits(device, bitmap, 0, h, (void*)buffer, &bm_info, DIB_RGB_COLORS);
    SetTextColor(device, RGB_TO_BGR(border_color));
    const int size = int(border_size);
    if (border == TEXT_BORDER_OUTLINE) {
        for (const auto offset : {POINT{-1, -1},
                                  POINT{0, -1},
                                  POINT{1, -1},
                                  POINT{1, 0},
                                  POINT{1, 1},
                                  POINT{0, 1},
                                  POINT{-1, 1},
                                  POINT{-1, 0}}) {
            draw(offset.x * size, offset.y * size);
        }
    } else if (border == TEXT_BORDER_SHADOW) {
        draw(size, size);
    }
    SetTextColor(device, RGB_TO_BGR(color));
    draw(0, 0);
    GetDIBits(device, bitmap, 0, h, (void*)buffer, &bm_info, DIB_RGB_COLORS);
}

void AVS_Text::reset(size_t w, size_t h) {
    auto old_context = this->context;
    this->context = new TextPlatformContext(w, h);
    delete old_context;
    this->last_font = nullptr;
}
