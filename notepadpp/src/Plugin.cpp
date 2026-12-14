#include "PluginInternal.h"
#include "OptiEditor/IniBuffer.h"
#include "OptiEditor/Schema.h"
#include "Resource.h"

#include <algorithm>
#include <array>
#include <fstream>
#include <filesystem>
#include <iomanip>
#include <sstream>
#include <string>

using namespace optieditor::npp;

namespace {
constexpr int kOpenFavoritesCommand = 0;
constexpr int kAddCurrentKeyCommand = 1;
constexpr std::uintmax_t kMaximumLogBytes = 1024 * 1024;
std::array<FuncItem, 2> g_commands{};

void OpenFavorites() { ShowFavoritesCommand(); }
void AddCurrentKey() { AddCurrentKeyCommand(); }

std::string ToUtf8(std::wstring_view text) {
    if (text.empty()) return {};
    const auto length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), nullptr, 0, nullptr, nullptr);
    if (length <= 0) return {};
    std::string result(static_cast<std::size_t>(length), '\0');
    if (WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, text.data(), static_cast<int>(text.size()), result.data(), length, nullptr, nullptr) != length) return {};
    return result;
}

std::wstring SafeLogField(std::wstring_view value) {
    std::wstring result;
    result.reserve(std::min<std::size_t>(value.size(), 256));
    for (const auto ch : value) {
        if (result.size() >= 256) break;
        if (ch == L'\t' || ch == L'\r' || ch == L'\n') result.push_back(L' ');
        else if (ch >= 0x20) result.push_back(ch);
    }
    return result;
}

std::wstring Timestamp() {
    SYSTEMTIME now{};
    GetLocalTime(&now);
    std::wostringstream value;
    value << std::setfill(L'0') << std::setw(4) << now.wYear << L'-' << std::setw(2) << now.wMonth << L'-'
          << std::setw(2) << now.wDay << L'T' << std::setw(2) << now.wHour << L':' << std::setw(2) << now.wMinute
          << L':' << std::setw(2) << now.wSecond << L'.' << std::setw(3) << now.wMilliseconds;
    return value.str();
}

bool RotateLogIfNeeded(const std::filesystem::path& path, std::size_t incomingBytes) {
    std::error_code error;
    if (!std::filesystem::exists(path, error)) return !error;
    const auto currentBytes = std::filesystem::file_size(path, error);
    if (error || currentBytes + incomingBytes <= kMaximumLogBytes) return !error;
    auto previous = path;
    previous += L".1";
    std::filesystem::remove(previous, error);
    error.clear();
    return MoveFileExW(path.c_str(), previous.c_str(), MOVEFILE_REPLACE_EXISTING) != FALSE;
}

std::filesystem::path PluginConfigFolder() {
    const auto required = SendMessageW(g_state.notepad._nppHandle, NPPM_GETPLUGINSCONFIGDIR, 0, 0);
    if (required <= 0) return {};
    std::vector<wchar_t> path(static_cast<std::size_t>(required) + 1, L'\0');
    if (!SendMessageW(g_state.notepad._nppHandle, NPPM_GETPLUGINSCONFIGDIR,
                      static_cast<WPARAM>(path.size()), reinterpret_cast<LPARAM>(path.data()))) return {};
    return std::filesystem::path(path.data());
}

void InitializeCommands() {
    lstrcpynW(g_commands[kOpenFavoritesCommand]._itemName, L"OptiEditor Favorites", menuItemSize);
    g_commands[kOpenFavoritesCommand]._pFunc = OpenFavorites;
    g_commands[kOpenFavoritesCommand]._cmdID = kOpenFavoritesCommand;
    lstrcpynW(g_commands[kAddCurrentKeyCommand]._itemName, L"Add Current INI Key to Favorites", menuItemSize);
    g_commands[kAddCurrentKeyCommand]._pFunc = AddCurrentKey;
    g_commands[kAddCurrentKeyCommand]._cmdID = kAddCurrentKeyCommand;
}
}

