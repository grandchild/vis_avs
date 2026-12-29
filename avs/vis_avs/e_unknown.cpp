/*
  LICENSE
  -------
Copyright 2005 Nullsoft, Inc.
All rights reserved.

Redistribution and use in source and binary forms, with or without modification,
are permitted provided that the following conditions are met:

  * Redistributions of source code must retain the above copyright notice,
    this list of conditions and the following disclaimer.

  * Redistributions in binary form must reproduce the above copyright notice,
    this list of conditions and the following disclaimer in the documentation
    and/or other materials provided with the distribution.

  * Neither the name of Nullsoft nor the names of its contributors may be used to
    endorse or promote products derived from this software without specific prior
    written permission.

THIS SOFTWARE IS PROVIDED BY THE COPYRIGHT HOLDERS AND CONTRIBUTORS "AS IS" AND ANY
EXPRESS OR IMPLIED WARRANTIES, INCLUDING, BUT NOT LIMITED TO, THE IMPLIED WARRANTIES OF
MERCHANTABILITY AND FITNESS FOR A PARTICULAR PURPOSE ARE DISCLAIMED. IN NO EVENT SHALL
THE COPYRIGHT OWNER OR CONTRIBUTORS BE LIABLE FOR ANY DIRECT, INDIRECT, INCIDENTAL,
SPECIAL, EXEMPLARY, OR CONSEQUENTIAL DAMAGES (INCLUDING, BUT NOT LIMITED TO, PROCUREMENT
OF SUBSTITUTE GOODS OR SERVICES; LOSS OF USE, DATA, OR PROFITS; OR BUSINESS
INTERRUPTION) HOWEVER CAUSED AND ON ANY THEORY OF LIABILITY, WHETHER IN CONTRACT, STRICT
LIABILITY, OR TORT (INCLUDING NEGLIGENCE OR OTHERWISE) ARISING IN ANY WAY OUT OF THE USE
OF THIS SOFTWARE, EVEN IF ADVISED OF THE POSSIBILITY OF SUCH DAMAGE.

*/
#include "e_unknown.h"

#include "constants.h"

#include "../util.h"

#include <stdexcept>

#include "../3rdparty/base64.hpp"

#define PUT_INT(y)                   \
    data[pos] = (y) & 255;           \
    data[pos + 1] = (y >> 8) & 255;  \
    data[pos + 2] = (y >> 16) & 255; \
    data[pos + 3] = (y >> 24) & 255

constexpr Parameter Unknown_Info::parameters[];

static std::string decode_data(const std::string& encoded) {
    if (encoded.size() > ((MAX_LEGACY_PRESET_FILESIZE_BYTES + 2) / 3) * 4) {
        throw std::invalid_argument(
            "Unknown effect data exceeds the legacy size limit");
    }
    auto decoded = base64::from_base64(encoded);
    if (decoded.size() > MAX_LEGACY_PRESET_FILESIZE_BYTES
        || base64::to_base64(decoded) != encoded) {
        throw std::invalid_argument("Invalid base64 in unknown effect data");
    }
    return decoded;
}

E_Unknown::E_Unknown(AVS_Instance* avs) : Configurable_Effect(avs) {}

int E_Unknown::render(char[2][2][576], int, int*, int*, int, int) { return 0; }

void E_Unknown::set_id(int builtin_id, const char* ape_id) {
    this->config.legacy_id = INT64_MIN;
    this->config.legacy_ape_id.clear();
    if (builtin_id < DLLRENDERBASE) {
        this->config.legacy_id = builtin_id;
    } else if (ape_id != nullptr) {
        this->config.legacy_ape_id =
            base64::to_base64(std::string(ape_id, LEGACY_APE_ID_LENGTH));
    }
}

