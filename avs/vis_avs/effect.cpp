#include "effect.h"

#include "../3rdparty/json.h"
#include "../platform.h"  // min/max

#include <exception>
#include <stdint.h>

void Effect::load(json& data) {
    if (data.is_null()) {
        return;
    }
    this->enabled = data.value("enabled", true);
    this->comment = Effect_Info::load_string(data.value("comment", json::array()));
    this->get_info()->load_config(this->get_local_config(),
                                  this->get_global_config(),
                                  data.value("config", json::object()));
    if (this->can_have_child_components()) {
        auto children_data = data.value("components", json::array());
        if (children_data.is_array()) {
            for (auto& child_data : children_data) {
                if (!child_data.contains("effect")) {
                    log_warn("effect without 'effect' key, preset file corrupt.");
                }
                std::unique_ptr<Effect> child_effect(component_factory_by_name(
                    child_data.value("effect", ""), this->avs));
                child_effect->load(child_data);
                if (this->insert(child_effect.get(), this, INSERT_CHILD)) {
                    child_effect.release();
                }
            }
        }
    }
    this->on_load();
}

json Effect::save() {
    json save_data;
    save_data["effect"] = this->get_info()->get_name();
    if (!this->enabled) {
        save_data["enabled"] = this->enabled;
    }
    if (!this->comment.empty()) {
        save_data["comment"] = Effect_Info::save_string(this->comment);
    }
    auto save_config = this->get_info()->save_config(this->get_local_config(),
                                                     this->get_global_config());
    if (!save_config.is_null()) {
        save_data["config"] = save_config;
    }
    if (this->can_have_child_components()) {
        json child_data;
        for (auto& child : this->children) {
            child_data += child->save();
        }
        save_data["components"] = child_data;
    }
    return save_data;
}

Effect::~Effect() {
    for (auto child : this->children) {
        delete child;
    }
    delete[] this->child_handles_for_api;
}
Effect::Effect(const Effect& other)
    : handle(h_components.get()),
      avs(other.avs),
      enabled(other.enabled),
      comment(other.comment),
      children(other.children),
      child_handles_for_api(nullptr) {}
Effect& Effect::operator=(const Effect& other) {
    if (this != &other) {
        this->handle = h_components.get();
        this->avs = other.avs;
        this->enabled = other.enabled;
        this->comment = other.comment;
        this->children = other.children;
        this->child_handles_for_api = nullptr;
    }
    return *this;
}
Effect::Effect(Effect&& other) noexcept : handle(0), avs(nullptr), enabled(false) {
    this->swap(other);
}
Effect& Effect::operator=(Effect&& other) noexcept {
    this->swap(other);
    return *this;
}

// A C++ idiom for move-c'tor & move-assignment deduplication: Define them in terms of a
// swap of the members.
// We can't use swap() for the copy-assignment as well, because Effect is an abstract
// class, so we can't construct the necessary temporary object that's needed then.
// https://stackoverflow.com/a/3279550
void Effect::swap(Effect& other) {
    std::swap(this->handle, other.handle);
    std::swap(this->avs, other.avs);
    std::swap(this->enabled, other.enabled);
    std::swap(this->comment, other.comment);
    std::swap(this->children, other.children);
    std::swap(this->child_handles_for_api, other.child_handles_for_api);
}

Effect* Effect::insert(Effect* to_insert,
                       Effect* relative_to,
                       Effect::Insert_Direction direction) {
    if (to_insert == nullptr || relative_to == nullptr
        || (direction != INSERT_BEFORE && direction != INSERT_AFTER
            && direction != INSERT_CHILD)) {
        return nullptr;
    }
    if (!this->can_have_child_components()) {
        return nullptr;
    }
    if (relative_to == this) {
        if (direction == INSERT_CHILD) {
            this->children.push_back(to_insert);
            return to_insert;
        } else {
            return NULL;
        }
    }
    for (auto child = this->children.begin(); child != this->children.end(); child++) {
        if (*child == relative_to) {
            switch (direction) {
                case INSERT_BEFORE: this->children.insert(child, to_insert); break;
                case INSERT_AFTER: this->children.insert(++child, to_insert); break;
                case INSERT_CHILD:
                    // Note: this one is not vector::insert(), but a recursive call
                    return (*child)->insert(to_insert, *child, direction);
            }
            return to_insert;
        }
        Effect* subtree_result = (*child)->insert(to_insert, relative_to, direction);
        if (subtree_result != NULL) {
            return subtree_result;
        }
    }
    return NULL;
}

