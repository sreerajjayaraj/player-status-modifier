#pragma once
#include "cmm_ini_file.hpp"
#include "crimson_mod_menu.hpp"
#include <algorithm>
#include <charconv>
#include <cmath>
#include <mutex>
#include <utility>
#include <vector>

namespace cmm_ini {
enum class Kind { Toggle, Number };
struct Field {
    const char* tab;
    const char* key;
    const char* label;
    const wchar_t* section;
    const wchar_t* ini_key;
    Kind kind;
    double minimum;
    double maximum;
    double step;
    const char* help;
};
struct Value { double value = 0; bool editable = true; };
using Read = bool (*)(void*, Value*, std::size_t);
using Prepare = void (*)(const std::wstring&, std::vector<detail::Edit>&);

// Construct and service on the mod's worker. Keep the page alive until Stop
// unregisters it, or until process exit for process-lifetime registrations.
class Page {
public:
    Page(const char* id, const char* name, const char* version, const char* author,
         const Field* fields, std::size_t count, Read read, void* user = nullptr, Prepare prepare = nullptr)
        : id_(id), name_(name), version_(version), author_(author),
          fields_(fields, count), read_(read), user_(user), prepare_(prepare), fresh_(count), state_(count) {
        for (const auto& field : fields_) {
            if (std::none_of(tabs_.begin(), tabs_.end(), [&](const auto& tab) {
                return std::strcmp(tab.key, field.tab) == 0;
            })) tabs_.push_back({field.tab, field.tab});
        }
    }

    bool Service(const std::wstring& active_ini_path) noexcept {
        if (stopped_ || active_ini_path.empty()) return false;
        try {
            return ServiceImpl(active_ini_path);
        } catch (...) {
            std::lock_guard lock(mutex_);
            status_ = Status::Failed;
            pending_ = false;
            refresh_ = true;
            return false;
        }
    }

    void Stop() noexcept {
        stopped_ = true;
        {
            std::lock_guard lock(mutex_);
            accepting_ = false;
            pending_ = false;
        }
        if (registered_) {
            if (!api_.unregister_mod(id_)) return;
            registered_ = false;
        }
        if (host_) {
            FreeLibrary(host_);
            host_ = nullptr;
        }
    }

private:
    enum class Status { Ready, Pending, Saved, Dirty, Discarded, Conflict, Failed };
    struct Draft {
        Value live;
        double edited = 0;
        double baseline = 0;
        bool dirty = false;
    };

    static const char* Describe(Status status) {
        switch (status) {
        case Status::Pending: return "Saving changes to the active INI.";
        case Status::Saved: return "Saved to the active INI. The mod reloads it through its normal settings path.";
        case Status::Dirty: return "Apply to save these edits. Discard restores the values currently in use.";
        case Status::Discarded: return "Draft discarded.";
        case Status::Conflict: return "The active INI or feature changed. Discard and edit the current values again.";
        case Status::Failed: return "The INI could not be saved. Check file access and duplicate sections or keys, then retry.";
        default: return "Changes stay in this draft until you select Apply.";
        }
    }

    static bool Same(const char* key, const char* other) {
        return key && other && std::strcmp(key, other) == 0;
    }

    static bool IntegerField(const Field& field) {
        return field.step >= 1 && std::trunc(field.step) == field.step &&
               field.minimum >= -16777216 && field.maximum <= 16777216 &&
               std::trunc(field.minimum) == field.minimum && std::trunc(field.maximum) == field.maximum;
    }

    static bool InputValue(const Field& field, const CrimsonSettingValue& input, double& value) {
        if (field.kind == Kind::Toggle) {
            if (input.type != CRIMSON_VALUE_BOOL || input.bool_val > 1) return false;
            value = input.bool_val != 0;
        } else if (input.type == CRIMSON_VALUE_INT && IntegerField(field)) {
            value = input.int_val;
        } else if (input.type == CRIMSON_VALUE_FLOAT) {
            value = input.float_val;
            if (IntegerField(field) && std::trunc(value) != value) return false;
        } else return false;
        // The ABI presents field bounds as floats. Normalize tiny rounding at
        // the endpoints to the original INI schema bounds.
        if (!std::isfinite(value) || value < static_cast<float>(field.minimum) ||
            value > static_cast<float>(field.maximum)) return false;
        value = (std::clamp)(value, field.minimum, field.maximum);
        return true;
    }

    static std::string Ascii(const wchar_t* text) {
        std::string result;
        if (!text) return result;
        for (; *text; ++text) {
            if (*text > 127) return {};
            result.push_back(static_cast<char>(*text));
        }
        return result;
    }

    static std::string Format(const Field& field, double value) {
        if (field.kind == Kind::Toggle) return value ? "1" : "0";
        char buffer[80]{};
        const auto result = IntegerField(field)
            ? std::to_chars(buffer, buffer + sizeof(buffer), static_cast<int>(value))
            : std::to_chars(buffer, buffer + sizeof(buffer), static_cast<float>(value));
        return result.ec == std::errc{} ? std::string(buffer, result.ptr) : std::string{};
    }

