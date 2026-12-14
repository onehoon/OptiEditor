#pragma once

#include "OptiEditor/IniBuffer.h"

#include <filesystem>
#include <vector>

namespace optieditor {
std::vector<IniKey> DefaultFavorites();
bool AddFavorite(std::vector<IniKey>& favorites, IniKey key);
bool RemoveFavorite(std::vector<IniKey>& favorites, std::size_t index);
bool MoveFavorite(std::vector<IniKey>& favorites, std::size_t from, std::size_t to);
std::vector<IniKey> LoadFavorites(const std::filesystem::path& filePath, bool& fileExists);
void SaveFavorites(const std::filesystem::path& filePath, const std::vector<IniKey>& favorites);
}
