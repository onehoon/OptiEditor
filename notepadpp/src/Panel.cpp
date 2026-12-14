#include "PluginInternal.h"
#include "OptiEditor/IniBuffer.h"
#include "OptiEditor/Schema.h"
#include "Docking.h"
#include "Resource.h"

#include <algorithm>
#include <commctrl.h>
#include <cwctype>
#include <stdexcept>
#include <windowsx.h>

namespace optieditor::npp {
namespace {
constexpr wchar_t kPanelClass[] = L"OptiEditorFavoritesDockPanel";
constexpr wchar_t kRowsClass[] = L"OptiEditorFavoritesRows";
constexpr int kTopHeight = 72;
constexpr int kRowHeight = 70;
constexpr int kAddKeys = 101, kAddCurrent = 102, kRestore = 103, kApply = 104, kStatus = 105, kRows = 106;
constexpr int kEditorBase = 3000, kRemoveBase = 4000, kGripBase = 5000;
constexpr UINT WM_APP_REFRESH_ROWS = WM_APP + 11;
constexpr UINT WM_APP_COMMIT_ROW = WM_APP + 13;
constexpr UINT WM_APP_CANCEL_ROW = WM_APP + 14;
constexpr UINT WM_APP_GRIP_END = WM_APP + 17;

struct RowWidget { IniKey key; std::size_t favoriteIndex = 0; bool duplicate = false; HWND grip = nullptr; HWND label = nullptr; HWND editor = nullptr; HWND remove = nullptr; };
struct VisibleFavorite { IniKey key; std::size_t favoriteIndex = 0; std::string rawValue; bool duplicate = false; };
struct AddDialogState { UINT_PTR bufferId = 0; int codePage = CP_ACP; std::vector<IniKey> keys; };
std::vector<RowWidget> g_rows;
HWND g_emptyMessage = nullptr;

LRESULT CALLBACK RowsWindowProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK PanelWindowProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK ComboEditSubclass(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
LRESULT CALLBACK GripSubclass(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
INT_PTR CALLBACK AddFavoriteDialogProc(HWND, UINT, WPARAM, LPARAM);

std::wstring GetText(HWND window) {
    const auto length = GetWindowTextLengthW(window);
    std::wstring value(static_cast<std::size_t>(length) + 1, L'\0');
    const auto copied = GetWindowTextW(window, value.data(), length + 1);
    value.resize(static_cast<std::size_t>(std::max(copied, 0)));
    return value;
}
std::wstring Lower(std::wstring value) {
    std::transform(value.begin(), value.end(), value.begin(), [](wchar_t ch) { return static_cast<wchar_t>(std::towlower(ch)); });
    return value;
}
std::wstring KeyCaption(const IniKey& key, int codePage) {
    return L"[" + BytesToWide(key.section, codePage) + L"] " + BytesToWide(key.name, codePage);
}
std::vector<std::string> OptionsFor(const SchemaSetting* setting) {
    if (!setting) return {};
    return EditorOptions(*setting);
}
PendingEdit* FindPending(const IniKey& key) {
    const auto it = std::find_if(g_state.pending.begin(), g_state.pending.end(), [&](const auto& value) { return optieditor::SameIniKey(value.key, key); });
    return it == g_state.pending.end() ? nullptr : &*it;
}
const PendingEdit* FindPendingConst(const IniKey& key) {
    const auto it = std::find_if(g_state.pending.begin(), g_state.pending.end(), [&](const auto& value) { return optieditor::SameIniKey(value.key, key); });
    return it == g_state.pending.end() ? nullptr : &*it;
}
void RemovePending(const IniKey& key) {
    std::erase_if(g_state.pending, [&](const auto& item) { return optieditor::SameIniKey(item.key, key); });
    if (g_state.pending.empty()) g_state.pendingBuffer = 0;
}
void ReconcilePending(const ActiveDocument& document) {
    if (g_state.applyingPending || g_state.pending.empty() || g_state.pendingBuffer != document.bufferId) return;
    const auto previousSize = g_state.pending.size();
    std::erase_if(g_state.pending, [&](const auto& pending) {
        return !optieditor::HasUniqueIniValue(document.bytes, pending.key, pending.originalRawValue);
    });
    if (g_state.pending.size() == previousSize) return;
    if (g_state.pending.empty()) g_state.pendingBuffer = 0;
    SetStatus(L"A pending edit was discarded because its live value changed in the document.");
}
std::vector<VisibleFavorite> BuildVisibleFavorites(const ActiveDocument* document) {
    std::vector<VisibleFavorite> result;
    if (!document || !IsOptiScalerDocument(*document)) return result;
    const auto entries = optieditor::ParseIniBuffer(document->bytes);
    for (std::size_t index = 0; index < g_state.favorites.size(); ++index) {
        std::vector<const IniEntry*> matches;
        for (const auto& entry : entries) if (optieditor::SameIniKey(entry.key, g_state.favorites[index])) matches.push_back(&entry);
        if (matches.empty()) continue;
        result.push_back({g_state.favorites[index], index, matches.size() == 1 ? matches.front()->value : std::string{}, matches.size() > 1});
    }
    return result;
}
bool IsCombo(HWND editor) {
    wchar_t name[32]{};
    GetClassNameW(editor, name, static_cast<int>(std::size(name)));
    return wcscmp(name, WC_COMBOBOXW) == 0;
}
void SetEditorText(HWND editor, const std::wstring& value) {
    SetWindowTextW(editor, value.c_str());
    if (IsCombo(editor)) SendMessageW(editor, CB_SETEDITSEL, 0, MAKELPARAM(-1, 0));
}
void DestroyRows() {
    for (auto& row : g_rows) { if (row.grip) DestroyWindow(row.grip); if (row.label) DestroyWindow(row.label); if (row.editor) DestroyWindow(row.editor); if (row.remove) DestroyWindow(row.remove); }
    g_rows.clear();
    if (g_emptyMessage) { DestroyWindow(g_emptyMessage); g_emptyMessage = nullptr; }
}
void UpdateScrollRange(HWND window) {
    RECT client{}; GetClientRect(window, &client);
    const int totalHeight = static_cast<int>(g_rows.size()) * kRowHeight + 8;
    SCROLLINFO current{}; current.cbSize = sizeof(current); current.fMask = SIF_POS;
    GetScrollInfo(window, SB_VERT, &current);
    const int maximum = std::max(totalHeight - static_cast<int>(client.bottom), 0);
    SCROLLINFO info{}; info.cbSize = sizeof(info); info.fMask = SIF_RANGE | SIF_PAGE | SIF_POS;
    info.nMin = 0; info.nMax = std::max(totalHeight - 1, 0); info.nPage = static_cast<UINT>(std::max(static_cast<int>(client.bottom), 0));
    info.nPos = std::clamp(current.nPos, 0, maximum);
    SetScrollInfo(window, SB_VERT, &info, TRUE);
    ShowScrollBar(window, SB_VERT, totalHeight > client.bottom);
}
void LayoutRows(HWND window) {
    UpdateScrollRange(window);
    SCROLLINFO scroll{}; scroll.cbSize = sizeof(scroll); scroll.fMask = SIF_POS; GetScrollInfo(window, SB_VERT, &scroll);
    RECT client{}; GetClientRect(window, &client);
    const int width = std::max(static_cast<int>(client.right) - 8, 180);
    for (std::size_t i = 0; i < g_rows.size(); ++i) {
        const int y = 5 + static_cast<int>(i) * kRowHeight - scroll.nPos, removeX = width - 28;
        MoveWindow(g_rows[i].grip, 4, y + 3, 22, 22, TRUE);
        MoveWindow(g_rows[i].label, 30, y + 3, std::max(removeX - 32, 70), 22, TRUE);
        MoveWindow(g_rows[i].remove, removeX, y + 2, 24, 22, TRUE);
        MoveWindow(g_rows[i].editor, 30, y + 29, std::max(width - 34, 140), 26, TRUE);
    }
}
void CreateRows(HWND window, const std::vector<VisibleFavorite>& favorites, const ActiveDocument* document) {
    DestroyRows();
    SCROLLINFO reset{}; reset.cbSize = sizeof(reset); reset.fMask = SIF_POS; reset.nPos = 0; SetScrollInfo(window, SB_VERT, &reset, TRUE);
    if (favorites.empty()) {
        const wchar_t* message = document && IsOptiScalerDocument(*document) ? L"No saved favorites are present in this document." : L"Open OptiScaler.ini to view its saved favorites.";
        g_emptyMessage = CreateWindowExW(0, L"STATIC", message, WS_CHILD | WS_VISIBLE | SS_LEFT, 8, 8, 310, 42, window, nullptr, g_module, nullptr);
        if (g_emptyMessage) SendMessageW(g_emptyMessage, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        UpdateScrollRange(window); return;
    }
    g_state.rebuilding = true;
    for (std::size_t i = 0; i < favorites.size(); ++i) {
        const auto& favorite = favorites[i]; const int y = 5 + static_cast<int>(i) * kRowHeight;
        RowWidget row{favorite.key, favorite.favoriteIndex, favorite.duplicate};
        const int gripId = kGripBase + static_cast<int>(i), editorId = kEditorBase + static_cast<int>(i), removeId = kRemoveBase + static_cast<int>(i);
        row.grip = CreateWindowExW(0, L"STATIC", L"≡", WS_CHILD | WS_VISIBLE | SS_CENTER | SS_NOTIFY, 4, y + 3, 22, 22, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(gripId)), g_module, nullptr);
        if (row.grip) SetWindowSubclass(row.grip, GripSubclass, static_cast<UINT_PTR>(gripId), static_cast<DWORD_PTR>(row.favoriteIndex));
        auto caption = KeyCaption(favorite.key, document ? document->codePage : CP_UTF8);
        if (favorite.duplicate) caption += L"  (duplicate; read only)";
        row.label = CreateWindowExW(0, L"STATIC", caption.c_str(), WS_CHILD | WS_VISIBLE | SS_LEFT, 30, y + 3, 240, 22, window, nullptr, g_module, nullptr);
        if (row.label) SendMessageW(row.label, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        row.remove = CreateWindowExW(0, L"BUTTON", L"×", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, y + 2, 24, 22, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(removeId)), g_module, nullptr);
        if (row.remove) SendMessageW(row.remove, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        std::wstring value;
        if (const auto* pending = FindPendingConst(favorite.key)) value = pending->value;
        else if (!favorite.duplicate && document) value = BytesToWide(favorite.rawValue, document->codePage);
        const auto* setting = FindSchemaSetting(favorite.key.section, favorite.key.name);
        const auto options = OptionsFor(setting);
        const bool combo = setting && (setting->supportsAuto || setting->valueType == "boolean" || setting->valueType == "enum" || !options.empty());
        const DWORD editorStyle = WS_CHILD | WS_VISIBLE | WS_TABSTOP | (combo ? CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL : ES_AUTOHSCROLL | WS_BORDER);
        row.editor = CreateWindowExW(WS_EX_CLIENTEDGE, combo ? WC_COMBOBOXW : L"EDIT", L"", editorStyle, 30, y + 29, 250, combo ? 170 : 24,
                                     window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(editorId)), g_module, nullptr);
        if (row.editor) {
            SendMessageW(row.editor, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
            if (combo) {
                SendMessageW(row.editor, CB_LIMITTEXT, 2048, 0);
                for (const auto& option : options) { const auto wide = BytesToWide(option, CP_UTF8); SendMessageW(row.editor, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wide.c_str())); }
                const auto edit = GetWindow(row.editor, GW_CHILD);
                if (edit) SetWindowSubclass(edit, ComboEditSubclass, static_cast<UINT_PTR>(editorId), static_cast<DWORD_PTR>(editorId));
            } else SendMessageW(row.editor, EM_LIMITTEXT, 2048, 0);
            SetEditorText(row.editor, value);
            EnableWindow(row.editor, !favorite.duplicate && document && !document->readOnly);
        }
        EnableWindow(row.remove, TRUE);
        g_rows.push_back(std::move(row));
    }
    g_state.rebuilding = false;
    LayoutRows(window);
}
bool SameVisibleRows(const std::vector<VisibleFavorite>& favorites) {
    if (favorites.empty()) return g_rows.empty() && g_emptyMessage != nullptr;
    if (g_emptyMessage || favorites.size() != g_rows.size()) return false;
    for (std::size_t i = 0; i < favorites.size(); ++i)
        if (!optieditor::SameIniKey(favorites[i].key, g_rows[i].key) || favorites[i].favoriteIndex != g_rows[i].favoriteIndex || favorites[i].duplicate != g_rows[i].duplicate) return false;
    return true;
}
void UpdateRows(const std::vector<VisibleFavorite>& favorites, const ActiveDocument* document) {
    g_state.rebuilding = true;
    for (std::size_t i = 0; i < g_rows.size(); ++i) {
        auto& row = g_rows[i];
        if (const auto* pending = FindPendingConst(row.key)) SetEditorText(row.editor, pending->value);
        else if (!row.duplicate && document) SetEditorText(row.editor, BytesToWide(favorites[i].rawValue, document->codePage));
        EnableWindow(row.editor, !row.duplicate && document && !document->readOnly);
        EnableWindow(row.remove, TRUE);
    }
    g_state.rebuilding = false;
}
void RefreshRowsNow(HWND window) {
    const auto document = GetActiveDocument();
    const auto favorites = BuildVisibleFavorites(document ? &*document : nullptr);
    if (!SameVisibleRows(favorites)) CreateRows(window, favorites, document ? &*document : nullptr);
    else UpdateRows(favorites, document ? &*document : nullptr);
}
void StageRow(std::size_t rowIndex) {
    if (rowIndex >= g_rows.size() || g_state.rebuilding) return;
    const auto& row = g_rows[rowIndex];
    const auto document = GetActiveDocument();
    if (!document || !IsOptiScalerDocument(*document) || document->bufferId != g_state.activeBuffer || row.duplicate || document->readOnly) return;
    const auto value = GetText(row.editor);
    if (g_state.pending.empty()) g_state.pendingBuffer = document->bufferId;
    if (g_state.pendingBuffer != document->bufferId) { g_state.pending.clear(); g_state.pendingBuffer = document->bufferId; }
    const auto live = optieditor::FindIniEntries(document->bytes, row.key);
    if (live.size() != 1) {
        RemovePending(row.key);
        SetStatus(L"The live key is missing or duplicated; no value was staged.");
        RefreshPanel();
        return;
    }
    if (BytesToWide(live.front().value, document->codePage) == value) RemovePending(row.key);
    else if (auto* pending = FindPending(row.key)) pending->value = value;
    else g_state.pending.push_back({row.key, value, live.front().value});
    SetStatus(g_state.pending.empty() ? L"Live values update as the document changes." : std::to_wstring(g_state.pending.size()) + L" pending value(s). Select Apply changes to edit the buffer.");
}
void DiscardRow(std::size_t rowIndex) {
    if (rowIndex >= g_rows.size()) return;
    RemovePending(g_rows[rowIndex].key);
    SetStatus(L"Pending value canceled.");
    RefreshPanel();
}
void ApplyPending(const IniKey* onlyKey = nullptr) {
    if (g_state.pending.empty()) { SetStatus(L"There are no pending values."); return; }
    const auto original = GetActiveDocument();
    if (!original || !IsOptiScalerDocument(*original) || original->bufferId != g_state.activeBuffer ||
        (g_state.pendingBuffer != 0 && g_state.pendingBuffer != original->bufferId)) {
        g_state.pending.clear(); g_state.pendingBuffer = 0;
        SetStatus(L"The active document changed; pending values were discarded."); RefreshPanel(); return;
    }
    if (original->readOnly) { SetStatus(L"The active document is read only."); return; }

    std::vector<IniKey> completed;
    std::vector<IniKey> discarded;
    std::vector<std::wstring> issues;
    struct ApplyingPendingGuard {
        ApplyingPendingGuard() { g_state.applyingPending = true; }
        ~ApplyingPendingGuard() { g_state.applyingPending = false; }
    } applyingPendingGuard;
    SendMessageW(original->scintilla, SCI_BEGINUNDOACTION, 0, 0);
    for (const auto& pending : g_state.pending) {
        if (onlyKey && !optieditor::SameIniKey(pending.key, *onlyKey)) continue;
        auto current = GetActiveDocument();
        if (!current || current->bufferId != original->bufferId || current->documentPointer != original->documentPointer || !IsOptiScalerDocument(*current)) {
            SendMessageW(original->scintilla, SCI_ENDUNDOACTION, 0, 0);
            g_state.pending.clear(); g_state.pendingBuffer = 0;
            SetStatus(L"The active document changed; pending values were discarded."); RefreshPanel(); return;
        }
        if (current->readOnly) { issues.push_back(L"Read only: " + KeyCaption(pending.key, current->codePage)); continue; }
        const auto entries = optieditor::FindIniEntries(current->bytes, pending.key);
        if (entries.size() != 1 || entries.front().value != pending.originalRawValue) {
            discarded.push_back(pending.key);
            issues.push_back(L"Live value changed; pending edit discarded: " + KeyCaption(pending.key, current->codePage));
            continue;
        }
        bool validEncoding = false;
        const auto candidate = WideToBytes(pending.value, current->codePage, validEncoding);
        if (!validEncoding) { issues.push_back(L"Value is not representable in this document's encoding: " + KeyCaption(pending.key, current->codePage)); continue; }
        bool validUtf8 = false;
        const auto candidateUtf8 = WideToBytes(pending.value, CP_UTF8, validUtf8);
        std::string validationError;
        if (!validUtf8 || !optieditor::ValidateSettingValue(FindSchemaSetting(pending.key.section, pending.key.name), candidateUtf8, &validationError)) {
            issues.push_back(KeyCaption(pending.key, current->codePage) + L": " + BytesToWide(validationError, CP_UTF8));
            continue;
        }
        if (entries.front().value == candidate) { completed.push_back(pending.key); continue; }

        current = GetActiveDocument();
        if (!current || current->bufferId != original->bufferId || current->documentPointer != original->documentPointer || current->readOnly || !IsOptiScalerDocument(*current)) {
            SendMessageW(original->scintilla, SCI_ENDUNDOACTION, 0, 0);
            g_state.pending.clear(); g_state.pendingBuffer = 0;
            SetStatus(L"The active document changed before the edit; pending values were discarded."); RefreshPanel(); return;
        }
        const auto latest = optieditor::FindIniEntries(current->bytes, pending.key);
        if (latest.size() != 1 || latest.front().value != pending.originalRawValue) {
            discarded.push_back(pending.key);
            issues.push_back(L"Live value changed; pending edit discarded: " + KeyCaption(pending.key, current->codePage));
            continue;
        }
        SendMessageW(current->scintilla, SCI_SETTARGETSTART, static_cast<WPARAM>(latest.front().valueStart), 0);
        SendMessageW(current->scintilla, SCI_SETTARGETEND, static_cast<WPARAM>(latest.front().valueStart + latest.front().valueLength), 0);
        const auto replaced = SendMessageW(current->scintilla, SCI_REPLACETARGET, static_cast<WPARAM>(candidate.size()), reinterpret_cast<LPARAM>(candidate.c_str()));
        if (replaced < 0) issues.push_back(L"Scintilla rejected the edit: " + KeyCaption(pending.key, current->codePage));
        else completed.push_back(pending.key);
    }
    SendMessageW(original->scintilla, SCI_ENDUNDOACTION, 0, 0);
    for (const auto& key : completed) RemovePending(key);
    for (const auto& key : discarded) RemovePending(key);
    if (g_state.pending.empty()) g_state.pendingBuffer = 0;
    if (issues.empty()) SetStatus(completed.empty() ? L"No values changed." : L"Applied " + std::to_wstring(completed.size()) + L" value(s) to the active buffer. Press Ctrl+S to save the file.");
    else SetStatus((completed.empty() ? L"No values applied. " : L"Applied " + std::to_wstring(completed.size()) + L" value(s). ") + issues.front());
    RefreshPanel();
}
void RemoveFavoriteAt(std::size_t rowIndex) {
    if (rowIndex >= g_rows.size()) return;
    const auto favoriteIndex = g_rows[rowIndex].favoriteIndex;
    if (favoriteIndex >= g_state.favorites.size()) return;
    const auto removed = g_state.favorites[favoriteIndex];
    optieditor::RemoveFavorite(g_state.favorites, favoriteIndex);
    RemovePending(removed);
    PersistFavorites();
    SetStatus(L"Favorite removed; the document was not changed.");
    RefreshPanel();
}
void RestoreFavorites() {
    const auto defaults = optieditor::DefaultFavorites();
    std::erase_if(g_state.pending, [&](const auto& pending) {
        return std::none_of(defaults.begin(), defaults.end(), [&](const auto& key) { return optieditor::SameIniKey(pending.key, key); });
    });
    if (g_state.pending.empty()) g_state.pendingBuffer = 0;
    g_state.favorites = defaults;
    PersistFavorites();
    SetStatus(L"Default favorites restored; live document values were not changed.");
    RefreshPanel();
}
void RefreshDialogList(HWND dialog, AddDialogState& state) {
    const auto query = Lower(GetText(GetDlgItem(dialog, IDC_FAVORITE_SEARCH)));
    const auto list = GetDlgItem(dialog, IDC_FAVORITE_KEYS);
    SendMessageW(list, LB_RESETCONTENT, 0, 0);
    for (std::size_t i = 0; i < state.keys.size(); ++i) {
        const auto caption = KeyCaption(state.keys[i], state.codePage);
        if (!query.empty() && Lower(caption).find(query) == std::wstring::npos) continue;
        const auto item = SendMessageW(list, LB_ADDSTRING, 0, reinterpret_cast<LPARAM>(caption.c_str()));
        if (item == LB_ERR || item == LB_ERRSPACE) continue;
        SendMessageW(list, LB_SETITEMDATA, static_cast<WPARAM>(item), static_cast<LPARAM>(i));
    }
    if (SendMessageW(list, LB_GETCOUNT, 0, 0) > 0) SendMessageW(list, LB_SETCURSEL, 0, 0);
    EnableWindow(GetDlgItem(dialog, IDC_FAVORITE_ADD), SendMessageW(list, LB_GETCOUNT, 0, 0) > 0);
}
INT_PTR CALLBACK AddFavoriteDialogProc(HWND dialog, UINT message, WPARAM wParam, LPARAM lParam) {
    auto* state = reinterpret_cast<AddDialogState*>(GetWindowLongPtrW(dialog, DWLP_USER));
    if (message == WM_INITDIALOG) {
        state = reinterpret_cast<AddDialogState*>(lParam);
        SetWindowLongPtrW(dialog, DWLP_USER, reinterpret_cast<LONG_PTR>(state));
        const auto document = GetActiveDocument();
        if (!document || !IsOptiScalerDocument(*document) || document->bufferId != state->bufferId) { EndDialog(dialog, IDCANCEL); return TRUE; }
        state->codePage = document->codePage;
        for (const auto& entry : optieditor::ParseIniBuffer(document->bytes)) {
            if (std::none_of(g_state.favorites.begin(), g_state.favorites.end(), [&](const auto& key) { return optieditor::SameIniKey(key, entry.key); }))
                optieditor::AddFavorite(state->keys, entry.key);
        }
        RefreshDialogList(dialog, *state);
        SetFocus(GetDlgItem(dialog, IDC_FAVORITE_SEARCH));
        return FALSE;
    }
    if (!state) return FALSE;
    if (message == WM_COMMAND) {
        const auto id = LOWORD(wParam), code = HIWORD(wParam);
        if (id == IDC_FAVORITE_SEARCH && code == EN_CHANGE) { RefreshDialogList(dialog, *state); return TRUE; }
        if (id == IDC_FAVORITE_KEYS && code == LBN_DBLCLK) { SendMessageW(dialog, WM_COMMAND, MAKEWPARAM(IDC_FAVORITE_ADD, BN_CLICKED), 0); return TRUE; }
        if (id == IDC_FAVORITE_ADD && (code == BN_CLICKED || code == 0)) {
            const auto list = GetDlgItem(dialog, IDC_FAVORITE_KEYS);
            const auto selection = SendMessageW(list, LB_GETCURSEL, 0, 0);
            if (selection == LB_ERR) return TRUE;
            const auto index = static_cast<std::size_t>(SendMessageW(list, LB_GETITEMDATA, static_cast<WPARAM>(selection), 0));
            if (index >= state->keys.size()) return TRUE;
            const auto document = GetActiveDocument();
            if (!document || document->bufferId != state->bufferId || !IsOptiScalerDocument(*document)) {
                SetStatus(L"The active document changed; no favorite was added."); EndDialog(dialog, IDCANCEL); return TRUE;
            }
            if (optieditor::AddFavorite(g_state.favorites, state->keys[index])) {
                PersistFavorites(); SetStatus(L"Favorite added; the document was not changed."); RefreshPanel();
            }
            EndDialog(dialog, IDOK); return TRUE;
        }
        if (id == IDCANCEL) { EndDialog(dialog, IDCANCEL); return TRUE; }
    }
    if (message == WM_CLOSE) { EndDialog(dialog, IDCANCEL); return TRUE; }
    return FALSE;
}
void OpenAddFavoriteDialog() {
    const auto document = GetActiveDocument();
    if (!document || !IsOptiScalerDocument(*document)) { SetStatus(L"Open OptiScaler.ini before browsing its keys."); return; }
    AddDialogState state; state.bufferId = document->bufferId; state.codePage = document->codePage;
    DialogBoxParamW(g_module, MAKEINTRESOURCEW(IDD_ADD_FAVORITE), g_state.panel, AddFavoriteDialogProc, reinterpret_cast<LPARAM>(&state));
}
LRESULT CALLBACK ComboEditSubclass(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR controlId) {
    if (message == WM_KEYDOWN && (wParam == VK_RETURN || wParam == VK_ESCAPE)) {
        const auto combo = GetParent(window), rows = GetParent(combo);
        SendMessageW(rows, wParam == VK_RETURN ? WM_APP_COMMIT_ROW : WM_APP_CANCEL_ROW, controlId, 0);
        return 0;
    }
    return DefSubclassProc(window, message, wParam, lParam);
}
LRESULT CALLBACK GripSubclass(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR favoriteIndex) {
    const auto rows = GetParent(window);
    if (message == WM_LBUTTONDOWN) { SetCapture(window); return 0; }
    if (message == WM_LBUTTONUP && GetCapture() == window) {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; MapWindowPoints(window, rows, &point, 1);
        ReleaseCapture(); SendMessageW(rows, WM_APP_GRIP_END, static_cast<WPARAM>(favoriteIndex), point.y); return 0;
    }
    return DefSubclassProc(window, message, wParam, lParam);
}
LRESULT CALLBACK RowsWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_SIZE: LayoutRows(window); return 0;
    case WM_APP_REFRESH_ROWS: RefreshRowsNow(window); return 0;
    case WM_VSCROLL: {
        SCROLLINFO info{}; info.cbSize = sizeof(info); info.fMask = SIF_ALL; GetScrollInfo(window, SB_VERT, &info); const auto previous = info.nPos;
        switch (LOWORD(wParam)) {
        case SB_LINEUP: info.nPos -= kRowHeight / 2; break;
        case SB_LINEDOWN: info.nPos += kRowHeight / 2; break;
        case SB_PAGEUP: info.nPos -= static_cast<int>(info.nPage); break;
        case SB_PAGEDOWN: info.nPos += static_cast<int>(info.nPage); break;
        case SB_THUMBTRACK: info.nPos = info.nTrackPos; break;
        case SB_TOP: info.nPos = info.nMin; break;
        case SB_BOTTOM: info.nPos = info.nMax; break;
        default: break;
        }
        const auto maximum = std::max(info.nMax - static_cast<int>(info.nPage) + 1, 0);
        info.nPos = std::clamp(info.nPos, 0, maximum); SetScrollInfo(window, SB_VERT, &info, TRUE);
        ScrollWindowEx(window, 0, previous - info.nPos, nullptr, nullptr, nullptr, nullptr, SW_SCROLLCHILDREN | SW_INVALIDATE); return 0;
    }
    case WM_MOUSEWHEEL:
        SendMessageW(window, WM_VSCROLL, MAKEWPARAM(GET_WHEEL_DELTA_WPARAM(wParam) > 0 ? SB_LINEUP : SB_LINEDOWN, 0), 0); return 0;
    case WM_APP_GRIP_END: {
        const auto from = static_cast<std::size_t>(wParam);
        if (from >= g_state.favorites.size() || g_rows.empty()) return 0;
        SCROLLINFO info{}; info.cbSize = sizeof(info); info.fMask = SIF_POS; GetScrollInfo(window, SB_VERT, &info);
        const auto targetRow = std::clamp((static_cast<int>(lParam) + info.nPos - 5) / kRowHeight,
                                          0, static_cast<int>(g_rows.size()) - 1);
        if (optieditor::MoveFavorite(g_state.favorites, from, g_rows[static_cast<std::size_t>(targetRow)].favoriteIndex)) {
            PersistFavorites(); SetStatus(L"Favorites reordered; the document was not changed."); RefreshPanel();
        }
        return 0;
    }
    case WM_COMMAND: {
        const auto id = LOWORD(wParam), code = HIWORD(wParam);
        if (id >= kEditorBase && id < kRemoveBase && (code == EN_CHANGE || code == CBN_EDITCHANGE || code == CBN_SELCHANGE)) { StageRow(id - kEditorBase); return 0; }
        if (id >= kRemoveBase && id < kGripBase && code == BN_CLICKED) { RemoveFavoriteAt(id - kRemoveBase); return 0; }
        return 0;
    }
    case WM_APP_COMMIT_ROW: {
        const auto index = static_cast<std::size_t>(wParam - kEditorBase); StageRow(index);
        if (index < g_rows.size() && optieditor::SameIniKey(g_rows[index].key, {"FrameGen", "FGNvngxReplacement"})) ApplyPending(&g_rows[index].key);
        else ApplyPending();
        return 0;
    }
    case WM_APP_CANCEL_ROW: DiscardRow(static_cast<std::size_t>(wParam - kEditorBase)); return 0;
    default: return DefWindowProcW(window, message, wParam, lParam);
    }
}
void LayoutPanel(HWND window) {
    RECT client{}; GetClientRect(window, &client);
    const int width = std::max(static_cast<int>(client.right), 280);
    MoveWindow(GetDlgItem(window, kAddKeys), 8, 8, 92, 25, TRUE);
    MoveWindow(GetDlgItem(window, kAddCurrent), 104, 8, 98, 25, TRUE);
    MoveWindow(GetDlgItem(window, kRestore), 206, 8, std::max(width - 214, 70), 25, TRUE);
    MoveWindow(GetDlgItem(window, kApply), 8, 39, 108, 25, TRUE);
    MoveWindow(g_state.status, 122, 40, std::max(width - 130, 150), 28, TRUE);
    MoveWindow(g_state.rows, 0, kTopHeight, width, std::max(static_cast<int>(client.bottom) - kTopHeight, 80), TRUE);
}
LRESULT CALLBACK PanelWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_NCCREATE: g_state.panel = window; return DefWindowProcW(window, message, wParam, lParam);
    case WM_CREATE: {
        const DWORD style = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON;
        CreateWindowExW(0, L"BUTTON", L"Add keys…", style, 8, 8, 92, 25, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kAddKeys)), g_module, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Add current", style, 104, 8, 98, 25, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kAddCurrent)), g_module, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Restore defaults", style, 206, 8, 124, 25, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kRestore)), g_module, nullptr);
        CreateWindowExW(0, L"BUTTON", L"Apply changes", style, 8, 39, 108, 25, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kApply)), g_module, nullptr);
        g_state.status = CreateWindowExW(0, L"STATIC", g_state.statusText.empty() ? L"Live values update as the document changes." : g_state.statusText.c_str(), WS_CHILD | WS_VISIBLE | SS_LEFT,
                                        122, 40, 220, 28, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kStatus)), g_module, nullptr);
        if (g_state.status) SendMessageW(g_state.status, WM_SETFONT, reinterpret_cast<WPARAM>(GetStockObject(DEFAULT_GUI_FONT)), TRUE);
        g_state.rows = CreateWindowExW(0, kRowsClass, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN,
                                       0, kTopHeight, 340, 300, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kRows)), g_module, nullptr);
        if (!g_state.status || !g_state.rows) return -1;
        LayoutPanel(window); return 0;
    }
    case WM_SIZE: LayoutPanel(window); return 0;
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case kAddKeys: OpenAddFavoriteDialog(); return 0;
        case kAddCurrent: AddCurrentKeyCommand(); return 0;
        case kRestore: RestoreFavorites(); return 0;
        case kApply: ApplyPending(); return 0;
        default: return 0;
        }
    case WM_CLOSE:
        g_state.wantsPanelVisible = false;
        SendMessageW(g_state.notepad._nppHandle, NPPM_DMMHIDE, 0, reinterpret_cast<LPARAM>(window)); return 0;
    case WM_APP_REFRESH_ROWS:
        if (g_state.rows && IsWindow(g_state.rows)) SendMessageW(g_state.rows, WM_APP_REFRESH_ROWS, 0, 0);
        if (g_state.status && !g_state.statusText.empty()) SetWindowTextW(g_state.status, g_state.statusText.c_str());
        return 0;
    default: return DefWindowProcW(window, message, wParam, lParam);
    }
}
void RegisterWindowClass(const wchar_t* name, WNDPROC procedure) {
    WNDCLASSEXW type{}; type.cbSize = sizeof(type); type.lpfnWndProc = procedure; type.hInstance = g_module;
    type.hCursor = LoadCursorW(nullptr, IDC_ARROW); type.hbrBackground = reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1); type.lpszClassName = name;
    if (!RegisterClassExW(&type) && GetLastError() != ERROR_CLASS_ALREADY_EXISTS) throw std::runtime_error("Could not register a panel window class.");
}
}

