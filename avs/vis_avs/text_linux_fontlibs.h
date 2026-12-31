#pragma once

#ifndef __linux__
#error This header should not be included in non-Linux builds
#endif

#include "../optional_lib_helper.h"
#include "../platform.h"

#include <ft2build.h>
#include <string>
#include FT_FREETYPE_H
#include FT_TRUETYPE_TABLES_H
#include FT_SYNTHESIS_H
#include <fontconfig/fontconfig.h>

struct LibFreetype {
    bool loaded;
    static FT_Library ft;

    LibFreetype() : loaded(load_dlib()) { this->init_if_needed(); }
    // TODO [feature][bug]: avs_register_exit_cleanup(this->unload_dlib);

    static std::string load_error;
    static dlib_t* libfreetype;
    static decltype(&FT_Init_FreeType) Init_FreeType;
    static decltype(&FT_Done_FreeType) Done_FreeType;
    static decltype(&FT_New_Face) New_Face;
    static decltype(&FT_Done_Face) Done_Face;
    static decltype(&FT_Set_Pixel_Sizes) Set_Pixel_Sizes;
    static decltype(&FT_Select_Size) Select_Size;
    static decltype(&FT_Select_Charmap) Select_Charmap;
    static decltype(&FT_Set_Charmap) Set_Charmap;
    static decltype(&FT_Load_Char) Load_Char;
    static decltype(&FT_Get_Sfnt_Table) Get_Sfnt_Table;
    static decltype(&FT_GlyphSlot_Embolden) GlyphSlot_Embolden;
    static decltype(&FT_GlyphSlot_Oblique) GlyphSlot_Oblique;
    static decltype(&FT_Render_Glyph) Render_Glyph;

    static bool load_dlib();
    bool init_if_needed();
    void free();
};

struct LibFontconfig {
    bool loaded;
    static FcConfig* fc;

    LibFontconfig() : loaded(load_dlib()) { this->init_if_needed(); }
    // TODO [feature][bug]: avs_register_exit_cleanup(this->unload_dlib);

    static std::string load_error;
    static dlib_t* libfontconfig;
    static decltype(&FcInitLoadConfigAndFonts) InitLoadConfigAndFonts;
    static decltype(&FcConfigDestroy) ConfigDestroy;
    static decltype(&FcFini) Fini;
    static decltype(&FcPatternCreate) PatternCreate;
    static decltype(&FcPatternDestroy) PatternDestroy;
    static decltype(&FcPatternAddString) PatternAddString;
    static decltype(&FcPatternAddInteger) PatternAddInteger;
    static decltype(&FcPatternGetString) PatternGetString;
    static decltype(&FcPatternGetInteger) PatternGetInteger;
    static decltype(&FcConfigSubstitute) ConfigSubstitute;
    static decltype(&FcDefaultSubstitute) DefaultSubstitute;
    static decltype(&FcFontMatch) FontMatch;
    static decltype(&FcObjectSetBuild) ObjectSetBuild;
    static decltype(&FcObjectSetDestroy) ObjectSetDestroy;
    static decltype(&FcFontList) FontList;
    static decltype(&FcFontSetDestroy) FontSetDestroy;

    static bool load_dlib();
    bool init_if_needed();
    void free();
};
