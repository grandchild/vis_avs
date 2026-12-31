#include "e_texer2.h"
#include "e_texer2_helpers.h"

#include "avs_eelif.h"
#include "blend.h"
#include "files.h"
#include "image.h"
#include "instance.h"
#include "pixel_format.h"

#include "../util.h"

#include <algorithm>
#include <math.h>
#include <stdio.h>

constexpr Texer2_Example Texer2_Info::examples[];
constexpr Parameter Texer2_Info::parameters[];

std::vector<std::string> E_Texer2::filenames;
const char** E_Texer2::c_filenames;

void Texer2_Info::on_file_change(Effect* component,
                                 const Parameter*,
                                 const std::vector<int64_t>&) {
    E_Texer2* texer2 = (E_Texer2*)component;
    texer2->load_image();
}

void Texer2_Info::recompile(Effect* component,
                            const Parameter* parameter,
                            const std::vector<int64_t>&) {
    auto texer2 = (E_Texer2*)component;
    if (std::string("Init") == parameter->name) {
        texer2->code_init.need_recompile = true;
    } else if (std::string("Frame") == parameter->name) {
        texer2->code_frame.need_recompile = true;
    } else if (std::string("Beat") == parameter->name) {
        texer2->code_beat.need_recompile = true;
    } else if (std::string("Point") == parameter->name) {
        texer2->code_point.need_recompile = true;
    }
    texer2->recompile_if_needed();
}

void Texer2_Info::load_example(Effect* component,
                               const Parameter*,
                               const std::vector<int64_t>&) {
    auto texer2 = ((E_Texer2*)component);
    const Texer2_Example& to_load = texer2->info.examples[texer2->config.example];
    texer2->config.init = to_load.init;
    texer2->config.frame = to_load.frame;
    texer2->config.beat = to_load.beat;
    texer2->config.point = to_load.point;
    texer2->need_full_recompile();
    texer2->config.resize = to_load.resize;
    texer2->config.wrap = to_load.wrap;
    texer2->config.colorize = to_load.colorize;
}

const char* const* Texer2_Info::image_files(int64_t* length_out) {
    *length_out = E_Texer2::filenames.size();
    auto new_list = (const char**)malloc(E_Texer2::filenames.size() * sizeof(char*));
    for (size_t i = 0; i < E_Texer2::filenames.size(); i++) {
        new_list[i] = E_Texer2::filenames[i].c_str();
    }
    auto old_list = E_Texer2::c_filenames;
    E_Texer2::c_filenames = new_list;
    free(old_list);
    return E_Texer2::c_filenames;
}

Texer2_Config::Texer2_Config()
    : image(TEXER_II_DEFAULT_IMAGE_STRING),
      resize(Texer2_Info::examples[0].resize),
      wrap(Texer2_Info::examples[0].wrap),
      colorize(Texer2_Info::examples[0].colorize),
      init(Texer2_Info::examples[0].init),
      frame(Texer2_Info::examples[0].frame),
      beat(Texer2_Info::examples[0].beat),
      point(Texer2_Info::examples[0].point) {}

E_Texer2::E_Texer2(AVS_Instance* avs)
    : Programmable_Effect(avs),
      iw(0),
      ih(0),
      image_normal(NULL),
      image_flipped(NULL),
      image_mirrored(NULL),
      image_rot180(NULL),
      image_lock(lock_init()) {
    this->config.init.assign(this->info.examples[0].init);
    this->config.frame.assign(this->info.examples[0].frame);
    this->config.beat.assign(this->info.examples[0].beat);
    this->config.point.assign(this->info.examples[0].point);
    this->need_full_recompile();
    this->find_image_files();
    this->load_image();
}

E_Texer2::E_Texer2(const E_Texer2& other)
    : Programmable_Effect(other),
      iw(0),
      ih(0),
      image_normal(NULL),
      image_flipped(NULL),
      image_mirrored(NULL),
      image_rot180(NULL),
      image_lock(lock_init()) {
    lock_lock(other.image_lock);
    this->iw = other.iw;
    this->ih = other.ih;
    const size_t count = size_t(this->iw) * this->ih;
    if (count != 0) {
        this->image_normal = new pixel_rgb0_8[count];
        this->image_flipped = new pixel_rgb0_8[count];
        this->image_mirrored = new pixel_rgb0_8[count];
        this->image_rot180 = new pixel_rgb0_8[count];
        std::copy_n(other.image_normal, count, this->image_normal);
        std::copy_n(other.image_flipped, count, this->image_flipped);
        std::copy_n(other.image_mirrored, count, this->image_mirrored);
        std::copy_n(other.image_rot180, count, this->image_rot180);
    }
    lock_unlock(other.image_lock);
}

