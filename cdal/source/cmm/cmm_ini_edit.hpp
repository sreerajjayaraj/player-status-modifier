#pragma once
#include <cstring>
#include <span>
#include <string>
#include <string_view>

namespace cmm_ini::detail {
struct Edit {
    std::string section, key, value;
    bool standalone_comment = false;
};

inline std::string_view Trim(std::string_view text) {
    const auto start = text.find_first_not_of(" \t\r");
    if (start == text.npos) return {};
    return text.substr(start, text.find_last_not_of(" \t\r") - start + 1);
}

inline bool Equals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    const auto fold = [](char c) { return c >= 'A' && c <= 'Z' ? c + ('a' - 'A') : c; };
    for (std::size_t i = 0; i < a.size(); ++i) {
        if (fold(a[i]) != fold(b[i])) return false;
    }
    return true;
}

inline bool PatchIni(std::string_view text, std::span<const Edit> edits, std::string& output) {
    if (text.find('\0') != text.npos) return false;
    std::string next(text);
    const std::size_t bom = text.starts_with("\xEF\xBB\xBF") ? 3 : 0;
    const auto first_newline = text.find('\n');
    const std::string_view newline = first_newline == text.npos ||
        (first_newline && text[first_newline - 1] == '\r') ? "\r\n" : "\n";
    for (const auto& edit : edits) {
        if (edit.section.empty() || edit.key.empty() || edit.value.empty() ||
            edit.section.find_first_of("[]\r\n=") != text.npos ||
            edit.key.find_first_of("[]\r\n=") != text.npos ||
            edit.value.find_first_of("\r\n") != text.npos) return false;
        unsigned sections = 0, matches = 0;
        bool in_section = false;
        std::size_t insertion = std::string::npos, begin = 0, end = 0;
        std::size_t line_start = 0, inline_comment = std::string::npos, content_end = 0;
        for (std::size_t at = bom; at < next.size();) {
            const auto newline_at = next.find('\n', at);
            const auto line_end = newline_at == next.npos ? next.size() : newline_at;
            const auto line = std::string_view(next).substr(at, line_end - at);
            const auto trimmed = Trim(line);
            if (!trimmed.empty() && trimmed.front() == '[') {
                if (in_section) insertion = at;
                const auto closing = trimmed.find(']');
                in_section = closing != trimmed.npos && Equals(Trim(trimmed.substr(1, closing - 1)), edit.section);
                sections += in_section;
            } else if (in_section && !trimmed.empty() && trimmed.front() != ';' && trimmed.front() != '#') {
                const auto equal = line.find('=');
                if (equal != line.npos && Equals(Trim(line.substr(0, equal)), edit.key)) {
                    ++matches;
                    line_start = at;
                    auto value = line.substr(equal + 1);
                    content_end = at + line.size() - (line.ends_with('\r') ? 1 : 0);
                    for (std::size_t i = 0; i < value.size(); ++i) {
                        if (value[i] == ';' && (!i || value[i-1] == ' ' || value[i-1] == '\t')) {
                            inline_comment = at + equal + 1 + i;
                            value = value.substr(0, i);
                            break;
                        }
                    }
                    const auto token = Trim(value);
                    begin = token.empty() ? at + equal + 1 : static_cast<std::size_t>(token.data() - next.data());
                    end = begin + token.size();
                }
            }
            at = newline_at == next.npos ? next.size() : line_end + 1;
        }
        if (sections > 1 || matches > 1) return false;
        if (matches) {
            if (edit.standalone_comment && inline_comment != std::string::npos) {
                auto comment = next.substr(inline_comment, content_end - inline_comment);
                comment += newline;
                next.replace(begin, content_end - begin, edit.value);
                next.insert(line_start, comment);
            } else {
                next.replace(begin, end - begin, edit.value);
            }
        } else {
            if (insertion == std::string::npos) insertion = next.size();
            std::string addition;
            if (insertion > bom && next[insertion - 1] != '\n') addition += newline;
            if (!sections) {
                if (insertion > bom) addition += newline;
                addition += '[' + edit.section + ']';
                addition += newline;
            }
            addition += edit.key + '=' + edit.value;
            addition += newline;
            next.insert(insertion, addition);
        }
    }
    output = std::move(next);
    return true;
}
} // namespace cmm_ini::detail