void E_Unknown::load(json& data) {
    Unknown_Config config;
    json json_data = nullptr;
    if (data.value("effect", "") == Unknown_Info::name) {
        const auto& encoded = data.at("config");
        if (!encoded.is_object()
            || encoded.contains("Legacy ID") == encoded.contains("Legacy APE ID")) {
            throw std::invalid_argument("Unknown effect needs exactly one legacy ID");
        }
        if (encoded.contains("Legacy ID")) {
            const auto& id = encoded.at("Legacy ID");
            if (!id.is_number_integer() || id < INT32_MIN || id >= DLLRENDERBASE) {
                throw std::invalid_argument("Invalid legacy builtin effect ID");
            }
            config.legacy_id = id.get<int32_t>();
        } else {
            config.legacy_ape_id = encoded.at("Legacy APE ID").get<std::string>();
            if (decode_data(config.legacy_ape_id).size() != LEGACY_APE_ID_LENGTH) {
                throw std::invalid_argument("Legacy APE ID must contain 32 bytes");
            }
        }
        config.data = encoded.at("Data").get<std::string>();
        decode_data(config.data);
    } else {
        json_data = data;
    }
    this->enabled = data.value("enabled", true);
    this->comment = Effect_Info::load_string(data.value("comment", json::array()));
    this->config = std::move(config);
    this->json_data = std::move(json_data);
}

json E_Unknown::save() {
    auto data = this->json_data;
    if (data.is_null()) {
        if (this->save_legacy_header(nullptr) < 0) {
            throw std::invalid_argument("Invalid unknown effect legacy identity");
        }
        decode_data(this->config.data);
        data["effect"] = Unknown_Info::name;
        auto& config = data["config"];
        if (this->config.legacy_ape_id.empty()) {
            config["Legacy ID"] = this->config.legacy_id;
        } else {
            config["Legacy APE ID"] = this->config.legacy_ape_id;
        }
        config["Data"] = this->config.data;
    }
    // Allow changing the canonical fields of otherwise unknown effects
    if (this->enabled != data.value("enabled", true)) {
        data["enabled"] = this->enabled;
    }
    if (this->comment != Effect_Info::load_string(data.value("comment", json("")))) {
        data["comment"] = Effect_Info::save_string(this->comment);
    }
    return data;
}

void E_Unknown::load_legacy(unsigned char* data, int len) {
    // Need to call `set_id()` first!
    this->json_data = nullptr;
    this->config.data = base64::to_base64(std::string((char*)data, len));
}

int E_Unknown::save_legacy_header(unsigned char* data) {
    if (!this->json_data.is_null()) {
        log_err("Cannot export an unknown modern effect to legacy format");
        return -1;
    }
    const bool is_ape = !this->config.legacy_ape_id.empty();
    const bool is_builtin = this->config.legacy_id != INT64_MIN;
    if (is_ape == is_builtin
        || (is_builtin
            && (this->config.legacy_id < INT32_MIN
                || this->config.legacy_id >= DLLRENDERBASE))) {
        log_err("Unknown effect needs exactly one valid legacy ID");
        return -1;
    }
    std::string ape_id;
    if (is_ape) {
        try {
            ape_id = decode_data(this->config.legacy_ape_id);
        } catch (const std::exception& error) {
            log_err("Cannot export unknown APE: %s", error.what());
            return -1;
        }
        if (ape_id.size() != LEGACY_APE_ID_LENGTH) {
            log_err("Legacy APE ID must contain 32 bytes");
            return -1;
        }
    }
    const uint32_t id = is_ape ? DLLRENDERBASE : (uint32_t)this->config.legacy_id;
    if (data == nullptr) {
        return (int)(sizeof(id) + ape_id.size());
    }
    size_t pos = 0;
    PUT_INT(id);
    pos += sizeof(id);
    if (is_ape) {
        memcpy(data + pos, ape_id.data(), ape_id.size());
        pos += ape_id.size();
    }
    return (int)pos;
}

int E_Unknown::save_legacy(unsigned char* data) {
    if (!this->json_data.is_null()) {
        log_err("Cannot export an unknown modern effect to legacy format");
        return -1;
    }
    std::string decoded;
    try {
        decoded = decode_data(this->config.data);
    } catch (const std::exception& error) {
        log_err("Cannot export unknown effect data: %s", error.what());
        return -1;
    }
    memcpy(data, decoded.data(), decoded.size());
    return (int)decoded.size();
}

Effect_Info* create_Unknown_Info() { return new Unknown_Info(); }
Effect* create_Unknown(AVS_Instance* avs) { return new E_Unknown(avs); }
void set_Unknown_desc(char* desc) { E_Unknown::set_desc(desc); }