    static int Tabs(const char*, CrimsonModTabList* out, void* user) {
        const auto& self = *static_cast<Page*>(user);
        out->tabs = self.tabs_.data();
        out->tab_count = static_cast<uint32_t>(self.tabs_.size());
        return 1;
    }

    static int Content(const char* tab, const char*, CrimsonModTabContent* out, void* user) noexcept {
        try {
            const auto& self = *static_cast<Page*>(user);
            static thread_local std::vector<CrimsonModSettingItem> items;
            static thread_local CrimsonModSection section;
            items.clear();
            std::lock_guard lock(self.mutex_);
            bool dirty = false;
            for (std::size_t index = 0; index < self.fields_.size(); ++index) {
                const auto& field = self.fields_[index];
                const auto& state = self.state_[index];
                dirty |= state.dirty;
                if (!Same(tab, field.tab)) continue;
                const auto display = state.dirty ? state.edited : state.live.value;
                const auto shown = std::isfinite(display) ? display : 0.;
                auto item = field.kind == Kind::Toggle
                    ? crimson::Toggle(field.key, field.label, shown != 0, field.help)
                    : crimson::Number(field.key, field.label,
                        static_cast<float>((std::clamp)(shown, field.minimum, field.maximum)),
                        static_cast<float>(field.minimum), static_cast<float>(field.maximum),
                        static_cast<float>(field.step), IntegerField(field),
                        IntegerField(field) ? "%d" : "%.4g", field.help);
                // Show an externally set value accurately even if it is outside
                // this editor's input range. Changing it still uses the bounds.
                if (field.kind == Kind::Number) {
                    item.current_value = IntegerField(field) && shown >= -16777216 && shown <= 16777216
                        ? crimson::Value(static_cast<int>(shown)) : crimson::Value(static_cast<float>(shown));
                }
                item.read_only = !self.accepting_ || !field.ini_key || !state.live.editable || self.pending_;
                items.push_back(item);
            }
            if (items.empty()) return 0;
            auto apply = crimson::Button("cmm_apply", "Apply edits", "Apply");
            auto discard = crimson::Button("cmm_discard", "Discard edits", "Discard");
            apply.read_only = discard.read_only = !dirty || self.pending_ || !self.accepting_;
            items.push_back(apply);
            items.push_back(discard);
            items.push_back(crimson::LongText("cmm_status", "Settings status", Describe(self.status_)));
            section = {"Settings", "Settings", items.data(), static_cast<uint32_t>(items.size())};
            out->sections = &section;
            out->section_count = 1;
            return 1;
        } catch (...) { return 0; }
    }

    static void Changed(const char* tab, const char* key, const CrimsonSettingValue* input, void* user) noexcept {
        try {
            auto& self = *static_cast<Page*>(user);
            std::lock_guard lock(self.mutex_);
            if (!input || !self.accepting_ || self.pending_) return;
            for (std::size_t i = 0; i < self.fields_.size(); ++i) {
                const auto& field = self.fields_[i];
                if (!field.ini_key || !Same(tab, field.tab) || !Same(key, field.key)) continue;
                auto& state = self.state_[i];
                double value = 0;
                if (!state.live.editable || !InputValue(field, *input, value)) {
                    self.refresh_ = true;
                    return;
                }
                if (!state.dirty) state.baseline = state.live.value;
                state.edited = value;
                const auto displayed = field.kind == Kind::Number && !IntegerField(field)
                    ? static_cast<double>(static_cast<float>(state.live.value)) : state.live.value;
                state.dirty = value != displayed && value != state.live.value;
                self.status_ = Status::Dirty;
                self.refresh_ = true;
                return;
            }
        } catch (...) {}
    }

    static void Clicked(const char*, const char* key, void* user) noexcept {
        try {
            auto& self = *static_cast<Page*>(user);
            std::lock_guard lock(self.mutex_);
            if (!self.accepting_ || self.pending_) return;
            if (Same(key, "cmm_apply")) {
                self.pending_ = std::any_of(self.state_.begin(), self.state_.end(), [](const auto& s) { return s.dirty; });
                if (self.pending_) self.status_ = Status::Pending;
            } else if (Same(key, "cmm_discard")) {
                for (auto& state : self.state_) state.dirty = false;
                self.status_ = Status::Discarded;
            } else return;
            self.refresh_ = true;
        } catch (...) {}
    }

