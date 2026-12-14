#pragma once

#include "OptiEditor/Favorites.h"
#include "PluginInterface.h"

#include <filesystem>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace optieditor::npp {
struct ActiveDocument {
    HWND scintilla = nullptr;
    UINT_PTR bufferId = 0;
    sptr_t documentPointer = 0;
    int codePage = CP_ACP;
    bool readOnly = false;
    std::wstring fullPath;
    std::string bytes;
};
struct PendingEdit {
    IniKey key;
    std::wstring value;
    std::string originalRawValue;
};
struct PluginState {
    NppData notepad{};
    HWND panel = nullptr;
    HWND rows = nullptr;
    HWND status = nullptr;
    HWND saveButton = nullptr;
    HWND addDialog = nullptr;
    std::filesystem::path favoritesPath;
    std::filesystem::path logPath;
    std::vector<IniKey> favorites;
    std::vector<PendingEdit> pending;
    UINT_PTR activeBuffer = 0;
    UINT_PTR pendingBuffer = 0;
    bool ready = false;
    bool wantsPanelVisible = true;
    bool rebuilding = false;
    bool applyingPending = false;
    std::wstring statusText;
};

extern PluginState g_state;
extern HINSTANCE g_module;

void InitializePlugin(NppData data);
void RegisterPanel();
void PluginReady();
void DocumentSwitched();
void ScintillaChanged(HWND source);
void PluginShutdown();
void ShowFavoritesCommand();
void AddCurrentKeyCommand();
void SetStatus(std::wstring text);
void LogDiagnostic(std::wstring_view event, const ActiveDocument* document = nullptr,
                   const IniKey* key = nullptr, std::wstring_view details = {});
void RefreshPanel();
void PersistFavorites();
void RefreshTheme();
std::optional<ActiveDocument> GetActiveDocument();
bool IsOptiScalerDocument(const ActiveDocument& document);
std::wstring BytesToWide(std::string_view bytes, int codePage);
std::string WideToBytes(std::wstring_view text, int codePage, bool& success);
std::wstring EntryValueToWide(std::string_view text, const IniKey& key, int codePage, bool* duplicate = nullptr);
}