E_Texer2::~E_Texer2() {
    lock_lock(this->image_lock);
    if (this->image_normal) {
        this->delete_image();
    }
    lock_unlock(this->image_lock);
    lock_destroy(this->image_lock);
}

static void add_file_callback(const char* file, void* data) {
    ((E_Texer2*)data)->filenames.push_back(file);
}

void E_Texer2::find_image_files() {
    this->clear_image_files();
    this->filenames.push_back(TEXER_II_DEFAULT_IMAGE_STRING);
    const int num_extensions = 5;
    char* extensions[num_extensions] = {".bmp", ".png", ".jpg", ".jpeg", ".gif"};
    find_files_by_extensions(this->avs->base_path.c_str(),
                             extensions,
                             num_extensions,
                             add_file_callback,
                             this,
                             sizeof(*this),
                             /*recursive*/ false,
                             /*background*/ false);
}

void E_Texer2::clear_image_files() { this->filenames.clear(); }

void E_Texer2::delete_image() {
    delete[] this->image_normal;
    delete[] this->image_flipped;
    delete[] this->image_mirrored;
    delete[] this->image_rot180;
    this->image_normal = nullptr;
    this->image_flipped = nullptr;
    this->image_mirrored = nullptr;
    this->image_rot180 = nullptr;
    this->iw = 0;
    this->ih = 0;
}

extern unsigned char rawData[];  // example pic
void E_Texer2::load_image() {
    lock_lock(this->image_lock);
    if (this->image_normal) {
        this->delete_image();
    }
    if (this->config.image.empty()) {
        this->load_default_image();
        lock_unlock(this->image_lock);
        return;
    }
    char filename[MAX_PATH];
    int printed = snprintf(filename,
                           MAX_PATH,
                           "%s/%s",
                           this->avs->base_path.c_str(),
                           this->config.image.c_str());
    if (printed >= MAX_PATH) {
        filename[MAX_PATH - 1] = '\0';
    }
    AVS_Image* tmp_image = image_load(filename);
    if (tmp_image->data == NULL || tmp_image->w == 0 || tmp_image->h == 0
        || tmp_image->error != NULL) {
        image_free(tmp_image);
        this->load_default_image();
        lock_unlock(this->image_lock);
        return;
    }
    this->iw = tmp_image->w;
    this->ih = tmp_image->h;
    int image_size = this->ih * this->iw;
    this->image_normal = new pixel_rgb0_8[image_size];
    this->image_flipped = new pixel_rgb0_8[image_size];
    this->image_mirrored = new pixel_rgb0_8[image_size];
    this->image_rot180 = new pixel_rgb0_8[image_size];
    memcpy(this->image_normal, tmp_image->data, image_size * sizeof(pixel_rgb0_8));
    int y = 0;
    while (y < ih) {
        int x = 0;
        while (x < iw) {
            pixel_rgb0_8 value = this->image_normal[y * iw + x];
            this->image_flipped[(ih - y - 1) * iw + x] = value;
            this->image_mirrored[(y + 1) * iw - x - 1] = value;
            this->image_rot180[(ih - y) * iw - x - 1] = value;
            x++;
        }
        y++;
    }
    lock_unlock(this->image_lock);
    image_free(tmp_image);
}

void E_Texer2::load_default_image() {
    this->iw = 21;
    this->ih = 21;
    this->image_normal = new pixel_rgb0_8[this->iw * this->ih];
    this->image_flipped = new pixel_rgb0_8[this->iw * this->ih];
    this->image_mirrored = new pixel_rgb0_8[this->iw * this->ih];
    this->image_rot180 = new pixel_rgb0_8[this->iw * this->ih];
    for (int i = 0; i < this->iw * this->ih; ++i) {
        // the default image is symmetrical in all directions
        pixel_rgb0_8 pixel;
        memcpy(&pixel, &rawData[i * 3], sizeof(pixel));
        image_normal[i] = pixel;
        image_flipped[i] = pixel;
        image_mirrored[i] = pixel;
        image_rot180[i] = pixel;
    }
}

