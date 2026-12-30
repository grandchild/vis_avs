// convolution filter
// copyright tom holden, 2002
// mail: cfp@myrealbox.com

#include "e_convolution.h"

#include "constants.h"
#include "convolution.h"

#include <cstdio>
#include <cstring>

#define GET_INT()                                                \
    int32_t(uint32_t(data[pos]) | (uint32_t(data[pos + 1]) << 8) \
            | (uint32_t(data[pos + 2]) << 16) | (uint32_t(data[pos + 3]) << 24))

#define PUT_INT(y)                             \
    data[pos] = uint32_t(y) & 255;             \
    data[pos + 1] = (uint32_t(y) >> 8) & 255;  \
    data[pos + 2] = (uint32_t(y) >> 16) & 255; \
    data[pos + 3] = (uint32_t(y) >> 24) & 255

constexpr Parameter Convolution_Info::kernel_params[];
constexpr Parameter Convolution_Info::parameters[];

void Convolution_Info::update_kernel(Effect* component,
                                     const Parameter*,
                                     const std::vector<int64_t>&) {
    ((E_Convolution*)component)->on_update_kernel();
}

void Convolution_Info::on_wrap_or_absolute_change(Effect* component,
                                                  const Parameter* parameter,
                                                  const std::vector<int64_t>&) {
    ((E_Convolution*)component)
        ->check_mutually_exclusive_abs_wrap(std::string("Wrap") == parameter->name);
    Convolution_Info::update_kernel(component, nullptr, {});
}

void Convolution_Info::on_scale_change(Effect* component,
                                       const Parameter*,
                                       const std::vector<int64_t>&) {
    ((E_Convolution*)component)->check_scale_not_zero();
    Convolution_Info::update_kernel(component, nullptr, {});
}

void Convolution_Info::autoscale(Effect* component,
                                 const Parameter*,
                                 const std::vector<int64_t>&) {
    ((E_Convolution*)component)->autoscale();
}

void Convolution_Info::kernel_clear(Effect* component,
                                    const Parameter*,
                                    const std::vector<int64_t>&) {
    ((E_Convolution*)component)->kernel_clear();
}

void Convolution_Info::kernel_save(Effect* component,
                                   const Parameter*,
                                   const std::vector<int64_t>&) {
    ((E_Convolution*)component)->kernel_save();
}

void Convolution_Info::kernel_load(Effect* component,
                                   const Parameter*,
                                   const std::vector<int64_t>&) {
    ((E_Convolution*)component)->kernel_load();
}

E_Convolution::E_Convolution(AVS_Instance* avs) : Configurable_Effect(avs) {
    this->config.scale = 1;
}

void E_Convolution::on_update_kernel() { this->kernel.reset(); }

void E_Convolution::check_scale_not_zero() {
    if (this->config.scale == 0) {
        this->config.scale = 1;
    }
}

void E_Convolution::check_mutually_exclusive_abs_wrap(bool wrap_changed_last) {
    if (this->config.wrap && this->config.absolute) {
        if (wrap_changed_last) {
            this->config.absolute = false;
        } else {
            this->config.wrap = false;
        }
    }
}

void E_Convolution::autoscale() {
    uint64_t sum = uint64_t(this->config.bias);
    for (const auto& value : this->config.kernel) {
        sum += uint64_t(value.value);
    }
    if (this->config.two_pass) {
        sum *= 2;
    }
    this->config.scale = sum == 0 ? 1 : int64_t(sum);
    this->on_update_kernel();
}

void E_Convolution::kernel_clear() {
    for (size_t i = 0; i < this->config.kernel.size(); ++i) {
        this->config.kernel[i].value = i == CONVO_KERNEL_SIZE / 2 ? 1 : 0;
    }
    this->config.wrap = false;
    this->config.absolute = false;
    this->config.two_pass = false;
    this->config.bias = 0;
    this->config.scale = 1;
    this->on_update_kernel();
}

