#include "effect.h"

#include <sstream>

std::string Effect::trace_prefix(const char* effect_name,
                                 const char* param_name,
                                 const std::vector<int64_t>& path) {
    std::stringstream prefix;
    prefix << effect_name << "/" << param_name;
    if (!path.empty()) {
        prefix << "[";
        for (size_t i = 0; i < path.size(); i++) {
            prefix << path[i];
            if (i < path.size() - 1) {
                prefix << ",";
            }
        }
        prefix << "]";
    }
    return prefix.str();
}

void Effect::print_config(const std::string& indent) {
    printf("%s    enabled: %s\n", indent.c_str(), this->enabled ? "true" : "false");
    if (!this->comment.empty()) {
        printf("%s    comment: %s\n", indent.c_str(), this->comment.c_str());
    }
    std::vector<int64_t> parameter_path = {};
    auto info = this->get_info();
    this->print_config(
        indent, info->get_parameters(), info->get_num_parameters(), parameter_path);
}

void Effect::print_config(const std::string& indent,
                          const Parameter* parameters,
                          size_t num_parameters,
                          std::vector<int64_t>& parameter_path) {
    for (size_t i = 0; i < num_parameters; i++) {
        auto param = &parameters[i];
        if (param->type == AVS_PARAM_ACTION) {
            continue;
        }
        const char* global_or_not = param->is_global ? "G" : " ";
        printf("%s  %s %s: ", indent.c_str(), global_or_not, param->name);
        switch (param->type) {
            case AVS_PARAM_BOOL: {
                auto value = this->get_bool(param, parameter_path);
                printf("%s\n", value ? "true" : "false");
                break;
            }
            case AVS_PARAM_INT:
                printf("%" PRIi64 "\n", this->get_int(param, parameter_path));
                break;
            case AVS_PARAM_FLOAT:
                printf("%f\n", this->get_float(param, parameter_path));
                break;
            case AVS_PARAM_RESOURCE: [[fallthrough]];
            case AVS_PARAM_STRING: {
                std::string str = this->get_string(param, parameter_path);
                if (str.find('\n') != std::string::npos) {
                    std::string::size_type pos = 0;
                    while ((pos = str.find('\n', pos)) != std::string::npos) {
                        str.replace(pos, 1, "\\n");
                        pos += 2;
                    }
                }
                if (str.find('\r') != std::string::npos) {
                    std::string::size_type pos = 0;
                    while ((pos = str.find('\r', pos)) != std::string::npos) {
                        str.replace(pos, 1, "\\r");
                        pos += 2;
                    }
                }
                if (str.length() > 13) {
                    printf("%s...\n", str.substr(0, 10).c_str());
                } else {
                    printf("%s\n", str.c_str());
                }
                break;
            }
            case AVS_PARAM_COLOR:
                printf("%08" PRIx64 "\n", this->get_color(param, parameter_path));
                break;
            case AVS_PARAM_SELECT: {
                int64_t num_options = 0;
                auto options = param->get_options(&num_options);
                auto selection = this->get_int(param, parameter_path);
                if (options == nullptr) {
                    printf("<no options> (selected %" PRIi64 ")\n", selection);
                    break;
                }
                if (selection < 0 || selection >= num_options) {
                    printf("<invalid selection> (selected %" PRIi64 ")\n", selection);
                    break;
                }
                printf("%s\n", options[selection]);
                break;
            }
            case AVS_PARAM_LIST: {
                auto list_length =
                    param->list_length(this->get_config_address(param, parameter_path));
                printf("list (%" PRIuPTR " entries)\n", list_length);
                for (size_t k = 0; k < list_length; k++) {
                    std::vector<int64_t> new_parameter_path = parameter_path;
                    new_parameter_path.push_back(k);
                    this->print_config(indent + "  ",
                                       param->child_parameters,
                                       param->num_child_parameters,
                                       new_parameter_path);
                }
                break;
            }
            case AVS_PARAM_ACTION: printf("action\n"); break;
            case AVS_PARAM_INT_ARRAY: printf("int array\n"); break;
            case AVS_PARAM_FLOAT_ARRAY: printf("float array\n"); break;
            case AVS_PARAM_COLOR_ARRAY: printf("color array\n"); break;
            default: printf("<unknown type>\n"); break;
        }
    }
}
