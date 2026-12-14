#pragma once

#include "OptiEditor/IniBuffer.h"

#include <cstddef>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

namespace optieditor {
struct VisibleFavorite {
    IniKey key;
    std::size_t favoriteIndex = 0;
    std::string rawValue;
    bool duplicate = false;
};

std::vector<IniKey> DefaultFavorites();
bool AddFavorite(std::vector<IniKey>& favorites, IniKey key);
bool RemoveFavorite(std::vector<IniKey>& favorites, std::size_t index);
std::vector<VisibleFavorite> BuildVisibleFavorites(std::string_view iniBytes, const std::vector<IniKey>& favorites);
std::vector<IniKey> LoadFavorites(const std::filesystem::path& filePath, bool& fileExists);
void SaveFavorites(const std::filesystem::path& filePath, const std::vector<IniKey>& favorites);
}