int E_Convolution::render(char[2][2][576],
                          int,
                          int* framebuffer,
                          int* fbout,
                          int w,
                          int h) {
    if (w <= 0 || h <= 0 || framebuffer == nullptr || fbout == nullptr
        || size_t(h) > size_t(PTRDIFF_MAX) / sizeof(uint32_t) / size_t(w)) {
        return 0;
    }
    if (!this->kernel) {
        Convolution_Kernel::Samples values{};
        for (size_t i = 0; i < std::min(values.size(), this->config.kernel.size());
             ++i) {
            values[i] = this->config.kernel[i].value;
        }
        this->kernel = std::make_shared<Convolution_Kernel>(values,
                                                            this->config.bias,
                                                            this->config.scale,
                                                            this->config.absolute,
                                                            this->config.wrap,
                                                            this->config.two_pass);
    }
    auto source = (const uint32_t*)framebuffer;
    auto destination = (uint32_t*)(this->kernel->separate ? fbout : framebuffer);
    const int last_row = h >= 5 ? h - 2 : h - 1;
    for (int y = 0; y < h; ++y) {
        const uint32_t* rows[CONVO_KERNEL_DIM];
        for (int i = 0; i < CONVO_KERNEL_DIM; ++i) {
            const ptrdiff_t row = std::max<ptrdiff_t>(
                0, std::min<ptrdiff_t>(ptrdiff_t(y) + i - 3, last_row));
            rows[i] = source + row * w;
        }
        for (int x = 0; x < w; ++x) {
            // The old final three column bodies excluded the last source column.
            const int last_column = w >= 7 && x >= w - 3 ? w - 2 : w - 1;
            ptrdiff_t columns[CONVO_KERNEL_DIM];
            for (int i = 0; i < CONVO_KERNEL_DIM; ++i) {
                columns[i] =
                    std::max<ptrdiff_t>(
                        0, std::min<ptrdiff_t>(ptrdiff_t(x) + i - 3, last_column))
                    * sizeof(uint32_t);
            }
            *destination++ = this->kernel->pixel(rows, columns);
        }
    }
    return this->kernel->separate ? 1 : 0;
}

void E_Convolution::kernel_save() {
    std::unique_ptr<FILE, int (*)(FILE*)> file(
        fopen(this->config.save_file.c_str(), "wb"), fclose);
    if (!file) {
        return;
    }
    std::vector<uint8_t> data(CONVO_FILE_STATIC_SIZE + this->config.save_file.size());
    const int length = this->save_legacy(data.data());
    if (length >= 0 && size_t(length) == data.size()) {
        fwrite(data.data(), data.size(), 1, file.get());
    }
}

void E_Convolution::kernel_load() {
    std::unique_ptr<FILE, int (*)(FILE*)> file(
        fopen(this->config.save_file.c_str(), "rb"), fclose);
    if (!file) {
        return;
    }
    std::vector<uint8_t> content(CONVO_FILE_STATIC_SIZE + LEGACY_SAVE_PATH_LEN);
    const size_t length = fread(content.data(), 1, content.size(), file.get());
    if (length != 0 && !ferror(file.get())) {
        this->load_legacy(content.data(), int(length));
    }
}

void E_Convolution::on_load() { this->on_update_kernel(); }

void E_Convolution::load_legacy(unsigned char* data, int len) {
    if (data == nullptr || len < 0) {
        return;
    }
    int pos = 0;
    if (len - pos >= 4) {
        this->enabled = GET_INT() == 1;
        pos += 4;
    }
    if (len - pos >= 4) {
        this->config.wrap = GET_INT() == 1;
        pos += 4;
    }
    if (len - pos >= 4) {
        this->config.absolute = GET_INT() == 1;
        pos += 4;
    }
    if (len - pos >= 4) {
        this->config.two_pass = GET_INT() == 1;
        pos += 4;
    }
    this->config.kernel.resize(CONVO_KERNEL_SIZE);
    for (int i = 0; i < CONVO_KERNEL_SIZE; i++) {
        if (len - pos >= 4) {
            this->config.kernel[i].value = GET_INT();
            pos += 4;
        }
    }
    if (len - pos >= 4) {
        this->config.bias = GET_INT();
        pos += 4;
    }
    if (len - pos >= 4) {
        this->config.scale = GET_INT();
        pos += 4;
    }
    this->check_scale_not_zero();
    this->on_update_kernel();
    if (this->config.save_file.empty()) {
        this->config.save_file.assign((const char*)data + pos, size_t(len - pos));
    }
}

int E_Convolution::save_legacy(unsigned char* data) {
    int pos = 0;
    PUT_INT((int)this->enabled);
    pos += 4;
    PUT_INT((int)this->config.wrap);
    pos += 4;
    PUT_INT((int)this->config.absolute);
    pos += 4;
    PUT_INT((int)this->config.two_pass);
    pos += 4;
    for (size_t i = 0; i < CONVO_KERNEL_SIZE; i++) {
        const int64_t value =
            i < this->config.kernel.size() ? this->config.kernel[i].value : 0;
        PUT_INT(value);
        pos += 4;
    }
    PUT_INT(this->config.bias);
    pos += 4;
    PUT_INT(this->config.scale);
    pos += 4;

    memcpy(data + pos, this->config.save_file.data(), this->config.save_file.size());
    return pos + int(this->config.save_file.size());
}

Effect_Info* create_Convolution_Info() { return new Convolution_Info(); }
Effect* create_Convolution(AVS_Instance* avs) { return new E_Convolution(avs); }
void set_Convolution_desc(char* desc) { E_Convolution::set_desc(desc); }
