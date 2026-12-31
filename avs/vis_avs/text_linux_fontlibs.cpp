#include "text_linux_fontlibs.h"

bool LibFreetype::load_dlib() {
    if (LibFreetype::libfreetype != NULL) {
        return true;
    }
    LOAD_LIB(LibFreetype, freetype, ".so.6");
    LOAD_FUNC(LibFreetype, libfreetype, FT, Init_FreeType);
    LOAD_FUNC(LibFreetype, libfreetype, FT, Done_FreeType);
    LOAD_FUNC(LibFreetype, libfreetype, FT, New_Face);
    LOAD_FUNC(LibFreetype, libfreetype, FT, Done_Face);
    LOAD_FUNC(LibFreetype, libfreetype, FT, Set_Pixel_Sizes);
    LOAD_FUNC(LibFreetype, libfreetype, FT, Select_Size);
    LOAD_FUNC(LibFreetype, libfreetype, FT, Select_Charmap);
    LOAD_FUNC(LibFreetype, libfreetype, FT, Set_Charmap);
    LOAD_FUNC(LibFreetype, libfreetype, FT, Load_Char);
    LOAD_FUNC(LibFreetype, libfreetype, FT, Get_Sfnt_Table);
    LOAD_FUNC(LibFreetype, libfreetype, FT, GlyphSlot_Embolden);
    LOAD_FUNC(LibFreetype, libfreetype, FT, GlyphSlot_Oblique);
    LOAD_FUNC(LibFreetype, libfreetype, FT, Render_Glyph);
    return true;
}

bool LibFreetype::init_if_needed() {
    if (this->loaded && !this->ft) {
        if (Init_FreeType(&this->ft)) {
            this->ft = nullptr;
        }
    }
    return this->loaded && this->ft != nullptr;
}
void LibFreetype::free() {
    if (this->ft) {
        this->Done_FreeType(this->ft);
        this->ft = nullptr;
    }
}

FT_Library LibFreetype::ft = nullptr;
std::string LibFreetype::load_error;
dlib_t* LibFreetype::libfreetype = nullptr;
DEFINE_FUNC(LibFreetype, FT, Init_FreeType);
DEFINE_FUNC(LibFreetype, FT, Done_FreeType);
DEFINE_FUNC(LibFreetype, FT, New_Face);
DEFINE_FUNC(LibFreetype, FT, Done_Face);
DEFINE_FUNC(LibFreetype, FT, Set_Pixel_Sizes);
DEFINE_FUNC(LibFreetype, FT, Select_Size);
DEFINE_FUNC(LibFreetype, FT, Select_Charmap);
DEFINE_FUNC(LibFreetype, FT, Set_Charmap);
DEFINE_FUNC(LibFreetype, FT, Load_Char);
DEFINE_FUNC(LibFreetype, FT, Get_Sfnt_Table);
DEFINE_FUNC(LibFreetype, FT, GlyphSlot_Embolden);
DEFINE_FUNC(LibFreetype, FT, GlyphSlot_Oblique);
DEFINE_FUNC(LibFreetype, FT, Render_Glyph);

bool LibFontconfig::load_dlib() {
    if (LibFontconfig::libfontconfig != NULL) {
        return true;
    }
    LOAD_LIB(LibFontconfig, fontconfig, ".so.1");
    LOADFUNC(LibFontconfig, libfontconfig, Fc, InitLoadConfigAndFonts);
    LOADFUNC(LibFontconfig, libfontconfig, Fc, ConfigDestroy);
    LOADFUNC(LibFontconfig, libfontconfig, Fc, Fini);
    LOADFUNC(LibFontconfig, libfontconfig, Fc, PatternCreate);
    LOADFUNC(LibFontconfig, libfontconfig, Fc, PatternDestroy);
    LOADFUNC(LibFontconfig, libfontconfig, Fc, PatternAddString);
    LOADFUNC(LibFontconfig, libfontconfig, Fc, PatternAddInteger);
    LOADFUNC(LibFontconfig, libfontconfig, Fc, PatternGetString);
    LOADFUNC(LibFontconfig, libfontconfig, Fc, PatternGetInteger);
    LOADFUNC(LibFontconfig, libfontconfig, Fc, ConfigSubstitute);
    LOADFUNC(LibFontconfig, libfontconfig, Fc, DefaultSubstitute);
    LOADFUNC(LibFontconfig, libfontconfig, Fc, FontMatch);
    LOADFUNC(LibFontconfig, libfontconfig, Fc, ObjectSetBuild);
    LOADFUNC(LibFontconfig, libfontconfig, Fc, ObjectSetDestroy);
    LOADFUNC(LibFontconfig, libfontconfig, Fc, FontList);
    LOADFUNC(LibFontconfig, libfontconfig, Fc, FontSetDestroy);
    return true;
}

bool LibFontconfig::init_if_needed() {
    if (this->loaded && !this->fc) {
        this->fc = this->InitLoadConfigAndFonts();
    }
    return this->loaded && this->fc != nullptr;
}
void LibFontconfig::free() {
    if (this->fc) {
        this->ConfigDestroy(this->fc);
        this->Fini();
        this->fc = nullptr;
    }
}

FcConfig* LibFontconfig::fc = nullptr;
std::string LibFontconfig::load_error;
dlib_t* LibFontconfig::libfontconfig = nullptr;
DEFINEFUNC(LibFontconfig, Fc, InitLoadConfigAndFonts);
DEFINEFUNC(LibFontconfig, Fc, ConfigDestroy);
DEFINEFUNC(LibFontconfig, Fc, Fini);
DEFINEFUNC(LibFontconfig, Fc, PatternCreate);
DEFINEFUNC(LibFontconfig, Fc, PatternDestroy);
DEFINEFUNC(LibFontconfig, Fc, PatternAddString);
DEFINEFUNC(LibFontconfig, Fc, PatternAddInteger);
DEFINEFUNC(LibFontconfig, Fc, PatternGetString);
DEFINEFUNC(LibFontconfig, Fc, PatternGetInteger);
DEFINEFUNC(LibFontconfig, Fc, ConfigSubstitute);
DEFINEFUNC(LibFontconfig, Fc, DefaultSubstitute);
DEFINEFUNC(LibFontconfig, Fc, FontMatch);
DEFINEFUNC(LibFontconfig, Fc, ObjectSetBuild);
DEFINEFUNC(LibFontconfig, Fc, ObjectSetDestroy);
DEFINEFUNC(LibFontconfig, Fc, FontList);
DEFINEFUNC(LibFontconfig, Fc, FontSetDestroy);
