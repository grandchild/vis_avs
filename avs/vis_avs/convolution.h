#pragma once

#include <algorithm>
#include <array>
#include <cstddef>
#include <cstdint>
#include <memory>
#include <vector>

#if !defined(AVS_CONVOLUTION_NO_JIT)         \
    && (defined(__SSE2__) || defined(_M_X64) \
        || (defined(_M_IX86_FP) && _M_IX86_FP >= 2))
#define AVS_CONVOLUTION_JIT
#define XBYAK_NO_EXCEPTION
#include "../3rdparty/xbyak.h"
#endif

struct Convolution_Kernel {
    struct Tap {
        size_t row;
        size_t column;
        uint16_t factor;
    };
    using Samples = std::array<int64_t, 49>;
    using Pixel_Function = uint32_t (*)(const uint32_t* const*, const ptrdiff_t*);

    std::array<std::array<std::vector<Tap>, 2>, 2> taps;
    std::array<bool, 2> saturating{};
    uint32_t divisor;
    bool absolute;
    bool wrap;
    bool two_pass;
    bool separate = false;
    Pixel_Function compiled = nullptr;

    static uint64_t magnitude(int64_t value) {
        return value < 0 ? uint64_t(0) - uint64_t(value) : uint64_t(value);
    }
    static bool power_of_two(uint32_t value) {
        return value != 0 && (value & (value - 1)) == 0;
    }
    static uint16_t add(uint16_t a, uint16_t b, bool saturate) {
        const uint32_t sum = uint32_t(a) + b;
        return uint16_t(saturate ? std::min(sum, uint32_t(UINT16_MAX)) : sum);
    }
    static int signed_word(uint16_t value) {
        return value < 0x8000 ? int(value) : int(value) - 0x10000;
    }

    Convolution_Kernel(const Samples& values,
                       int64_t bias,
                       int64_t scale,
                       bool absolute,
                       bool wrap,
                       bool two_pass)
        : divisor(uint32_t(scale)), absolute(absolute), wrap(wrap), two_pass(two_pass) {
        const bool reverse = this->divisor > INT32_MAX;
        if (reverse) {
            this->divisor = uint32_t(0) - this->divisor;
        }
        if (this->divisor == 0) {
            this->divisor = 1;
        }
        uint32_t sums[2] = {};
        for (size_t i = 0; i < values.size(); ++i) {
            sums[values[i] < 0] += uint32_t(magnitude(values[i]));
            this->separate |= i < 24 && values[i] != 0;
        }
        sums[bias < 0] += uint32_t(magnitude(bias));
        this->saturating = {{sums[0] >= 256, sums[1] >= 256}};
        for (size_t pass = 0; pass < (two_pass ? 2u : 1u); ++pass) {
            for (size_t i = 0; i < values.size(); ++i) {
                if (values[i] == 0) {
                    continue;
                }
                const size_t x = pass == 0 ? i % 7 : 6 - i / 7;
                const size_t y = pass == 0 ? i / 7 : i % 7;
                const uint32_t value = uint32_t(magnitude(values[i]));
                // The old rotated pass indexed its multiplier table by rotated
                // coordinates.
                const uint16_t factor = uint16_t(
                    power_of_two(value) ? value : magnitude(values[y * 7 + x]));
                this->taps[pass][(values[i] < 0) != reverse].push_back({y, x, factor});
            }
            if (bias != 0) {
                this->taps[pass][(bias < 0) != reverse].push_back(
                    {7, 0, uint16_t(magnitude(bias) * 256)});
            }
        }
        this->compile();
    }

    uint32_t pixel(const uint32_t* const* rows, const ptrdiff_t* columns) const {
        if (this->compiled != nullptr) {
            return this->compiled(rows, columns);
        }
        uint32_t pixel = 0;
        for (unsigned channel = 0; channel < 4; ++channel) {
            uint16_t total = 0;
            for (size_t pass = 0; pass < (this->two_pass ? 2u : 1u); ++pass) {
                uint16_t sums[2] = {};
                for (size_t sign = 0; sign < 2; ++sign) {
                    for (const auto& tap : this->taps[pass][sign]) {
                        uint16_t value = tap.factor;
                        if (tap.row != 7) {
                            const auto source = (const uint8_t*)rows[tap.row];
                            const uint32_t sample =
                                ((const uint32_t*)(source + columns[tap.column]))[0];
                            value = uint16_t(((sample >> (channel * 8)) & 255)
                                             * tap.factor);
                        }
                        sums[sign] = add(
                            sums[sign], value, tap.row == 7 || this->saturating[sign]);
                    }
                }
                uint16_t value = sums[0];
                if (!this->taps[pass][1].empty()) {
                    if (this->absolute) {
                        const int difference =
                            signed_word(value) - signed_word(sums[1]);
                        value = uint16_t(std::max(-32768, std::min(32767, difference)))
                                & 0x7fff;
                    } else if (this->wrap) {
                        value = uint16_t(value - sums[1]);
                    } else {
                        value = value > sums[1] ? uint16_t(value - sums[1]) : 0;
                    }
                }
                total = add(total, value, true);
            }
            if (power_of_two(this->divisor)) {
                total = uint16_t(uint32_t(total) / this->divisor);
            } else if (channel != 3) {
                // Non-power-of-two division left the fourth lane unscaled.
                total = uint16_t(uint32_t(total) * (65536 / this->divisor) >> 16);
            }
            pixel |= uint32_t(std::max(0, std::min(255, signed_word(total))))
                     << (channel * 8);
        }
        return pixel;
    }

