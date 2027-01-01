#include "effect_info.h"

#include <iomanip>
#include <sstream>

std::string parameter_dispatch<bool>::trace(const Parameter*,
                                            bool value,
                                            uint8_t* config_data) {
    std::stringstream output;
    output << "set to " << std::boolalpha << value;
    auto actual_value = get(config_data);
    if (actual_value != value) {
        output << ", but corrected to " << std::boolalpha << value;
    }
    return output.str();
}

std::string parameter_dispatch<int64_t>::trace(const Parameter* parameter,
                                               int64_t value,
                                               uint8_t* config_data) {
    std::stringstream output;
    const char* option = nullptr;
    if (parameter->type == AVS_PARAM_SELECT) {
        int64_t length = -1;
        auto options = parameter->get_options(&length);
        if (value >= 0 && value < length) {
            option = options[value];
        }
    }
    if (option) {
        output << "set to " << option;
    } else {
        output << "set to " << value;
    }
    auto actual_value = get(config_data);
    if (actual_value != value) {
        output << ", but corrected to ";
        if (parameter->type == AVS_PARAM_SELECT) {
            auto actual_option = parameter->get_options(nullptr)[actual_value];
            output << actual_option;
        } else {
            output << actual_value;
        }
    }
    return output.str();
}

std::string parameter_dispatch<double>::trace(const Parameter*,
                                              double value,
                                              uint8_t* config_data) {
    std::stringstream output;
    output.precision(3);
    output << "set to " << std::fixed << value;
    auto actual_value = get(config_data);
    if (actual_value != value) {
        output << ", but corrected to " << std::fixed << actual_value;
    }
    return output.str();
}

std::string parameter_dispatch<uint64_t>::trace(const Parameter*,
                                                uint64_t value,
                                                uint8_t* config_data) {
    std::stringstream output;
    output << "set to 0x" << std::hex << std::setfill('0') << std::setw(8) << value;
    auto actual_value = get(config_data);
    if (actual_value != value) {
        output << ", but corrected to 0x" << std::hex << std::setfill('0')
               << std::setw(8) << actual_value;
    }
    return output.str();
}

std::string parameter_dispatch<const char*>::trace(const Parameter*,
                                                   const char* value,
                                                   uint8_t* config_data) {
    std::stringstream output;
    const size_t max_len = 20;
    std::string str_value(value);
    if (str_value.size() > max_len) {
        output << "set to " << str_value.substr(0, max_len - 3) << "...";
    } else {
        output << "set to " << value;
    }
    auto actual_value = (std::string*)config_data;
    if (*actual_value != value) {
        output << ", but corrected to ";
        if (actual_value->size() > max_len) {
            output << actual_value->substr(0, max_len - 3) << "...";
        } else {
            output << actual_value;
        }
    }
    return output.str();
}