Effect* Effect::lift(Effect* to_lift) {
    if (to_lift == this) {
        return nullptr;
    }
    Effect* lifted = NULL;
    for (auto child = this->children.begin(); child != this->children.end();) {
        if (*child == to_lift) {
            lifted = *child;
            this->children.erase(child);
            break;
        } else {
            Effect* subtree_result = (*child)->lift(to_lift);
            if (subtree_result != nullptr) {
                lifted = subtree_result;
                break;
            }
            child++;
        }
    }
    return lifted;
}

static Effect* find_parent(Effect* root, Effect* component) {
    for (auto child : root->children) {
        if (child == component) {
            return root;
        }
        if (auto parent = find_parent(child, component)) {
            return parent;
        }
    }
    return nullptr;
}

Effect* Effect::move(Effect* to_move,
                     Effect* relative_to,
                     Effect::Insert_Direction direction,
                     bool insert_if_not_found) {
    if (to_move == nullptr || relative_to == nullptr || to_move == this
        || to_move->is_ancestor_of(relative_to)) {
        return nullptr;
    }
    Effect* source_parent = find_parent(this, to_move);
    if (source_parent == nullptr && !insert_if_not_found) {
        return nullptr;
    }
    Effect* target_parent = nullptr;
    switch (direction) {
        case INSERT_BEFORE:
        case INSERT_AFTER: target_parent = find_parent(this, relative_to); break;
        case INSERT_CHILD:
            if (this->is_ancestor_of(relative_to)) {
                target_parent = relative_to;
            }
            break;
        default: return nullptr;
    }
    if (target_parent == nullptr || !target_parent->can_have_child_components()) {
        return nullptr;
    }
    try {
        target_parent->children.reserve(target_parent->children.size()
                                        + (source_parent != target_parent));
    } catch (const std::exception& error) {
        log_err("Effect::move(): %s", error.what());
        return nullptr;
    }
    if (source_parent != nullptr) {
        auto& siblings = source_parent->children;
        siblings.erase(std::find(siblings.begin(), siblings.end(), to_move));
    }
    return target_parent->insert(to_move, relative_to, direction);
}

void Effect::remove(Effect* to_remove) {
    if (to_remove == this) {
        return;
    }
    delete this->lift(to_remove);
}

Effect* Effect::duplicate(Effect* to_duplicate) {
    if (to_duplicate == this) {
        return NULL;
    }
    for (auto child = this->children.begin(); child != this->children.end(); child++) {
        if (*child == to_duplicate) {
            Effect* duplicate_ = (*child)->clone();
            this->children.insert(++child, duplicate_);
            return duplicate_;
        }
        Effect* subtree_result = (*child)->duplicate(to_duplicate);
        if (subtree_result != NULL) {
            return subtree_result;
        }
    }
    return NULL;
}

bool Effect::is_ancestor_of(Effect* descendent) {
    if (descendent == this) {
        return true;
    }
    for (auto child : this->children) {
        if (child->is_ancestor_of(descendent)) {
            return true;
        }
    }
    return false;
}

void Effect::set_enabled(bool enabled) {
    this->enabled = enabled;
    this->on_enable(enabled);
}

static void set_location_out(AVS_Component_Change_Location* out,
                             AVS_Component_Handle parent,
                             uint32_t position) {
    if (out != nullptr) {
        *out = AVS_Component_Change_Location{parent, position};
    }
}