struct RECTi {
    int64_t left;
    int64_t top;
    int64_t right;
    int64_t bottom;
};

struct RECTf {
    double left;
    double top;
    double right;
    double bottom;
};

void E_Texer2::DrawParticle(int* framebuffer,
                            pixel_rgb0_8* texture,
                            int w,
                            int h,
                            double x,
                            double y,
                            double sizex,
                            double sizey,
                            unsigned int color) {
    if (framebuffer == nullptr || texture == nullptr || this->iw < 2 || this->ih < 2
        || w <= 0 || h <= 0 || !std::isfinite(x) || !std::isfinite(y)
        || !std::isfinite(sizex) || !std::isfinite(sizey)) {
        return;
    }
    const int stride = w;
    const int iw = this->iw - 1;
    const int ih = this->ih - 1;
    --w;
    --h;
    const unsigned mode = g_line_blend_mode & 0xff;
    const unsigned alpha = (g_line_blend_mode >> 8) & 0xff;
    if (mode > BLEND_MINIMUM) {
        return;
    }
    double x0 = 0.0;
    double y0 = 0.0;
    if (this->config.resize) {
        RECTf r;
        r.left = -iw * .5 * sizex + 0.5 + (x * .5 + .5) * w;
        r.top = -ih * .5 * sizey + 0.5 + (y * .5 + .5) * h;
        r.right = (iw - 1) * .5 * sizex + 0.5 + (x * .5 + .5) * w;
        r.bottom = (ih - 1) * .5 * sizey + 0.5 + (y * .5 + .5) * h;
        if (!(r.right > r.left) || !(r.bottom > r.top) || !std::isfinite(r.left)
            || !std::isfinite(r.top) || !std::isfinite(r.right)
            || !std::isfinite(r.bottom)) {
            return;
        }
        RECTi r2{RoundToInt(r.left),
                 RoundToInt(r.top),
                 RoundToInt(r.right),
                 RoundToInt(r.bottom)};
        if (r2.right < 0 || r2.left > w || r2.bottom < 0 || r2.top > h) {
            return;
        }
        x0 = (0.5 - Fractional(r.left + 0.5)) / (r.right - r.left);
        y0 = (0.5 - Fractional(r.top + 0.5)) / (r.bottom - r.top);
        if (r.left < 0.0) {
            x0 = -r.left / (r.right - r.left);
            r2.left = 0;
        }
        if (r.top < 0.0) {
            y0 = -r.top / (r.bottom - r.top);
            r2.top = 0;
        }
        if (r.right > w) {
            r2.right = w;
        }
        if (r.bottom > h) {
            r2.bottom = h;
        }
        const double fx0 = x0 * iw;
        const double fy0 = y0 * ih;
        int cx0 = RoundToInt(fx0);
        int cy0 = RoundToInt(fy0);
        const uint32_t dx =
            65535u - uint32_t(FloorToInt((.5f - (fx0 - cx0)) * 65536.0));
        const uint32_t dy =
            65535u - uint32_t(FloorToInt((.5f - (fy0 - cy0)) * 65536.0));
        const double scx = (iw - 1) / (r.right - r.left + 1);
        const double scy = (ih - 1) / (r.bottom - r.top + 1);
        const int sdx = FloorToInt(scx * 65536.0);
        const int sdy = FloorToInt(scy * 65536.0);
        cx0 = int32_t((uint32_t(cx0) << 16) + uint32_t(dx));
        cy0 = int32_t((uint32_t(cy0) << 16) + uint32_t(dy));
        if (cx0 < 0) {
            cx0 = int32_t(uint32_t(cx0) + uint32_t(sdx));
            ++r2.left;
        }
        if (cy0 < 0) {
            cy0 = int32_t(uint32_t(cy0) + uint32_t(sdy));
            ++r2.top;
        }
        if (r2.right <= r2.left || r2.bottom <= r2.top) {
            return;
        }
        uint32_t cy = uint32_t(cy0);
        for (int py = r2.top; py <= r2.bottom; ++py, cy += uint32_t(sdy)) {
            uint32_t cx = uint32_t(cx0);
            uint32_t* out = (uint32_t*)framebuffer + size_t(py) * stride + r2.left;
            for (int px = r2.left; px <= r2.right; ++px, cx += uint32_t(sdx), ++out) {
                if ((cx >> 16) >= unsigned(iw) || (cy >> 16) >= unsigned(ih)) {
                    continue;
                }
                const uint32_t* in = texture + size_t(cy >> 16) * this->iw + (cx >> 16);
                const uint32_t sample = texer2_sample(in, this->iw, cx >> 8, cy >> 8);
                *out = texer2_blend(sample, *out, color, mode, alpha, true, true);
            }
        }
    } else {
        RECTi r;
        r.left = int64_t(RoundToInt((x * .5f + .5f) * w)) - iw / 2;
        r.top = int64_t(RoundToInt((y * .5f + .5f) * h)) - ih / 2;
        r.right = r.left + iw - 1;
        r.bottom = r.top + ih - 1;
        RECTi r2 = r;
        if (r2.right < 0 || r2.left > w || r2.bottom < 0 || r2.top > h) {
            return;
        }
        if (r.left < 0) {
            x0 = -double(r.left) / (r.right - r.left);
            r2.left = 0;
        }
        if (r.top < 0) {
            y0 = -double(r.top) / (r.bottom - r.top);
            r2.top = 0;
        }
        if (r.right > w) {
            r2.right = w;
        }
        if (r.bottom > h) {
            r2.bottom = h;
        }
        if (r2.right <= r2.left || r2.bottom <= r2.top) {
            return;
        }
        const int cx0 = RoundToInt(x0 * iw);
        int ty = RoundToInt(y0 * ih);
        const size_t count = size_t(r2.right - r2.left) + 1;
        if (cx0 < 0 || size_t(cx0) + count > size_t(this->iw)) {
            return;
        }
        for (int py = r2.top; py <= r2.bottom; ++py, ++ty) {
            if (ty < 0 || ty >= this->ih) {
                continue;
            }
            texer2_blend_row(texture + size_t(ty) * this->iw + cx0,
                             (uint32_t*)framebuffer + size_t(py) * stride + r2.left,
                             count,
                             color,
                             mode,
                             alpha,
                             this->config.colorize);
        }
    }
}