void RegisterPanel() {
    INITCOMMONCONTROLSEX controls{sizeof(controls), ICC_STANDARD_CLASSES}; InitCommonControlsEx(&controls);
    try { RegisterWindowClass(kRowsClass, RowsWindowProc); RegisterWindowClass(kPanelClass, PanelWindowProc); }
    catch (...) { SetStatus(L"Could not register the OptiEditor panel."); return; }
    g_state.panel = CreateWindowExW(0, kPanelClass, L"OptiEditor", WS_CHILD | WS_CLIPCHILDREN,
                                    0, 0, 360, 600, g_state.notepad._nppHandle, nullptr, g_module, nullptr);
    if (!g_state.panel) { SetStatus(L"Could not create the OptiEditor panel."); return; }
    DockedWidgetData data{};
    data.hClient = g_state.panel; data.pszName = L"OptiEditor"; data.dlgID = 0;
    data.uMask = DWS_DF_CONT_RIGHT; data.pszModuleName = L"OptiEditor.dll";
    if (!SendMessageW(g_state.notepad._nppHandle, NPPM_DMMREGASDCKDLG, 0, reinterpret_cast<LPARAM>(&data))) SetStatus(L"Notepad++ could not register the OptiEditor dock panel.");
}
void PluginReady() { g_state.ready = true; g_state.activeBuffer = 0; DocumentSwitched(); }
void DocumentSwitched() {
    const auto document = GetActiveDocument();
    const auto bufferId = document ? document->bufferId : 0;
    if (!g_state.pending.empty() &&
        (!document || bufferId != g_state.pendingBuffer || !IsOptiScalerDocument(*document))) {
        g_state.pending.clear(); g_state.pendingBuffer = 0; SetStatus(L"Pending values were discarded when the active document changed.");
    } else if (document) {
        ReconcilePending(*document);
    }
    g_state.activeBuffer = bufferId;
    if (document && IsOptiScalerDocument(*document) && g_state.wantsPanelVisible) {
        SendMessageW(g_state.notepad._nppHandle, NPPM_DMMSHOW, 0, reinterpret_cast<LPARAM>(g_state.panel)); RefreshPanel();
    } else if (g_state.panel) SendMessageW(g_state.notepad._nppHandle, NPPM_DMMHIDE, 0, reinterpret_cast<LPARAM>(g_state.panel));
}
void ScintillaChanged(HWND source) {
    if (!g_state.ready) return;
    const auto document = GetActiveDocument();
    if (document && source == document->scintilla) {
        ReconcilePending(*document);
        RefreshPanel();
    }
}
void PluginShutdown() { g_state.pending.clear(); g_state.pendingBuffer = 0; }
void SetStatus(std::wstring text) {
    g_state.statusText = std::move(text);
    if (g_state.status && IsWindow(g_state.status)) SetWindowTextW(g_state.status, g_state.statusText.c_str());
}
void RefreshPanel() { if (g_state.panel && IsWindow(g_state.panel)) SendMessageW(g_state.panel, WM_APP_REFRESH_ROWS, 0, 0); }
}
