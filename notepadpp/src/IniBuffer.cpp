#include "OptiEditor/IniBuffer.h"

#include <algorithm>
#include <cctype>
#include <utility>

namespace optieditor {
namespace {
bool IsSpace(char value) {
    return value == ' ' || value == '\t' || value == '\v' || value == '\f';
}
std::string_view Trim(std::string_view value) {
    while (!value.empty() && IsSpace(value.front())) value.remove_prefix(1);
    while (!value.empty() && IsSpace(value.back())) value.remove_suffix(1);
    return value;
}
bool EqualInsensitive(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) return false;
    for (std::size_t i = 0; i < left.size(); ++i) {
        const auto l = static_cast<unsigned char>(left[i]);
        const auto r = static_cast<unsigned char>(right[i]);
        if (std::tolower(l) != std::tolower(r)) return false;
    }
    return true;
}
bool IsCommentLine(std::string_view line) {
    line = Trim(line);
    return !line.empty() && (line.front() == ';' || line.front() == '#');
}
std::size_t InlineComment(std::string_view value) {
    for (std::size_t i = 1; i < value.size(); ++i) {
        if ((value[i] == ';' || value[i] == '#') && IsSpace(value[i - 1])) return i;
    }
    return std::string_view::npos;
}
}

bool SameIniKey(const IniKey& left, const IniKey& right) {
    return EqualInsensitive(left.section, right.section) && EqualInsensitive(left.name, right.name);
}

std::vector<IniEntry> ParseIniBuffer(std::string_view bytes) {
    std::vector<IniEntry> entries;
    std::string section;
    std::size_t lineStart = 0;
    if (bytes.size() >= 3 && static_cast<unsigned char>(bytes[0]) == 0xEF &&
        static_cast<unsigned char>(bytes[1]) == 0xBB && static_cast<unsigned char>(bytes[2]) == 0xBF) {
        lineStart = 3;
    }

    while (lineStart <= bytes.size()) {
        const auto newline = bytes.find('\n', lineStart);
        const auto physicalEnd = newline == std::string_view::npos ? bytes.size() : newline;
        auto lineEnd = physicalEnd;
        if (lineEnd > lineStart && bytes[lineEnd - 1] == '\r') --lineEnd;
        const auto line = bytes.substr(lineStart, lineEnd - lineStart);
        auto trimmed = Trim(line);

        if (!trimmed.empty() && !IsCommentLine(line)) {
            if (trimmed.front() == '[') {
                const auto close = trimmed.find(']');
                if (close != std::string_view::npos && Trim(trimmed.substr(close + 1)).empty()) {
                    section.assign(Trim(trimmed.substr(1, close - 1)));
                }
            } else {
                const auto equals = line.find('=');
                if (equals != std::string_view::npos) {
                    const auto rawName = Trim(line.substr(0, equals));
                    if (!rawName.empty()) {
                        auto valueStart = equals + 1;
                        while (valueStart < line.size() && IsSpace(line[valueStart])) ++valueStart;
                        auto valueEnd = line.size();
                        const auto comment = InlineComment(line.substr(valueStart));
                        if (comment != std::string_view::npos) valueEnd = valueStart + comment;
                        while (valueEnd > valueStart && IsSpace(line[valueEnd - 1])) --valueEnd;
                        entries.push_back({
                            {section, std::string(rawName)},
                            std::string(bytes.substr(lineStart + valueStart, valueEnd - valueStart)),
                            lineStart + valueStart,
                            valueEnd - valueStart,
                            lineStart,
                            lineEnd,
                        });
                    }
                }
            }
        }

        if (newline == std::string_view::npos) break;
        lineStart = newline + 1;
    }
    return entries;
}

std::vector<IniEntry> FindIniEntries(std::string_view bytes, const IniKey& key) {
    auto entries = ParseIniBuffer(bytes);
    std::vector<IniEntry> matches;
    for (auto& entry : entries) {
        if (SameIniKey(entry.key, key)) matches.push_back(std::move(entry));
    }
    return matches;
}

bool HasUniqueIniValue(std::string_view bytes, const IniKey& key, std::string_view expectedValue) {
    const auto matches = FindIniEntries(bytes, key);
    return matches.size() == 1 && matches.front().value == expectedValue;
}

std::optional<IniEntry> FindIniEntryOnLine(std::string_view bytes, std::size_t position) {
    for (auto& entry : ParseIniBuffer(bytes)) {
        if (position >= entry.lineStart && position <= entry.lineEnd) return entry;
    }
    return std::nullopt;
}

bool TryReplaceUniqueValue(std::string& bytes, const IniKey& key, std::string_view replacement, std::string* error) {
    if (replacement.find_first_of("\r\n\0", 0, 3) != std::string_view::npos) {
        if (error) *error = "Values must be single-line text.";
        return false;
    }
    const auto matches = FindIniEntries(bytes, key);
    if (matches.empty()) {
        if (error) *error = "The key is absent from the active document.";
        return false;
    }
    if (matches.size() != 1) {
        if (error) *error = "The key has duplicate entries; no value was changed.";
        return false;
    }
    const auto& entry = matches.front();
    bytes.replace(entry.valueStart, entry.valueLength, replacement);
    return true;
}
}