inline double wrap_diff_to_plusminus1(double x) { return round(x / 2.0) * 2.0; }

/* For AVS 2.81d compatibility. Texer2 v1.0 only wrapped once. */
inline double wrap_once_diff_to_plusminus1(double x) {
    return (x > 1.0) ? +2.0 : (x < -1.0 ? -2.0 : 0.0);
}

bool overlaps_edge(double wrapped_coord,
                   double img_size,
                   int img_size_px,
                   int screen_size_px) {
    double abs_wrapped_coord = fabs(wrapped_coord);
    // a /2 seems missing, but screen has size 2, hence /2(half) *2(screen size) => *1
    // image pixel size needs reduction by one pixel
    double rel_size_half = img_size * (img_size_px - 1) / screen_size_px;
    return ((abs_wrapped_coord + rel_size_half) > 1.0)
           && ((abs_wrapped_coord - rel_size_half) < 1.0);
}

int E_Texer2::render(char visdata[2][2][576],
                     int is_beat,
                     int* framebuffer,
                     int*,
                     int w,
                     int h) {
    this->recompile_if_needed();
    this->init_variables(w, h, is_beat, this->iw, this->ih);
    if (this->need_init || (is_beat & 0x80000000)) {
        *this->vars.n = 0.0f;
        this->code_init.exec(visdata);
        this->need_init = false;
    }
    this->code_frame.exec(visdata);
    if ((is_beat & 0x00000001)) {
        this->code_beat.exec(visdata);
    }
    int n = RoundToInt((double)*this->vars.n);
    n = max(0, min(65536, n));

    if (n <= 0) {
        return 0;
    }

    lock_lock(this->image_lock);
    double step = 1.0 / (n - 1);
    double i = 0.0;
    for (int j = 0; j < n; ++j) {
        *this->vars.i = i;
        *this->vars.skip = 0.0;
        *this->vars.v =
            ((int)visdata[1][0][j * 575 / n] + (int)visdata[1][1][j * 575 / n]) / 256.0;
        i += step;

        this->code_point.exec(visdata);

        if (*this->vars.skip != 0.0) {
            continue;
        }

        double szx = fabs(*this->vars.sizex);
        double szy = fabs(*this->vars.sizey);

        // TODO [bugfix]: really large images would be clipped while still
        // potentially visible, should be relative to image size
        if ((szx <= .01) || (szy <= .01)) {
            continue;
        }
        unsigned int color =
            min(255, max(0, RoundToInt(255.0f * (double)*this->vars.blue)));
        color |= min(255, max(0, RoundToInt(255.0f * (double)*this->vars.green))) << 8;
        color |= min(255, max(0, RoundToInt(255.0f * (double)*this->vars.red))) << 16;

        if (!this->config.colorize) {
            color = 0xFFFFFF;
        }

        pixel_rgb0_8* texture = this->image_normal;
        if (*this->vars.sizex < 0 && *this->vars.sizey > 0) {
            texture = this->image_mirrored;
        } else if (*this->vars.sizex > 0 && *this->vars.sizey < 0) {
            texture = this->image_flipped;
        } else if (*this->vars.sizex < 0 && *this->vars.sizey < 0) {
            texture = this->image_rot180;
        }

        double x = *this->vars.x;
        double y = *this->vars.y;
        if (this->config.wrap) {
            bool overlaps_x, overlaps_y;
            if (this->config.version == TEXER_II_VERSION_V2_81D) {
                /* Wrap only once (when crossing +/-1, not when crossing +/-3 etc. */
                x -= wrap_once_diff_to_plusminus1(*this->vars.x);
                y -= wrap_once_diff_to_plusminus1(*this->vars.y);
                overlaps_x = overlaps_edge(*this->vars.x, szx, this->iw, w);
                overlaps_y = overlaps_edge(*this->vars.y, szy, this->ih, h);
            } else {
                x = *this->vars.x - wrap_diff_to_plusminus1(*this->vars.x);
                y = *this->vars.y - wrap_diff_to_plusminus1(*this->vars.y);
                overlaps_x = overlaps_edge(x, szx, this->iw, w);
                overlaps_y = overlaps_edge(y, szy, this->ih, h);
            }
            double sign_x2 = x > 0 ? 2.0 : -2.0;
            double sign_y2 = y > 0 ? 2.0 : -2.0;
            if (overlaps_x) {
                DrawParticle(
                    framebuffer, texture, w, h, x - sign_x2, y, szx, szy, color);
            }
            if (overlaps_y) {
                DrawParticle(
                    framebuffer, texture, w, h, x, y - sign_y2, szx, szy, color);
            }
            if (overlaps_x && overlaps_y) {
                DrawParticle(framebuffer,
                             texture,
                             w,
                             h,
                             x - sign_x2,
                             y - sign_y2,
                             szx,
                             szy,
                             color);
            }
        }
        DrawParticle(framebuffer, texture, w, h, x, y, szx, szy, color);
    }
    lock_unlock(this->image_lock);
    return 0;
}