Effect* Effect::find_by_handle(AVS_Component_Handle handle,
                               AVS_Component_Change_Location* location_out) {
    set_location_out(location_out, 0, 0);
    if (handle == 0) {
        return nullptr;
    }
    if (this->handle == handle) {
        return this;
    }
    for (uint32_t i = 0; i < this->children.size(); i++) {
        Effect* subtree_result =
            this->children[i]->find_by_handle(handle, location_out);
        if (subtree_result != NULL) {
            if (location_out != nullptr && location_out->parent == 0) {
                set_location_out(location_out, this->handle, i);
            }
            return subtree_result;
        }
    }
    return NULL;
}

const AVS_Component_Handle* Effect::get_child_handles_for_api() {
    // TODO [bug]: Make handle copy thread-safe
    AVS_Component_Handle* old_handles = this->child_handles_for_api;
    AVS_Component_Handle* new_handles = new AVS_Component_Handle[this->children.size()];
    for (size_t i = 0; i < this->children.size(); ++i) {
        new_handles[i] = this->children[i]->handle;
    }
    delete[] old_handles;
    this->child_handles_for_api = new_handles;
    return this->child_handles_for_api;
}

bool operator==(const Effect& a, const Effect_Info& b) { return a.get_info() == b; }
bool operator==(const Effect* a, const Effect_Info& b) {
    return a == nullptr ? false : *a == b;
}
bool operator!=(const Effect& a, const Effect_Info& b) { return !(a == b); }
bool operator!=(const Effect* a, const Effect_Info& b) { return !(a == b); }

uint32_t Effect::string_load_legacy(const char* src,
                                    std::string& dest,
                                    uint32_t max_length) {
    if (max_length < sizeof(uint32_t)) {
        return 0;
    }
    uint32_t size = 0;
    memcpy(&size, src, sizeof(size));
    uint32_t pos = sizeof(uint32_t);
    if (size > 0 && size <= max_length - pos) {
        dest.assign(&src[pos], size);
        pos += size;
        // So far so good. But some older effects's save format has length-prefixed
        // strings which _include_ the null-terminator. If that's the case remove
        // anything including and after it (which should usually only be the last byte,
        // but we're playing it safe).
        size_t first_null_byte = dest.find_first_of('\0');
        if (first_null_byte != std::string::npos) {
            dest.resize(first_null_byte);
        }
    } else {
        dest.assign("");
    }
    return pos;
}

uint32_t Effect::string_save_legacy(std::string& src,
                                    char* dest,
                                    uint32_t max_length,
                                    bool with_nt) {
    if (!src.empty()) {
        if (src.length() > max_length) {
            printf("string truncated for legacy save format\n");
        }
        size_t length = min(max_length, src.length() + (with_nt ? 1 : 0));
        *((uint32_t*)dest) = length;
        uint32_t pos = sizeof(uint32_t);
        memcpy(dest + pos, src.c_str(), length);
        pos += length;
        return pos;
    } else {
        *((uint32_t*)dest) = 0;
        return sizeof(uint32_t);
    }
}

uint32_t Effect::string_nt_load_legacy(const char* src,
                                       std::string& dest,
                                       uint32_t max_length) {
    if (max_length < 1) {
        return 0;
    }
    auto code_len = strnlen(src, max_length);
    dest.assign(src, code_len);
    return code_len + 1;
}

uint32_t Effect::string_nt_save_legacy(std::string& src,
                                       char* dest,
                                       uint32_t max_length) {
    if (max_length < 1) {
        return 0;
    }
    auto code_len = src.length();
    if (code_len > max_length) {
        code_len = max_length;
    }
    strncpy(dest, src.c_str(), code_len + 1);
    dest[code_len] = '\0';
    return code_len + 1;
}

void Effect::print_tree(std::string indent) {
    printf("%s%s [%08x]", indent.c_str(), this->get_desc(), this->handle);
    if (this->can_have_child_components()) {
        printf("(children: %zu)", this->children.size());
    }
    printf("\n");
    this->print_config(indent + " ");
    for (auto child : this->children) {
        child->print_tree(indent + "  ");
    }
}
