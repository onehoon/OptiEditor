#pragma once

#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace optieditor {
struct SchemaSetting {
    std::string id;
    std::string section;
    std::string key;
    std::string valueType;
    std::string defaultValue;
    std::string inputKind;
    std::string optionsMode;
    bool supportsAuto = false;
    std::optional<double> minimum;
    std::optional<double> maximum;
    std::vector<std::string> options;
    std::optional<std::int64_t> minimumInteger;
    std::optional<std::int64_t> maximumInteger;
};

const std::vector<SchemaSetting>& V10Schema();
const SchemaSetting* FindSchemaSetting(std::string_view section, std::string_view key);
std::vector<std::string> EditorOptions(const SchemaSetting& setting);
bool ValidateSettingValue(const SchemaSetting* setting, std::string_view value, std::string* error = nullptr);
}
