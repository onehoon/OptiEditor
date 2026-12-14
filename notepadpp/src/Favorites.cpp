#include "OptiEditor/Favorites.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <stdexcept>
#include <string>
#include <system_error>

#ifdef _WIN32
#include <windows.h>
#else
#include <chrono>
#endif

namespace optieditor {
namespace {
constexpr std::string_view kHeader = "OptiEditorFavorites-v1\n";
bool EqualInsensitive(std::string_view left, std::string_view right) {
    if (left.size() != right.size()) return false;
    for (std::size_t i = 0; i < left.size(); ++i) {
        if (std::tolower(static_cast<unsigned char>(left[i])) != std::tolower(static_cast<unsigned char>(right[i]))) return false;
    }
    return true;
}
char HexDigit(unsigned value) { return "0123456789ABCDEF"[value & 0xF]; }
std::string Encode(std::string_view input) {
    std::string output;
    output.reserve(input.size() * 2);
    for (const auto byte : input) {
        const auto value = static_cast<unsigned char>(byte);
        output.push_back(HexDigit(value >> 4));
        output.push_back(HexDigit(value));
    }
    return output;
}
int FromHex(char value) {
    if (value >= '0' && value <= '9') return value - '0';
    if (value >= 'A' && value <= 'F') return value - 'A' + 10;
    if (value >= 'a' && value <= 'f') return value - 'a' + 10;
    return -1;
}
bool Decode(std::string_view input, std::string& output) {
    if (input.size() % 2 != 0) return false;
    output.clear();
    output.reserve(input.size() / 2);
    for (std::size_t i = 0; i < input.size(); i += 2) {
        const auto high = FromHex(input[i]);
        const auto low = FromHex(input[i + 1]);
        if (high < 0 || low < 0) return false;
        output.push_back(static_cast<char>((high << 4) | low));
    }
    return true;
}
}

std::vector<IniKey> DefaultFavorites() {
    return {
        {"FrameGen", "Enabled"},
        {"FrameGen", "FGInput"},
        {"FrameGen", "FGOutput"},
        {"FrameGen", "FGNvngxReplacement"},
        {"Spoofing", "Dxgi"},
        {"Plugins", "LoadAsiPlugins"},
        {"Plugins", "LoadReshade"},
        {"Log", "LogToFile"},
    };
}

bool AddFavorite(std::vector<IniKey>& favorites, IniKey key) {
    if (key.section.empty() || key.name.empty()) return false;
    for (const auto& item : favorites) if (SameIniKey(item, key)) return false;
    favorites.push_back(std::move(key));
    return true;
}

bool RemoveFavorite(std::vector<IniKey>& favorites, std::size_t index) {
    if (index >= favorites.size()) return false;
    favorites.erase(favorites.begin() + static_cast<std::ptrdiff_t>(index));
    return true;
}

std::vector<VisibleFavorite> BuildVisibleFavorites(std::string_view iniBytes, const std::vector<IniKey>& favorites) {
    std::vector<VisibleFavorite> result;
    if (favorites.empty()) return result;

    const auto entries = ParseIniBuffer(iniBytes);
    std::vector<std::string_view> sections;
    for (const auto& entry : entries) {
        if (std::none_of(sections.begin(), sections.end(), [&](std::string_view section) {
                return EqualInsensitive(section, entry.key.section);
            })) {
            sections.push_back(entry.key.section);
        }
    }

    for (const auto section : sections) {
        for (const auto& entry : entries) {
            if (!EqualInsensitive(section, entry.key.section)) continue;
            const auto favorite = std::find_if(favorites.begin(), favorites.end(), [&](const IniKey& key) {
                return SameIniKey(key, entry.key);
            });
            if (favorite == favorites.end()) continue;
            if (std::any_of(result.begin(), result.end(), [&](const VisibleFavorite& item) { return SameIniKey(item.key, entry.key); })) continue;
            const auto favoriteIndex = static_cast<std::size_t>(favorite - favorites.begin());
            const auto matches = static_cast<std::size_t>(std::count_if(entries.begin(), entries.end(), [&](const IniEntry& candidate) {
                return SameIniKey(candidate.key, entry.key);
            }));
            result.push_back({entry.key, favoriteIndex, matches == 1 ? entry.value : std::string{}, matches > 1});
        }
    }
    return result;
}

std::vector<IniKey> LoadFavorites(const std::filesystem::path& filePath, bool& fileExists) {
    fileExists = std::filesystem::exists(filePath);
    if (!fileExists) return DefaultFavorites();
    std::ifstream input(filePath, std::ios::binary);
    if (!input) throw std::runtime_error("Could not read the OptiEditor favorites file.");
    std::string content((std::istreambuf_iterator<char>(input)), std::istreambuf_iterator<char>());
    if (content.size() > 256 * 1024) throw std::runtime_error("The OptiEditor favorites file is unexpectedly large.");
    if (!content.starts_with(kHeader)) throw std::runtime_error("The OptiEditor favorites file has an unsupported format.");

    std::vector<IniKey> favorites;
    auto position = kHeader.size();
    while (position < content.size()) {
        const auto newline = content.find('\n', position);
        const auto end = newline == std::string::npos ? content.size() : newline;
        const auto record = std::string_view(content).substr(position, end - position);
        position = newline == std::string::npos ? content.size() : newline + 1;
        if (record.empty()) continue;
        const auto separator = record.find('\t');
        if (separator == std::string_view::npos) continue;
        IniKey key;
        if (!Decode(record.substr(0, separator), key.section) || !Decode(record.substr(separator + 1), key.name)) continue;
        AddFavorite(favorites, std::move(key));
    }
    return favorites;
}

void SaveFavorites(const std::filesystem::path& filePath, const std::vector<IniKey>& favorites) {
    std::filesystem::create_directories(filePath.parent_path());
    auto temporary = filePath;
#ifdef _WIN32
    temporary += L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
#else
    temporary += ".tmp";
#endif
    {
        std::ofstream output(temporary, std::ios::binary | std::ios::trunc);
        if (!output) throw std::runtime_error("Could not create the temporary favorites file.");
        output.write(kHeader.data(), static_cast<std::streamsize>(kHeader.size()));
        for (const auto& favorite : favorites) {
            const auto record = Encode(favorite.section) + "\t" + Encode(favorite.name) + "\n";
            output.write(record.data(), static_cast<std::streamsize>(record.size()));
        }
        output.flush();
        if (!output) throw std::runtime_error("Could not write the favorites file.");
    }
#ifdef _WIN32
    if (!MoveFileExW(temporary.c_str(), filePath.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH)) {
        std::filesystem::remove(temporary);
        throw std::runtime_error("Could not replace the favorites file.");
    }
#else
    std::error_code error;
    std::filesystem::rename(temporary, filePath, error);
    if (error) throw std::runtime_error("Could not replace the favorites file.");
#endif
}
}
