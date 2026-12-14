#include "OptiEditor/Schema.h"

#include <algorithm>
#include <charconv>
#include <cctype>
#include <cstdint>
#include <cmath>
#include <cstdlib>
#include <limits>
#include <string>
#include <system_error>

namespace optieditor {
namespace {
bool EqualInsensitive(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) return false;
    for (std::size_t i = 0; i < left.size(); ++i) {
        const auto l = static_cast<unsigned char>(left[i]);
        const auto r = static_cast<unsigned char>(right[i]);
        if (std::tolower(l) != std::tolower(r)) return false;
    }
    return true;
}
bool IsHexDigit(char value) {
    return (value >= '0' && value <= '9') || (value >= 'a' && value <= 'f') || (value >= 'A' && value <= 'F');
}
bool ValidateInteger(std::string_view value, std::int64_t& numeric) {
    if (value.empty()) return false;
    if (value.size() > 2 && value[0] == '0' && (value[1] == 'x' || value[1] == 'X')) {
        std::uint32_t parsed = 0;
        const auto first = value.data() + 2;
        const auto last = value.data() + value.size();
        const auto result = std::from_chars(first, last, parsed, 16);
        if (result.ec != std::errc{} || result.ptr != last) return false;
        numeric = static_cast<std::int64_t>(parsed);
        return true;
    }
    std::int64_t parsed = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed, 10);
    if (result.ec != std::errc{} || result.ptr != value.data() + value.size()) return false;
    numeric = parsed;
    return true;
}
bool ValidateDouble(std::string_view value, double& numeric) {
    if (value.empty()) return false;
    std::string owned(value);
    char* end = nullptr;
    const auto parsed = std::strtod(owned.c_str(), &end);
    if (end != owned.c_str() + owned.size() || end == owned.c_str() || !std::isfinite(parsed)) return false;
    numeric = parsed;
    return true;
}
bool IsShortcutSetting(const SchemaSetting& setting) {
    constexpr std::string_view suffix = "ShortcutKey";
    return EqualInsensitive(setting.section, "Menu") && setting.key.size() >= suffix.size() && EqualInsensitive(std::string_view(setting.key).substr(setting.key.size() - suffix.size()), suffix);
}
bool ValidateShortcut(std::string_view value) {
    if (value == "-1") return true;
    if (value.size() >= 3 && value[0] == '0' && (value[1] == 'x' || value[1] == 'X')) {
        return value.size() <= 4 && std::all_of(value.begin() + 2, value.end(), IsHexDigit);
    }
    unsigned parsed = 0;
    const auto result = std::from_chars(value.data(), value.data() + value.size(), parsed, 10);
    return !value.empty() && result.ec == std::errc{} && result.ptr == value.data() + value.size() && parsed <= 255;
}
}

const SchemaSetting* FindSchemaSetting(std::string_view section, std::string_view key) {
    const auto& schema = V10Schema();
    const auto found = std::find_if(schema.begin(), schema.end(), [&](const SchemaSetting& item) {
        return EqualInsensitive(item.section, section) && EqualInsensitive(item.key, key);
    });
    return found == schema.end() ? nullptr : &*found;
}

std::vector<std::string> EditorOptions(const SchemaSetting& setting) {
    std::vector<std::string> result;
    if (setting.supportsAuto) result.emplace_back("auto");
    if (setting.valueType == "boolean") {
        result.emplace_back("true");
        result.emplace_back("false");
        return result;
    }
    if (EqualInsensitive(setting.section, "FrameGen") && EqualInsensitive(setting.key, "FGNvngxReplacement")) {
        result.emplace_back("MFGUnlocker");
        result.emplace_back("XeFG_NVNGX");
        result.emplace_back("dlssg-to-xefg");
        return result;
    }
    for (const auto& option : setting.options) {
        if (std::none_of(result.begin(), result.end(), [&](const std::string& existing) { return EqualInsensitive(existing, option); })) {
            result.push_back(option);
        }
    }
    return result;
}

bool ValidateSettingValue(const SchemaSetting* setting, std::string_view value, std::string* error) {
    auto fail = [&](const char* message) {
        if (error) *error = message;
        return false;
    };
    if (value.empty()) return fail("A value is required.");
    if (value.find_first_of("\r\n\0", 0, 3) != std::string_view::npos) return fail("Values must be single-line text.");
    if (!setting) return true;
    if (setting->supportsAuto && EqualInsensitive(value, "auto")) return true;
    if (setting->valueType == "boolean") {
        if (EqualInsensitive(value, "true") || EqualInsensitive(value, "false")) return true;
        return fail("Select auto, true, or false.");
    }
    if (setting->valueType == "enum") {
        if (std::any_of(setting->options.begin(), setting->options.end(), [&](const std::string& option) { return EqualInsensitive(option, value); })) return true;
        return fail("Select a supported option.");
    }
    if (IsShortcutSetting(*setting)) return ValidateShortcut(value) || fail("Enter auto, -1, a decimal virtual key, or 0xNN.");
    if (setting->valueType == "integer") {
        std::int64_t numeric = 0;
        if (!ValidateInteger(value, numeric)) return fail("Enter a valid integer.");
        if (setting->minimumInteger && numeric < *setting->minimumInteger) return fail("The value is below the schema minimum.");
        if (setting->maximumInteger && numeric > *setting->maximumInteger) return fail("The value is above the schema maximum.");
        return true;
    }
    if (setting->valueType == "double") {
        double numeric = 0;
        if (!ValidateDouble(value, numeric)) return fail("Enter a finite number.");
        if (setting->minimum && numeric < *setting->minimum) return fail("The value is below the schema minimum.");
        if (setting->maximum && numeric > *setting->maximum) return fail("The value is above the schema maximum.");
        return true;
    }
    if (setting->valueType == "shortcut" && !ValidateShortcut(value)) return fail("Enter auto, -1, a decimal virtual key, or 0xNN.");
    return true;
}
}