    bool Connect() {
        if (!host_ && !GetModuleHandleExW(0, L"CrimsonModMenu.asi", &host_)) return false;
        api_ = {};
        const auto query = reinterpret_cast<CrimsonModMenuGetApiFn>(GetProcAddress(host_, "CrimsonModMenu_GetApi"));
        if (!query || !query(CRIMSON_MOD_MENU_API_VERSION_1, &api_, sizeof(api_)) ||
            api_.api_version != CRIMSON_MOD_MENU_API_VERSION_1 || api_.struct_size > sizeof(api_) ||
            !CRIMSON_API_HAS(api_, register_mod) || !CRIMSON_API_HAS(api_, unregister_mod) ||
            !CRIMSON_API_HAS(api_, refresh) || !CRIMSON_API_HAS(api_, set_tab_managed)) {
            FreeLibrary(host_);
            host_ = nullptr;
            return false;
        }
        CrimsonModRegistration registration{};
        registration.abi_version = CRIMSON_MOD_SETTINGS_ABI_VERSION;
        registration.struct_size = sizeof(registration);
        registration.mod_id = id_;
        registration.fallback_name = name_;
        registration.mod_version = version_;
        registration.mod_author = author_;
        registration.user_data = this;
        registration.get_tabs = &Tabs;
        registration.get_tab_content = &Content;
        registration.on_setting_changed = &Changed;
        registration.on_button_clicked = &Clicked;
        registered_ = api_.register_mod(&registration) != 0;
        if (registered_) {
            bool managed = true;
            for (const auto& tab : tabs_) managed = api_.set_tab_managed(id_, tab.key, 1) && managed;
            if (managed) return true;
            if (!api_.unregister_mod(id_)) { stopped_ = true; return false; }
            registered_ = false;
        }
        FreeLibrary(host_);
        host_ = nullptr;
        return false;
    }

    bool ServiceImpl(const std::wstring& path) {
        const auto now = GetTickCount64();
        if (!registered_) {
            if (now < next_probe_) return false;
            next_probe_ = now + 2000;
            if (!Connect()) return false;
        }
        bool pending = false;
        {
            std::lock_guard lock(mutex_);
            if (path_ != path) {
                if (!path_.empty()) {
                    for (auto& state : state_) state.dirty = false;
                    pending_ = false;
                    status_ = Status::Conflict;
                }
                accepting_ = false;
                path_ = path;
                next_read_ = 0;
            }
            pending = pending_;
        }
        if (pending || now >= next_read_) {
            next_read_ = now + 250;
            const bool read_ok = read_ && read_(user_, fresh_.data(), fresh_.size());
            std::lock_guard lock(mutex_);
            refresh_ |= accepting_ != read_ok;
            accepting_ = read_ok;
            if (read_ok) {
                for (std::size_t i = 0; i < state_.size(); ++i) {
                    auto& current = state_[i].live;
                    refresh_ |= current.editable != fresh_[i].editable ||
                                (std::isfinite(fresh_[i].value) && current.value != fresh_[i].value);
                    current = fresh_[i];
                }
            }
        }
        std::vector<detail::Edit> edits;
        {
            std::lock_guard lock(mutex_);
            if (pending) {
                bool conflict = !accepting_;
                for (std::size_t i = 0; i < state_.size(); ++i) {
                    const auto& draft = state_[i];
                    if (!draft.dirty) continue;
                    const auto& field = fields_[i];
                    conflict |= !draft.live.editable || draft.live.value != draft.baseline;
                    edits.push_back({Ascii(field.section), Ascii(field.ini_key), Format(field, draft.edited), true});
                }
                if (conflict) {
                    edits.clear();
                    pending_ = false;
                    status_ = Status::Conflict;
                    refresh_ = true;
                }
            }
        }
        bool saved = false;
        if (!edits.empty()) {
            if (prepare_) prepare_(path, edits);
            const auto result = detail::SaveIni(path, edits);
            saved = result == detail::SaveResult::Saved;
            std::lock_guard lock(mutex_);
            pending_ = false;
            status_ = saved ? Status::Saved :
                result == detail::SaveResult::Changed ? Status::Conflict : Status::Failed;
            if (saved) {
                for (auto& row : state_) row.dirty = false;
                next_read_ = 0;
            }
            refresh_ = true;
        }
        bool refresh = false;
        {
            std::lock_guard lock(mutex_);
            refresh = std::exchange(refresh_, false);
        }
        if (refresh) api_.refresh(id_, nullptr, CRIMSON_REFRESH_MOD);
        return saved;
    }

    CrimsonModMenuApiV1 api_{};
    const char* id_;
    const char* name_;
    const char* version_;
    const char* author_;
    std::span<const Field> fields_;
    Read read_;
    void* user_;
    Prepare prepare_;
    std::vector<CrimsonModTabDescriptor> tabs_;
    std::vector<Value> fresh_;
    std::vector<Draft> state_;
    std::wstring path_;
    mutable std::mutex mutex_;
    Status status_ = Status::Ready;
    HMODULE host_ = nullptr;
    ULONGLONG next_probe_ = 0;
    ULONGLONG next_read_ = 0;
    bool registered_ = false;
    bool stopped_ = false;
    bool accepting_ = false;
    bool pending_ = false;
    bool refresh_ = false;
};
} // namespace cmm_ini