namespace optieditor::npp {
PluginState g_state{};
HINSTANCE g_module = nullptr;

void InitializePlugin(NppData data) {
    g_state.notepad = data;
    InitializeCommands();
    auto configFolder = PluginConfigFolder();
    if (!configFolder.empty()) {
        g_state.favoritesPath = configFolder / L"OptiEditor" / L"favorites.dat";
        g_state.logPath = g_state.favoritesPath.parent_path() / L"OptiEditor.log";
        try {
            bool fileExists = false;
            g_state.favorites = optieditor::LoadFavorites(g_state.favoritesPath, fileExists);
            if (!fileExists) PersistFavorites();
            LogDiagnostic(L"plugin_initialized", nullptr, nullptr, L"result=ok");
        } catch (const std::exception& error) {
            g_state.favorites = optieditor::DefaultFavorites();
            SetStatus(L"Could not load favorites: " + BytesToWide(error.what(), CP_UTF8));
            LogDiagnostic(L"plugin_initialized", nullptr, nullptr, L"result=favorites_load_failed");
        }
    } else {
        g_state.favorites = optieditor::DefaultFavorites();
        SetStatus(L"Notepad++ did not provide a plugin config directory.");
    }
    RegisterPanel();
    SendMessageW(g_state.notepad._nppHandle, NPPM_ADDSCNMODIFIEDFLAGS, 0,
                 SC_MOD_INSERTTEXT | SC_MOD_DELETETEXT | SC_PERFORMED_UNDO | SC_PERFORMED_REDO);
}

void ShowFavoritesCommand() {
    g_state.wantsPanelVisible = true;
    if (g_state.ready && g_state.panel) {
        const auto doc = GetActiveDocument();
        if (doc && IsOptiScalerDocument(*doc)) {
            SendMessageW(g_state.notepad._nppHandle, NPPM_DMMSHOW, 0, reinterpret_cast<LPARAM>(g_state.panel));
            RefreshPanel();
        } else {
            SetStatus(L"Open OptiScaler.ini to show its favorites.");
        }
    }
}

void AddCurrentKeyCommand() {
    if (!g_state.ready) return;
    const auto document = GetActiveDocument();
    if (!document || !IsOptiScalerDocument(*document)) {
        SetStatus(L"Open OptiScaler.ini before adding a key.");
        return;
    }
    const auto position = static_cast<std::size_t>(SendMessageW(document->scintilla, SCI_GETCURRENTPOS, 0, 0));
    const auto entry = optieditor::FindIniEntryOnLine(document->bytes, position);
    if (!entry) {
        SetStatus(L"The current line is not an active INI key.");
        return;
    }
    if (!optieditor::AddFavorite(g_state.favorites, entry->key)) {
        SetStatus(L"That section and key are already in favorites.");
        return;
    }
    PersistFavorites();
    SetStatus(L"Added [" + BytesToWide(entry->key.section, document->codePage) + L"] " + BytesToWide(entry->key.name, document->codePage) + L".");
    RefreshPanel();
}

std::optional<ActiveDocument> GetActiveDocument() {
    if (!g_state.notepad._nppHandle) return std::nullopt;
    int view = 0;
    if (!SendMessageW(g_state.notepad._nppHandle, NPPM_GETCURRENTSCINTILLA, 0, reinterpret_cast<LPARAM>(&view))) return std::nullopt;
    const auto scintilla = view == 1 ? g_state.notepad._scintillaSecondHandle : g_state.notepad._scintillaMainHandle;
    if (!scintilla || !IsWindow(scintilla)) return std::nullopt;

    const auto bufferId = static_cast<UINT_PTR>(SendMessageW(g_state.notepad._nppHandle, NPPM_GETCURRENTBUFFERID, 0, 0));
    if (bufferId == 0) return std::nullopt;
    const auto pathLength = SendMessageW(g_state.notepad._nppHandle, NPPM_GETFULLPATHFROMBUFFERID, static_cast<WPARAM>(bufferId), 0);
    std::wstring fullPath;
    if (pathLength > 0) {
        std::vector<wchar_t> path(static_cast<std::size_t>(pathLength) + 1, L'\0');
        const auto copied = SendMessageW(g_state.notepad._nppHandle, NPPM_GETFULLPATHFROMBUFFERID,
                                         static_cast<WPARAM>(bufferId), reinterpret_cast<LPARAM>(path.data()));
        if (copied > 0) fullPath.assign(path.data(), static_cast<std::size_t>(copied));
    }

    ActiveDocument document;
    document.scintilla = scintilla;
    document.bufferId = bufferId;
    document.documentPointer = static_cast<sptr_t>(SendMessageW(scintilla, SCI_GETDOCPOINTER, 0, 0));
    document.codePage = static_cast<int>(SendMessageW(scintilla, SCI_GETCODEPAGE, 0, 0));
    if (document.codePage == 0) document.codePage = static_cast<int>(GetACP());
    document.readOnly = SendMessageW(scintilla, SCI_GETREADONLY, 0, 0) != 0;
    document.fullPath = std::move(fullPath);
    const auto length = static_cast<Sci_Position>(SendMessageW(scintilla, SCI_GETLENGTH, 0, 0));
    if (length < 0 || length > 64 * 1024 * 1024) return std::nullopt;
    document.bytes.resize(static_cast<std::size_t>(length) + 1);
    SendMessageW(scintilla, SCI_GETTEXT, static_cast<WPARAM>(length + 1), reinterpret_cast<LPARAM>(document.bytes.data()));
    document.bytes.resize(static_cast<std::size_t>(length));
    return document;
}

bool IsOptiScalerDocument(const ActiveDocument& document) {
    if (document.fullPath.empty()) return false;
    const auto fileName = std::filesystem::path(document.fullPath).filename().wstring();
    return CompareStringOrdinal(fileName.c_str(), static_cast<int>(fileName.size()), L"OptiScaler.ini", -1, TRUE) == CSTR_EQUAL;
}

std::wstring BytesToWide(std::string_view bytes, int codePage) {
    if (bytes.empty()) return {};
    const auto page = codePage <= 0 ? static_cast<int>(GetACP()) : codePage;
    const auto flags = page == CP_UTF8 ? MB_ERR_INVALID_CHARS : 0;
    const auto required = MultiByteToWideChar(page, flags, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
    if (required <= 0) {
        const auto fallback = MultiByteToWideChar(page, 0, bytes.data(), static_cast<int>(bytes.size()), nullptr, 0);
        if (fallback <= 0) return L"�";
        std::wstring result(static_cast<std::size_t>(fallback), L'\0');
        MultiByteToWideChar(page, 0, bytes.data(), static_cast<int>(bytes.size()), result.data(), fallback);
        return result;
    }
    std::wstring result(static_cast<std::size_t>(required), L'\0');
    MultiByteToWideChar(page, flags, bytes.data(), static_cast<int>(bytes.size()), result.data(), required);
    return result;
}

std::string WideToBytes(std::wstring_view text, int codePage, bool& success) {
    success = false;
    if (text.empty()) { success = true; return {}; }
    const auto page = codePage <= 0 ? static_cast<int>(GetACP()) : codePage;
    const auto flags = page == CP_UTF8 ? WC_ERR_INVALID_CHARS : WC_NO_BEST_FIT_CHARS;
    BOOL usedDefault = FALSE;
    const auto required = WideCharToMultiByte(page, flags, text.data(), static_cast<int>(text.size()), nullptr, 0,
                                               page == CP_UTF8 ? nullptr : "?", page == CP_UTF8 ? nullptr : &usedDefault);
    if (required <= 0) return {};
    std::string result(static_cast<std::size_t>(required), '\0');
    const auto copied = WideCharToMultiByte(page, flags, text.data(), static_cast<int>(text.size()), result.data(), required,
                                             page == CP_UTF8 ? nullptr : "?", page == CP_UTF8 ? nullptr : &usedDefault);
    success = copied == required && !usedDefault;
    if (!success) result.clear();
    return result;
}

std::wstring EntryValueToWide(std::string_view text, const IniKey& key, int codePage, bool* duplicate) {
    const auto matches = optieditor::FindIniEntries(text, key);
    if (duplicate) *duplicate = matches.size() > 1;
    return matches.size() == 1 ? BytesToWide(matches.front().value, codePage) : std::wstring{};
}

void PersistFavorites() {
    if (g_state.favoritesPath.empty()) return;
    try {
        optieditor::SaveFavorites(g_state.favoritesPath, g_state.favorites);
    } catch (const std::exception& error) {
        SetStatus(L"Could not save favorites: " + BytesToWide(error.what(), CP_UTF8));
        LogDiagnostic(L"favorites_save_failed", nullptr, nullptr, L"result=config_write_failed");
    }
}

void LogDiagnostic(std::wstring_view event, const ActiveDocument* document, const IniKey* key, std::wstring_view details) {
    if (g_state.logPath.empty()) return;
    try {
        std::wostringstream line;
        line << Timestamp() << L"\tversion=" << OPTIEDITOR_NPP_VERSION
#ifdef NDEBUG
             << L"\tbuild=release"
#else
             << L"\tbuild=debug"
#endif
             << L"\tevent=" << SafeLogField(event);
        if (document) {
            const auto fileName = document->fullPath.empty() ? L"<untitled>" : std::filesystem::path(document->fullPath).filename().wstring();
            line << L"\tbuffer=" << document->bufferId << L"\tfile=" << SafeLogField(fileName);
        }
        if (key) {
            const auto codePage = document ? document->codePage : CP_UTF8;
            line << L"\tsection=" << SafeLogField(BytesToWide(key->section, codePage)) << L"\tkey=" << SafeLogField(BytesToWide(key->name, codePage));
        }
        if (!details.empty()) line << L'\t' << SafeLogField(details);
        line << L"\r\n";
        const auto bytes = ToUtf8(line.str());
        if (bytes.empty() || !RotateLogIfNeeded(g_state.logPath, bytes.size())) return;
        std::ofstream output(g_state.logPath, std::ios::binary | std::ios::app);
        if (output) output.write(bytes.data(), static_cast<std::streamsize>(bytes.size()));
    } catch (...) {
        // Diagnostics must never interfere with Notepad++ editing.
    }
}
}

extern "C" __declspec(dllexport) void setInfo(NppData data) { InitializePlugin(data); }
extern "C" __declspec(dllexport) const wchar_t* getName() { return L"OptiEditor"; }
extern "C" __declspec(dllexport) FuncItem* getFuncsArray(int* count) {
    InitializeCommands();
    if (count) *count = static_cast<int>(g_commands.size());
    return g_commands.data();
}
extern "C" __declspec(dllexport) void beNotified(SCNotification* notification) {
    if (!notification) return;
    const auto code = notification->nmhdr.code;
    if (code == NPPN_GLOBALMODIFIED || code == NPPN_READONLYCHANGED) {
        if (!g_state.ready) return;
        const auto changedBuffer = reinterpret_cast<UINT_PTR>(notification->nmhdr.hwndFrom);
        const auto activeBuffer = static_cast<UINT_PTR>(SendMessageW(
            g_state.notepad._nppHandle, NPPM_GETCURRENTBUFFERID, 0, 0));
        if (changedBuffer == activeBuffer) DocumentSwitched();
        return;
    }
    if (notification->nmhdr.hwndFrom == g_state.notepad._nppHandle) {
        switch (code) {
        case NPPN_READY: PluginReady(); break;
        case NPPN_BUFFERACTIVATED:
        case NPPN_FILEOPENED:
        case NPPN_FILECLOSED: DocumentSwitched(); break;
        case NPPN_FILESAVED:
        case NPPN_FILERENAMED: DocumentSwitched(); break;
        case NPPN_DARKMODECHANGED:
            RefreshTheme();
            break;
        case NPPN_SHUTDOWN: PluginShutdown(); break;
        default: break;
        }
    } else if (notification->nmhdr.code == SCN_MODIFIED) {
        ScintillaChanged(reinterpret_cast<HWND>(notification->nmhdr.hwndFrom));
    }
}
extern "C" __declspec(dllexport) LRESULT messageProc(UINT, WPARAM, LPARAM) { return 0; }
extern "C" __declspec(dllexport) BOOL isUnicode() { return TRUE; }

BOOL WINAPI DllMain(HINSTANCE instance, DWORD reason, LPVOID) {
    if (reason == DLL_PROCESS_ATTACH) {
        g_module = instance;
        DisableThreadLibraryCalls(instance);
    }
    return TRUE;
}