void Texer2_Vars::register_(void* vm_context) {
    this->n = NSEEL_VM_regvar(vm_context, "n");
    this->i = NSEEL_VM_regvar(vm_context, "i");
    this->x = NSEEL_VM_regvar(vm_context, "x");
    this->y = NSEEL_VM_regvar(vm_context, "y");
    this->v = NSEEL_VM_regvar(vm_context, "v");
    this->b = NSEEL_VM_regvar(vm_context, "b");
    this->w = NSEEL_VM_regvar(vm_context, "w");
    this->h = NSEEL_VM_regvar(vm_context, "h");
    this->iw = NSEEL_VM_regvar(vm_context, "iw");
    this->ih = NSEEL_VM_regvar(vm_context, "ih");
    this->sizex = NSEEL_VM_regvar(vm_context, "sizex");
    this->sizey = NSEEL_VM_regvar(vm_context, "sizey");
    this->red = NSEEL_VM_regvar(vm_context, "red");
    this->green = NSEEL_VM_regvar(vm_context, "green");
    this->blue = NSEEL_VM_regvar(vm_context, "blue");
    this->skip = NSEEL_VM_regvar(vm_context, "skip");
}

void Texer2_Vars::init(int w, int h, int is_beat, va_list extra_args) {
    *this->i = 0.0f;
    *this->x = 0.0f;
    *this->y = 0.0f;
    *this->v = 0.0f;
    *this->w = w;
    *this->h = h;
    *this->b = is_beat ? 1.0f : 0.0f;
    *this->iw = va_arg(extra_args, int);
    *this->ih = va_arg(extra_args, int);
    *this->sizex = 1.0f;
    *this->sizey = 1.0f;
    *this->red = 1.0f;
    *this->green = 1.0f;
    *this->blue = 1.0f;
    *this->skip = 0.0f;
}