   private:
    void compile();
#ifdef AVS_CONVOLUTION_JIT
    std::shared_ptr<Xbyak::CodeGenerator> code;
#endif
};

inline void Convolution_Kernel::compile() {
#ifdef AVS_CONVOLUTION_JIT
    struct Code : Xbyak::CodeGenerator {
        Code() : Xbyak::CodeGenerator(32768, Xbyak::DontSetProtectRWE) {}
        void constant(uint16_t value) {
            this->mov(this->eax, value);
            this->movd(this->xmm5, this->eax);
            this->pshuflw(this->xmm5, this->xmm5, 0);
        }
        void generate(const Convolution_Kernel& kernel) {
#ifdef XBYAK64
#ifdef XBYAK64_WIN
            const auto& rows = this->rcx;
            const auto& columns = this->rdx;
#else
            const auto& rows = this->rdi;
            const auto& columns = this->rsi;
#endif
            const auto& address = this->rax;
#else
            this->mov(this->ecx, this->ptr[this->esp + 4]);
            this->mov(this->edx, this->ptr[this->esp + 8]);
            const auto& rows = this->ecx;
            const auto& columns = this->edx;
            const auto& address = this->eax;
#endif
            this->pxor(this->xmm3, this->xmm3);
            for (size_t pass = 0; pass < (kernel.two_pass ? 2u : 1u); ++pass) {
                for (size_t sign = 0; sign < 2; ++sign) {
                    const Xbyak::Xmm sum{int(sign)};
                    this->pxor(sum, sum);
                    for (const auto& tap : kernel.taps[pass][sign]) {
                        if (tap.row == 7) {
                            this->constant(tap.factor);
                            this->paddusw(sum, this->xmm5);
                            continue;
                        }
                        this->mov(address, this->ptr[rows + tap.row * sizeof(void*)]);
                        this->add(address,
                                  this->ptr[columns + tap.column * sizeof(ptrdiff_t)]);
                        this->movd(this->xmm2, this->ptr[address]);
                        this->punpcklbw(this->xmm2, this->xmm3);
                        if (tap.factor != 1) {
                            this->constant(tap.factor);
                            this->pmullw(this->xmm2, this->xmm5);
                        }
                        if (kernel.saturating[sign]) {
                            this->paddusw(sum, this->xmm2);
                        } else {
                            this->paddw(sum, this->xmm2);
                        }
                    }
                }
                if (!kernel.taps[pass][1].empty()) {
                    if (kernel.absolute) {
                        this->psubsw(this->xmm0, this->xmm1);
                        this->psllw(this->xmm0, 1);
                        this->psrlw(this->xmm0, 1);
                    } else if (kernel.wrap) {
                        this->psubw(this->xmm0, this->xmm1);
                    } else {
                        this->psubusw(this->xmm0, this->xmm1);
                    }
                }
                if (kernel.two_pass) {
                    if (pass == 0) {
                        this->movdqa(this->xmm4, this->xmm0);
                    } else {
                        this->paddusw(this->xmm0, this->xmm4);
                    }
                }
            }
            if (power_of_two(kernel.divisor)) {
                unsigned shift = 0;
                for (uint32_t value = kernel.divisor; value > 1; value >>= 1) {
                    ++shift;
                }
                this->psrlw(this->xmm0, shift);
            } else {
                this->constant(uint16_t(65536 / kernel.divisor));
                this->pextrw(this->eax, this->xmm0, 3);
                this->pmulhuw(this->xmm0, this->xmm5);
                this->pinsrw(this->xmm0, this->eax, 3);
            }
            this->packuswb(this->xmm0, this->xmm3);
            this->movd(this->eax, this->xmm0);
            this->ret();
        }
    };
    Xbyak::ClearError();
    auto code = std::make_shared<Code>();
    if (Xbyak::GetError() == 0) {
        code->generate(*this);
        if (Xbyak::GetError() == 0 && code->setProtectModeRE(false)) {
            this->compiled = code->getCode<Pixel_Function>();
            this->code = std::move(code);
        }
    }
    Xbyak::ClearError();
#endif
}
