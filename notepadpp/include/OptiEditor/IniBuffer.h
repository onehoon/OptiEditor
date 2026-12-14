#pragma once

#include <cstddef>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace optieditor {
struct IniKey {
    std::string section;
    std::string name;
};

struct IniEntry {
    IniKey key;
    std::string value;
    std::size_t valueStart = 0;
    std::size_t valueLength = 0;
    std::size_t lineStart = 0;
    std::size_t lineEnd = 0;
};

bool SameIniKey(const IniKey& left, const IniKey& right);
std::vector<IniEntry> ParseIniBuffer(std::string_view bytes);
std::vector<IniEntry> FindIniEntries(std::string_view bytes, const IniKey& key);
bool HasUniqueIniValue(std::string_view bytes, const IniKey& key, std::string_view expectedValue);
std::optional<IniEntry> FindIniEntryOnLine(std::string_view bytes, std::size_t position);
bool TryReplaceUniqueValue(std::string& bytes, const IniKey& key, std::string_view replacement, std::string* error = nullptr);
}