void E_Texer2::on_load() {
    this->need_full_recompile();
    this->load_image();
}

void E_Texer2::load_legacy(unsigned char* data, int len) {
    char* str_data = (char*)data;
    int pos = 0;
    this->config.version = *(int32_t*)&data[pos];
    if (this->config.version < TEXER_II_VERSION_V2_81D
        || this->config.version > TEXER_II_VERSION_CURRENT) {
        // If the version value is not in the known set, assume an old preset version.
        this->config.version = TEXER_II_VERSION_V2_81D;
    }
    pos += 4;
    string_nt_load_legacy(&str_data[pos], this->config.image, LEGACY_SAVE_PATH_LEN);
    if (this->config.image.empty()) {
        this->config.image = TEXER_II_DEFAULT_IMAGE_STRING;
    }
    pos += LEGACY_SAVE_PATH_LEN;
    this->config.resize = *(int32_t*)&data[pos];
    pos += 4;
    this->config.wrap = *(int32_t*)&data[pos];
    pos += 4;
    this->config.colorize = *(int32_t*)&data[pos];
    pos += 4;
    pos += 4;  // unused 4 bytes
    pos += this->string_load_legacy(&str_data[pos], this->config.init, len - pos);
    pos += this->string_load_legacy(&str_data[pos], this->config.frame, len - pos);
    pos += this->string_load_legacy(&str_data[pos], this->config.beat, len - pos);
    pos += this->string_load_legacy(&str_data[pos], this->config.point, len - pos);
    this->need_full_recompile();
    this->load_image();
}

int E_Texer2::save_legacy(unsigned char* data) {
    char* str_data = (char*)data;
    int pos = 0;
    *(int32_t*)&data[pos] = this->config.version;
    pos += 4;
    uint32_t str_len = 0;
    if (this->config.image != TEXER_II_DEFAULT_IMAGE_STRING) {
        str_len = string_nt_save_legacy(
            this->config.image, &str_data[pos], LEGACY_SAVE_PATH_LEN);
    }
    memset(&str_data[pos + str_len], '\0', LEGACY_SAVE_PATH_LEN - str_len);
    pos += LEGACY_SAVE_PATH_LEN;
    *(int32_t*)&data[pos] = this->config.resize;
    pos += 4;
    *(int32_t*)&data[pos] = this->config.wrap;
    pos += 4;
    *(int32_t*)&data[pos] = this->config.colorize;
    pos += 4;
    *(int32_t*)&data[pos] = 0;  // unused 4 bytes
    pos += 4;
    pos += this->string_save_legacy(
        this->config.init, &str_data[pos], MAX_CODE_LEN - 1 - pos);
    pos += this->string_save_legacy(
        this->config.frame, &str_data[pos], MAX_CODE_LEN - 1 - pos);
    pos += this->string_save_legacy(
        this->config.beat, &str_data[pos], MAX_CODE_LEN - 1 - pos);
    pos += this->string_save_legacy(
        this->config.point, &str_data[pos], MAX_CODE_LEN - 1 - pos);
    return pos;
}

Effect_Info* create_Texer2_Info() { return new Texer2_Info(); }
Effect* create_Texer2(AVS_Instance* avs) { return new E_Texer2(avs); }
void set_Texer2_desc(char* desc) { E_Texer2::set_desc(desc); }
