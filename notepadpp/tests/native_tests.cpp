#include "OptiEditor/Favorites.h"
#include "OptiEditor/IniBuffer.h"
#include "OptiEditor/Schema.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <limits>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace {
int checks = 0;
void Check(bool condition, const char* expression, int line) {
    ++checks;
    if (!condition) throw std::runtime_error(std::string("line ") + std::to_string(line) + ": " + expression);
}
#define CHECK(expression) Check((expression), #expression, __LINE__)

struct TempDirectory {
    std::filesystem::path path;
    TempDirectory() {
        static unsigned sequence = 0;
        path = std::filesystem::temp_directory_path() /
            ("OptiEditorNativeTests-" + std::to_string(++sequence) + "-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
        std::filesystem::create_directories(path);
    }
    ~TempDirectory() { std::error_code ignored; std::filesystem::remove_all(path, ignored); }
};

void TestSeedAndSchema() {
    const auto favorites = optieditor::DefaultFavorites();
    const std::vector<optieditor::IniKey> expected = {
        {"FrameGen", "Enabled"}, {"FrameGen", "FGInput"}, {"FrameGen", "FGOutput"},
        {"FrameGen", "FGNvngxReplacement"}, {"Spoofing", "Dxgi"}, {"Plugins", "LoadAsiPlugins"},
        {"Plugins", "LoadReshade"}, {"Log", "LogToFile"},
    };
    CHECK(favorites.size() == expected.size());
    for (std::size_t i = 0; i < expected.size(); ++i) CHECK(optieditor::SameIniKey(favorites[i], expected[i]));
    const auto* enabled = optieditor::FindSchemaSetting("framegen", "ENABLED");
    CHECK(enabled != nullptr);
    CHECK(enabled->valueType == "boolean");
    CHECK(enabled->supportsAuto);
    const std::vector<std::pair<std::string, std::string>> triStateKeys = {
        {"FrameGen", "Enabled"}, {"Spoofing", "Dxgi"}, {"Plugins", "LoadAsiPlugins"},
        {"Plugins", "LoadReshade"}, {"Log", "LogToFile"},
    };
    for (const auto& [section, key] : triStateKeys) {
        const auto* setting = optieditor::FindSchemaSetting(section, key);
        CHECK(setting != nullptr);
        CHECK(setting->valueType == "boolean");
        CHECK(setting->supportsAuto);
        CHECK(optieditor::EditorOptions(*setting) == std::vector<std::string>({"auto", "true", "false"}));
    }
    const auto* input = optieditor::FindSchemaSetting("FrameGen", "FGInput");
    CHECK(input != nullptr);
    CHECK(optieditor::EditorOptions(*input) == std::vector<std::string>({"auto", "NoFG", "Upscaler", "DLSSG", "NvngxFG", "FSRFG", "FSRFG30", "XeFG"}));
    const auto* output = optieditor::FindSchemaSetting("FrameGen", "FGOutput");
    CHECK(output != nullptr);
    CHECK(optieditor::EditorOptions(*output) == std::vector<std::string>({"auto", "NoFG", "FSRFG", "DLSSG", "XeFG", "Reprojection", "FlipMeter"}));
    const auto* provider = optieditor::FindSchemaSetting("FrameGen", "FGNvngxReplacement");
    CHECK(provider != nullptr);
    CHECK(optieditor::EditorOptions(*provider) == std::vector<std::string>({"auto", "MFGUnlocker", "XeFG_NVNGX"}));
    CHECK(provider->optionsMode == "suggestions");
    CHECK(optieditor::ValidateSettingValue(enabled, "auto"));
    CHECK(optieditor::ValidateSettingValue(enabled, "TRUE"));
    CHECK(!optieditor::ValidateSettingValue(enabled, "on"));
    CHECK(optieditor::ValidateSettingValue(provider, "Nukems"));
    CHECK(optieditor::ValidateSettingValue(provider, "MiXeD_Custom_Name"));
    const auto providerOptions = optieditor::EditorOptions(*provider);
    CHECK(std::find(providerOptions.begin(), providerOptions.end(), "Nukems") == providerOptions.end());
    CHECK(!optieditor::ValidateSettingValue(optieditor::FindSchemaSetting("FrameGen", "FGInput"), "FutureToken"));
    CHECK(optieditor::ValidateSettingValue(nullptr, "future raw value"));

    const auto* scale = optieditor::FindSchemaSetting("Menu", "Scale");
    CHECK(scale != nullptr);
    CHECK(optieditor::ValidateSettingValue(scale, "1.25"));
    CHECK(!optieditor::ValidateSettingValue(scale, "2.1"));
    CHECK(!optieditor::ValidateSettingValue(scale, "NaN"));
    const auto* integer = optieditor::FindSchemaSetting("FrameGen", "RectLeft");
    CHECK(integer != nullptr);
    CHECK(integer->valueType == "integer");
    CHECK(integer->minimumInteger == std::numeric_limits<std::int32_t>::min());
    CHECK(integer->maximumInteger == std::numeric_limits<std::int32_t>::max());
    CHECK(optieditor::ValidateSettingValue(integer, "2147483647"));
    CHECK(!optieditor::ValidateSettingValue(integer, "2147483648"));
    const auto* unboundedInteger = optieditor::FindSchemaSetting("XeSS", "NetworkModel");
    CHECK(unboundedInteger != nullptr);
    CHECK(unboundedInteger->valueType == "integer");
    CHECK(unboundedInteger->minimumInteger == std::numeric_limits<std::int32_t>::min());
    CHECK(unboundedInteger->maximumInteger == std::numeric_limits<std::int32_t>::max());
    CHECK(!optieditor::ValidateSettingValue(unboundedInteger, "2147483648"));
    const auto* lowerBoundedInteger = optieditor::FindSchemaSetting("XeFG", "InterpolationCount");
    CHECK(lowerBoundedInteger != nullptr);
    CHECK(lowerBoundedInteger->minimumInteger == 1);
    CHECK(lowerBoundedInteger->maximumInteger == std::numeric_limits<std::int32_t>::max());
    CHECK(!optieditor::ValidateSettingValue(lowerBoundedInteger, "0"));
    const auto* numericShortcut = optieditor::FindSchemaSetting("Menu", "ShortcutKey");
    CHECK(numericShortcut != nullptr);
    CHECK(optieditor::ValidateSettingValue(numericShortcut, "auto"));
    CHECK(optieditor::ValidateSettingValue(numericShortcut, "-1"));
    CHECK(optieditor::ValidateSettingValue(numericShortcut, "0x41"));
    CHECK(optieditor::ValidateSettingValue(numericShortcut, "65"));
    CHECK(!optieditor::ValidateSettingValue(numericShortcut, "999"));
}

void TestIniByteRangesAndDuplicates() {
    const std::string input =
        "\xEF\xBB\xBF; \xED\x95\x9C\xEA\xB8\x80 comment\r\n"
        "[FrameGen]\r\n"
        "  Enabled = auto ; keep this suffix  \r\n"
        "FGNvngxReplacement=Nukems\r\n"
        "FutureSetting=KeepThis\r\n"
        "[Other]\r\n"
        "LoadReshade=true\r\n"
        "[Plugins]\r\n"
        "# LoadReshade=false\r\n"
        "LoadReShade = false\t# note\r\n"
        "[Plugins]\n"
        "LoadReshade=true\n";
    auto entries = optieditor::ParseIniBuffer(input);
    CHECK(entries.size() == 6);
    auto enabled = optieditor::FindIniEntries(input, {"framegen", "ENABLED"});
    CHECK(enabled.size() == 1);
    CHECK(enabled[0].value == "auto");
    CHECK(input.substr(enabled[0].valueStart, enabled[0].valueLength) == "auto");
    const auto lineValue = optieditor::FindIniEntryOnLine(input, enabled[0].valueStart);
    CHECK(lineValue.has_value());
    CHECK(lineValue->key.name == "Enabled");
    CHECK(!optieditor::FindIniEntryOnLine(input, input.find("# LoadReshade")));

    std::string changed = input;
    CHECK(optieditor::TryReplaceUniqueValue(changed, {"FRAMEGEN", "enabled"}, "true"));
    CHECK(changed == std::string(
        "\xEF\xBB\xBF; \xED\x95\x9C\xEA\xB8\x80 comment\r\n"
        "[FrameGen]\r\n"
        "  Enabled = true ; keep this suffix  \r\n"
        "FGNvngxReplacement=Nukems\r\n"
        "FutureSetting=KeepThis\r\n"
        "[Other]\r\n"
        "LoadReshade=true\r\n"
        "[Plugins]\r\n"
        "# LoadReshade=false\r\n"
        "LoadReShade = false\t# note\r\n"
        "[Plugins]\n"
        "LoadReshade=true\n"));

    const auto liveProvider = optieditor::FindIniEntries(changed, {"framegen", "fgnvngxreplacement"});
    CHECK(liveProvider.size() == 1);
    CHECK(liveProvider.front().value == "Nukems");
    for (const auto* providerValue : {"MFGUnlocker", "XeFG_NVNGX", "mIxEd_Custom_Name"}) {
        auto arbitraryProvider = std::string("[FrameGen]\nFGNvngxReplacement=Nukems\n");
        CHECK(optieditor::TryReplaceUniqueValue(arbitraryProvider, {"FrameGen", "FGNvngxReplacement"}, providerValue));
        CHECK(arbitraryProvider == std::string("[FrameGen]\nFGNvngxReplacement=") + providerValue + "\n");
    }

    const auto other = optieditor::FindIniEntries(input, {"other", "loadreshade"});
    CHECK(other.size() == 1);
    CHECK(other.front().value == "true");
    const auto future = optieditor::FindIniEntries(input, {"framegen", "futuresetting"});
    CHECK(future.size() == 1);
    CHECK(future.front().value == "KeepThis");
    CHECK(optieditor::FindSchemaSetting("FrameGen", "FutureSetting") == nullptr);
    const auto plugins = optieditor::FindIniEntries(input, {"plugins", "LOADRESHade"});
    CHECK(plugins.size() == 2);
    CHECK(optieditor::HasUniqueIniValue(input, {"framegen", "Enabled"}, "auto"));
    auto unrelatedEdit = input;
    CHECK(optieditor::TryReplaceUniqueValue(unrelatedEdit, {"FrameGen", "FGNvngxReplacement"}, "XeFG_NVNGX"));
    CHECK(optieditor::HasUniqueIniValue(unrelatedEdit, {"framegen", "Enabled"}, "auto"));
    auto sameKeyEdit = unrelatedEdit;
    CHECK(optieditor::TryReplaceUniqueValue(sameKeyEdit, {"FrameGen", "Enabled"}, "false"));
    CHECK(!optieditor::HasUniqueIniValue(sameKeyEdit, {"framegen", "Enabled"}, "auto"));
    bool pendingEnabled = true;
    const auto reconcileEnabled = [&](std::string_view document) {
        if (pendingEnabled && !optieditor::HasUniqueIniValue(document, {"FrameGen", "Enabled"}, "auto"))
            pendingEnabled = false;
    };
    reconcileEnabled(unrelatedEdit);
    CHECK(pendingEnabled);
    reconcileEnabled(sameKeyEdit);
    CHECK(!pendingEnabled);
    reconcileEnabled(input);
    CHECK(!pendingEnabled);
    reconcileEnabled(sameKeyEdit);
    CHECK(!pendingEnabled);
    pendingEnabled = true;
    reconcileEnabled(sameKeyEdit);
    CHECK(!pendingEnabled);
    auto duplicateKey = sameKeyEdit + "[FrameGen]\nEnabled=auto\n";
    CHECK(!optieditor::HasUniqueIniValue(duplicateKey, {"FrameGen", "Enabled"}, "false"));
    CHECK(!optieditor::HasUniqueIniValue("[FrameGen]\nFGInput=DLSSG\n", {"FrameGen", "Enabled"}, "auto"));
    CHECK(optieditor::HasUniqueIniValue(input, {"FrameGen", "Enabled"}, "auto"));
    CHECK(!optieditor::HasUniqueIniValue(sameKeyEdit, {"FrameGen", "Enabled"}, "auto"));
    auto duplicate = input;
    std::string error;
    CHECK(!optieditor::TryReplaceUniqueValue(duplicate, {"Plugins", "LoadReshade"}, "auto", &error));
    CHECK(error.find("duplicate") != std::string::npos);
    CHECK(duplicate == input);
    CHECK(optieditor::FindIniEntries(input, {"Missing", "Enabled"}).empty());
    CHECK(!optieditor::TryReplaceUniqueValue(duplicate, {"Missing", "Enabled"}, "auto", &error));
    CHECK(!optieditor::TryReplaceUniqueValue(duplicate, {"FrameGen", "Enabled"}, "multi\nline", &error));
}

void TestLineEndingPreservation() {
    const std::vector<std::string> samples = {
        "[FrameGen]\r\nEnabled=auto\r\nTail=keep\r\n",
        "[FrameGen]\nEnabled=auto\nTail=keep\n",
        "[FrameGen]\r\nEnabled=auto\nTail=keep\r\n",
        "[FrameGen]\nEnabled=auto",
        "[FrameGen]\r\nEnabled=\r\n",
    };
    const std::vector<std::string> expected = {
        "[FrameGen]\r\nEnabled=false\r\nTail=keep\r\n",
        "[FrameGen]\nEnabled=false\nTail=keep\n",
        "[FrameGen]\r\nEnabled=false\nTail=keep\r\n",
        "[FrameGen]\nEnabled=false",
        "[FrameGen]\r\nEnabled=false\r\n",
    };
    for (std::size_t i = 0; i < samples.size(); ++i) {
        auto actual = samples[i];
        CHECK(optieditor::TryReplaceUniqueValue(actual, {"FrameGen", "Enabled"}, "false"));
        CHECK(actual == expected[i]);
    }
}

void TestDropdownAndTypedCommitValues() {
    const auto* inputSetting = optieditor::FindSchemaSetting("FrameGen", "FGInput");
    CHECK(inputSetting != nullptr);
    const auto choices = optieditor::EditorOptions(*inputSetting);
    CHECK(std::find(choices.begin(), choices.end(), "Upscaler") != choices.end());

    std::string document =
        "[FrameGen]\r\n"
        "FGInput=NoFG\r\n"
        "FGOutput=FSRFG\r\n"
        "FGNvngxReplacement=Nukems\r\n"
        "Unrelated=keep this value\r\n";
    const auto selected = *std::find(choices.begin(), choices.end(), "Upscaler");
    CHECK(optieditor::TryReplaceUniqueValue(document, {"FrameGen", "FGInput"}, selected));
    CHECK(optieditor::HasUniqueIniValue(document, {"FrameGen", "FGInput"}, "Upscaler"));
    CHECK(optieditor::HasUniqueIniValue(document, {"FrameGen", "FGOutput"}, "FSRFG"));
    CHECK(optieditor::HasUniqueIniValue(document, {"FrameGen", "FGNvngxReplacement"}, "Nukems"));
    CHECK(optieditor::HasUniqueIniValue(document, {"FrameGen", "Unrelated"}, "keep this value"));

    const std::string typedProvider = "mIxEd_Custom_Name";
    CHECK(optieditor::ValidateSettingValue(optieditor::FindSchemaSetting("FrameGen", "FGNvngxReplacement"), typedProvider));
    CHECK(optieditor::TryReplaceUniqueValue(document, {"FrameGen", "FGNvngxReplacement"}, typedProvider));
    CHECK(optieditor::HasUniqueIniValue(document, {"FrameGen", "FGNvngxReplacement"}, typedProvider));
    CHECK(document.find("\r\nFGInput=Upscaler\r\nFGOutput=FSRFG\r\n") != std::string::npos);
}

void TestFavoritesPersistenceAndOrdering() {
    TempDirectory temp;
    const auto file = temp.path / "favorites.dat";
    bool exists = true;
    auto favorites = optieditor::LoadFavorites(file, exists);
    CHECK(!exists);
    CHECK(favorites.size() == 8);
    CHECK(optieditor::AddFavorite(favorites, {"Menu", "FpsScale"}));
    CHECK(!optieditor::AddFavorite(favorites, {"menu", "fpsscale"}));
    CHECK(optieditor::MoveFavorite(favorites, 8, 0));
    CHECK(favorites.front().section == "Menu");
    CHECK(optieditor::RemoveFavorite(favorites, favorites.size() - 1));
    optieditor::SaveFavorites(file, favorites);
    auto restored = optieditor::LoadFavorites(file, exists);
    CHECK(exists);
    CHECK(restored.size() == favorites.size());
    for (std::size_t i = 0; i < favorites.size(); ++i) CHECK(optieditor::SameIniKey(restored[i], favorites[i]));

    while (!restored.empty()) CHECK(optieditor::RemoveFavorite(restored, 0));
    optieditor::SaveFavorites(file, restored);
    auto intentionalEmpty = optieditor::LoadFavorites(file, exists);
    CHECK(exists);
    CHECK(intentionalEmpty.empty());

    auto defaults = optieditor::DefaultFavorites();
    optieditor::SaveFavorites(file, defaults);
    auto reset = optieditor::LoadFavorites(file, exists);
    CHECK(reset.size() == 8);
    CHECK(optieditor::SameIniKey(reset.front(), {"FrameGen", "Enabled"}));
    CHECK(optieditor::SameIniKey(reset.back(), {"Log", "LogToFile"}));

    auto dragFavorites = optieditor::DefaultFavorites();
    const std::string visibleDocument = "[FrameGen]\nEnabled=auto\nEnabled=false\n[Log]\nLogToFile=true\n";
    std::vector<std::size_t> visibleFavoriteIndices;
    for (std::size_t i = 0; i < dragFavorites.size(); ++i)
        if (!optieditor::FindIniEntries(visibleDocument, dragFavorites[i]).empty()) visibleFavoriteIndices.push_back(i);
    CHECK(visibleFavoriteIndices == std::vector<std::size_t>({0, 7}));
    CHECK(optieditor::MoveFavorite(dragFavorites, 7, visibleFavoriteIndices.front()));
    CHECK(optieditor::SameIniKey(dragFavorites.front(), {"Log", "LogToFile"}));
    CHECK(optieditor::MoveFavorite(dragFavorites, 0, 7));
    CHECK(optieditor::SameIniKey(dragFavorites.back(), {"Log", "LogToFile"}));
}
}

int main() {
    try {
        TestSeedAndSchema();
        TestIniByteRangesAndDuplicates();
        TestLineEndingPreservation();
        TestDropdownAndTypedCommitValues();
        TestFavoritesPersistenceAndOrdering();
        std::cout << "Passed " << checks << " native checks.\n";
        return 0;
    } catch (const std::exception& error) {
        std::cerr << error.what() << '\n';
        return 1;
    }
}
