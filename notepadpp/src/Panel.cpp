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
constexpr int kSave = 101, kActions = 102, kTitle = 103, kStatus = 104, kRows = 105;
constexpr int kAddKeys = 201, kAddCurrent = 202, kRestore = 203;
constexpr int kEditorBase = 3000, kRemoveBase = 4000, kGripBase = 5000;
constexpr UINT WM_APP_REFRESH_ROWS = WM_APP + 11;
constexpr UINT WM_APP_COMMIT_ROW = WM_APP + 13;
constexpr UINT WM_APP_CANCEL_ROW = WM_APP + 14;
constexpr UINT WM_APP_GRIP_END = WM_APP + 17;

struct RowWidget { IniKey key; std::size_t favoriteIndex = 0; bool duplicate = false; std::wstring section; HWND sectionHeader = nullptr; HWND grip = nullptr; HWND label = nullptr; HWND editor = nullptr; HWND remove = nullptr; int sectionTop = 0; int top = 0; int height = 0; };
struct VisibleFavorite { IniKey key; std::size_t favoriteIndex = 0; std::string rawValue; bool duplicate = false; };
struct AddDialogState { UINT_PTR bufferId = 0; int codePage = CP_ACP; std::vector<IniKey> keys; };
struct DarkModeColors {
    COLORREF background = 0, softerBackground = 0, hotBackground = 0, pureBackground = 0;
    COLORREF errorBackground = 0, text = 0, darkerText = 0, disabledText = 0;
    COLORREF linkText = 0, edge = 0, hotEdge = 0, disabledEdge = 0;
};
struct PanelPalette { COLORREF background = 0, softerBackground = 0, hotBackground = 0, text = 0, mutedText = 0, disabledText = 0, edge = 0; };
std::vector<RowWidget> g_rows;
std::vector<IniKey> g_stalePendingKeys;
UINT_PTR g_rowsBuffer = 0;
bool g_rowsNeedRefresh = true;
HWND g_emptyMessage = nullptr;
HWND g_title = nullptr, g_actions = nullptr;
HFONT g_panelFont = nullptr, g_titleFont = nullptr;
HBRUSH g_backgroundBrush = nullptr;
HBRUSH g_hotBrush = nullptr;
HWND g_hotGrip = nullptr;
PanelPalette g_palette{};
int g_contentHeight = 0;
int g_panelHeaderHeight = 0;
int g_panelDpi = 96;

LRESULT CALLBACK RowsWindowProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK PanelWindowProc(HWND, UINT, WPARAM, LPARAM);
LRESULT CALLBACK ComboEditSubclass(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
LRESULT CALLBACK ComboListSubclass(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
LRESULT CALLBACK TextEditSubclass(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
LRESULT CALLBACK GripSubclass(HWND, UINT, WPARAM, LPARAM, UINT_PTR, DWORD_PTR);
INT_PTR CALLBACK AddFavoriteDialogProc(HWND, UINT, WPARAM, LPARAM);
void LayoutPanel(HWND window);
void LayoutRows(HWND window);
void SavePanel();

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
int Dpi(HWND window) {
    const auto dpi = window && IsWindow(window) ? GetDpiForWindow(window) : 0;
    return dpi > 0 ? static_cast<int>(dpi) : 96;
}
int Scale(int value, HWND window) { return MulDiv(value, Dpi(window), 96); }
void ApplyControlFont(HWND control, HFONT font) {
    if (control && IsWindow(control)) SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
}
void ApplyFonts() {
    if (g_state.panel) {
        ApplyControlFont(g_title, g_titleFont);
        ApplyControlFont(g_state.saveButton, g_panelFont);
        ApplyControlFont(g_actions, g_panelFont);
        ApplyControlFont(g_state.status, g_panelFont);
        ApplyControlFont(g_emptyMessage, g_panelFont);
    }
    for (auto& row : g_rows) {
        ApplyControlFont(row.sectionHeader, g_panelFont);
        ApplyControlFont(row.grip, g_panelFont);
        ApplyControlFont(row.label, g_panelFont);
        ApplyControlFont(row.editor, g_panelFont);
        ApplyControlFont(row.remove, g_panelFont);
    }
}
void RecreateFonts(HWND window) {
    g_panelDpi = Dpi(window);
    LOGFONTW regular{};
    regular.lfHeight = -MulDiv(9, Dpi(window), 72);
    regular.lfQuality = CLEARTYPE_QUALITY;
    lstrcpynW(regular.lfFaceName, L"Segoe UI", LF_FACESIZE);
    auto title = regular;
    title.lfHeight = -MulDiv(11, Dpi(window), 72);
    title.lfWeight = FW_SEMIBOLD;
    const auto nextRegular = CreateFontIndirectW(&regular);
    const auto nextTitle = CreateFontIndirectW(&title);
    if (nextRegular) { if (g_panelFont) DeleteObject(g_panelFont); g_panelFont = nextRegular; }
    if (nextTitle) { if (g_titleFont) DeleteObject(g_titleFont); g_titleFont = nextTitle; }
    ApplyFonts();
}
void RefreshPalette() {
    const bool darkMode = g_state.notepad._nppHandle && SendMessageW(g_state.notepad._nppHandle, NPPM_ISDARKMODEENABLED, 0, 0) != 0;
    if (darkMode) {
        DarkModeColors colors{};
        if (SendMessageW(g_state.notepad._nppHandle, NPPM_GETDARKMODECOLORS, sizeof(colors), reinterpret_cast<LPARAM>(&colors))) {
            g_palette = {colors.background, colors.softerBackground, colors.hotBackground, colors.text, colors.darkerText, colors.disabledText, colors.edge};
        } else {
            g_palette = {RGB(32, 32, 32), RGB(40, 40, 40), RGB(55, 55, 55), RGB(240, 240, 240), RGB(180, 180, 180), RGB(130, 130, 130), RGB(75, 75, 75)};
        }
    } else {
        g_palette = {GetSysColor(COLOR_BTNFACE), GetSysColor(COLOR_WINDOW), GetSysColor(COLOR_3DFACE),
                     GetSysColor(COLOR_BTNTEXT), GetSysColor(COLOR_GRAYTEXT), GetSysColor(COLOR_GRAYTEXT), GetSysColor(COLOR_3DSHADOW)};
    }
    if (g_backgroundBrush) DeleteObject(g_backgroundBrush);
    g_backgroundBrush = CreateSolidBrush(g_palette.background);
    if (g_hotBrush) DeleteObject(g_hotBrush);
    g_hotBrush = CreateSolidBrush(g_palette.hotBackground);
}
HBRUSH ColorControl(HWND, HDC dc, HWND control) {
    const auto className = [&] { wchar_t name[32]{}; GetClassNameW(control, name, static_cast<int>(std::size(name))); return std::wstring(name); }();
    const bool staticText = className == L"Static";
    COLORREF background = control == g_hotGrip ? g_palette.hotBackground : g_palette.background;
    COLORREF foreground = IsWindowEnabled(control) ? g_palette.text : g_palette.disabledText;
    const bool sectionHeading = std::any_of(g_rows.begin(), g_rows.end(), [&](const auto& row) { return row.sectionHeader == control; });
    if (staticText && sectionHeading) foreground = g_palette.mutedText;
    if (staticText && control != g_hotGrip) SetBkMode(dc, TRANSPARENT);
    else SetBkColor(dc, background);
    SetTextColor(dc, foreground);
    const auto brush = control == g_hotGrip ? g_hotBrush : g_backgroundBrush;
    return brush ? brush : reinterpret_cast<HBRUSH>(COLOR_BTNFACE + 1);
}
std::wstring KeyCaption(const IniKey& key, int codePage) {
    return BytesToWide(key.name, codePage);
}
std::wstring QualifiedKeyCaption(const IniKey& key, int codePage) {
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
void MarkStalePending(const IniKey& key) {
    if (std::none_of(g_stalePendingKeys.begin(), g_stalePendingKeys.end(), [&](const auto& item) { return optieditor::SameIniKey(item, key); }))
        g_stalePendingKeys.push_back(key);
}
bool IsStalePending(const IniKey& key) {
    return std::any_of(g_stalePendingKeys.begin(), g_stalePendingKeys.end(), [&](const auto& item) { return optieditor::SameIniKey(item, key); });
}
void ReconcilePending(const ActiveDocument& document) {
    if (g_state.applyingPending || g_state.pending.empty() || g_state.pendingBuffer != document.bufferId) return;
    const auto previousSize = g_state.pending.size();
    std::erase_if(g_state.pending, [&](const auto& pending) {
        if (optieditor::HasUniqueIniValue(document.bytes, pending.key, pending.originalRawValue)) return false;
        MarkStalePending(pending.key);
        const auto matches = optieditor::FindIniEntries(document.bytes, pending.key);
        LogDiagnostic(L"edit_rejected", &document, &pending.key, matches.size() > 1 ? L"result=duplicate_key while_staged=true" : L"result=stale_value while_staged=true");
        return true;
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
    if (!editor || GetText(editor) == value) return;
    SetWindowTextW(editor, value.c_str());
    if (IsCombo(editor)) SendMessageW(editor, CB_SETEDITSEL, 0, MAKELPARAM(-1, 0));
}
void DestroyRows() {
    for (auto& row : g_rows) { if (row.sectionHeader) DestroyWindow(row.sectionHeader); if (row.grip) DestroyWindow(row.grip); if (row.label) DestroyWindow(row.label); if (row.editor) DestroyWindow(row.editor); if (row.remove) DestroyWindow(row.remove); }
    g_rows.clear();
    if (g_emptyMessage) { DestroyWindow(g_emptyMessage); g_emptyMessage = nullptr; }
}
void UpdateScrollRange(HWND window) {
    RECT client{}; GetClientRect(window, &client);
    const int totalHeight = g_contentHeight;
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
    RECT client{}; GetClientRect(window, &client);
    const int width = std::max(static_cast<int>(client.right), Scale(180, window));
    const int margin = Scale(7, window), gripWidth = Scale(22, window), removeWidth = Scale(26, window);
    const bool compact = width >= Scale(440, window);
    const int headerHeight = Scale(23, window), rowHeight = Scale(compact ? 42 : 58, window);
    int y = Scale(5, window);
    std::wstring previousSection;
    for (auto& row : g_rows) {
        const auto& section = row.section;
        const bool newSection = previousSection.empty() || CompareStringOrdinal(previousSection.c_str(), static_cast<int>(previousSection.size()), section.c_str(), static_cast<int>(section.size()), TRUE) != CSTR_EQUAL;
        if (newSection) {
            row.sectionTop = y;
            y += headerHeight;
        }
        row.top = y;
        row.height = rowHeight;
        y += rowHeight;
        previousSection = section;
    }
    g_contentHeight = y + Scale(8, window);
    UpdateScrollRange(window);
    SCROLLINFO scroll{}; scroll.cbSize = sizeof(scroll); scroll.fMask = SIF_POS; GetScrollInfo(window, SB_VERT, &scroll);
    for (auto& row : g_rows) {
        const int rowY = row.top - scroll.nPos;
        const int removeX = width - margin - removeWidth;
        if (row.sectionHeader) MoveWindow(row.sectionHeader, margin, row.sectionTop - scroll.nPos, std::max(width - margin * 2, 1), headerHeight, TRUE);
        if (compact) {
            const int labelX = margin + gripWidth + Scale(4, window);
            const int available = std::max(removeX - labelX - Scale(12, window), Scale(100, window));
            const int labelWidth = std::clamp(available * 44 / 100, Scale(100, window), Scale(210, window));
            MoveWindow(row.grip, margin, rowY + Scale(8, window), gripWidth, Scale(24, window), TRUE);
            MoveWindow(row.label, labelX, rowY + Scale(11, window), labelWidth, Scale(22, window), TRUE);
            MoveWindow(row.editor, labelX + labelWidth + Scale(8, window), rowY + Scale(6, window),
                       std::max(removeX - (labelX + labelWidth + Scale(14, window)), Scale(80, window)),
                       IsCombo(row.editor) ? Scale(220, window) : Scale(28, window), TRUE);
        } else {
            const int labelX = margin + gripWidth + Scale(4, window);
            MoveWindow(row.grip, margin, rowY + Scale(1, window), gripWidth, Scale(22, window), TRUE);
            MoveWindow(row.label, labelX, rowY + Scale(1, window), std::max(removeX - labelX - Scale(8, window), Scale(80, window)), Scale(20, window), TRUE);
            MoveWindow(row.remove, removeX, rowY, removeWidth, Scale(22, window), TRUE);
            MoveWindow(row.editor, labelX, rowY + Scale(24, window), std::max(width - labelX - margin, Scale(100, window)),
                       IsCombo(row.editor) ? Scale(220, window) : Scale(28, window), TRUE);
        }
        if (compact) MoveWindow(row.remove, removeX, rowY + Scale(8, window), removeWidth, Scale(24, window), TRUE);
    }
    if (g_emptyMessage) MoveWindow(g_emptyMessage, margin, margin - scroll.nPos, std::max(width - margin * 2, 1), Scale(42, window), TRUE);
    InvalidateRect(window, nullptr, TRUE);
}
void CreateRows(HWND window, const std::vector<VisibleFavorite>& favorites, const ActiveDocument* document) {
    g_state.rebuilding = true;
    DestroyRows();
    SCROLLINFO reset{}; reset.cbSize = sizeof(reset); reset.fMask = SIF_POS; reset.nPos = 0; SetScrollInfo(window, SB_VERT, &reset, TRUE);
    if (favorites.empty()) {
        const wchar_t* message = document && IsOptiScalerDocument(*document) ? L"No saved favorites are present in this document." : L"Open OptiScaler.ini to view its saved favorites.";
        g_emptyMessage = CreateWindowExW(0, L"STATIC", message, WS_CHILD | WS_VISIBLE | SS_LEFT, 8, 8, 310, 42, window, nullptr, g_module, nullptr);
        ApplyControlFont(g_emptyMessage, g_panelFont);
        g_state.rebuilding = false;
        LayoutRows(window); return;
    }
    std::wstring previousSection;
    for (std::size_t i = 0; i < favorites.size(); ++i) {
        const auto& favorite = favorites[i];
        RowWidget row{favorite.key, favorite.favoriteIndex, favorite.duplicate};
        const int gripId = kGripBase + static_cast<int>(i), editorId = kEditorBase + static_cast<int>(i), removeId = kRemoveBase + static_cast<int>(i);
        const auto section = BytesToWide(favorite.key.section, document ? document->codePage : CP_UTF8);
        row.section = section;
        const bool newSection = previousSection.empty() || CompareStringOrdinal(previousSection.c_str(), static_cast<int>(previousSection.size()), section.c_str(), static_cast<int>(section.size()), TRUE) != CSTR_EQUAL;
        if (newSection) {
            row.sectionHeader = CreateWindowExW(0, L"STATIC", section.c_str(), WS_CHILD | WS_VISIBLE | SS_LEFT, 8, 0, 220, 22, window, nullptr, g_module, nullptr);
            ApplyControlFont(row.sectionHeader, g_panelFont);
        }
        row.grip = CreateWindowExW(0, L"STATIC", L"≡", WS_CHILD | WS_VISIBLE | SS_CENTER | SS_NOTIFY, 4, 0, 22, 22, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(gripId)), g_module, nullptr);
        if (row.grip) SetWindowSubclass(row.grip, GripSubclass, static_cast<UINT_PTR>(gripId), static_cast<DWORD_PTR>(row.favoriteIndex));
        auto caption = KeyCaption(favorite.key, document ? document->codePage : CP_UTF8);
        if (favorite.duplicate) caption += L"  (duplicate; read only)";
        row.label = CreateWindowExW(0, L"STATIC", caption.c_str(), WS_CHILD | WS_VISIBLE | SS_LEFT | SS_ENDELLIPSIS, 30, 0, 240, 22, window, nullptr, g_module, nullptr);
        row.remove = CreateWindowExW(0, L"BUTTON", L"×", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON, 0, 0, 24, 22, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(removeId)), g_module, nullptr);
        std::wstring value;
        if (const auto* pending = FindPendingConst(favorite.key)) value = pending->value;
        else if (!favorite.duplicate && document) value = BytesToWide(favorite.rawValue, document->codePage);
        const auto* setting = FindSchemaSetting(favorite.key.section, favorite.key.name);
        const auto options = OptionsFor(setting);
        const bool combo = setting && (setting->supportsAuto || setting->valueType == "boolean" || setting->valueType == "enum" || !options.empty());
        const DWORD editorStyle = WS_CHILD | WS_VISIBLE | WS_TABSTOP | (combo ? CBS_DROPDOWN | CBS_AUTOHSCROLL | WS_VSCROLL : ES_AUTOHSCROLL | WS_BORDER);
        row.editor = CreateWindowExW(WS_EX_CLIENTEDGE, combo ? WC_COMBOBOXW : L"EDIT", L"", editorStyle, 30, 0, 250, Scale(combo ? 220 : 28, window),
                                     window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(editorId)), g_module, nullptr);
        if (row.editor) {
            ApplyControlFont(row.editor, g_panelFont);
            if (combo) {
                SendMessageW(row.editor, CB_LIMITTEXT, 2048, 0);
                for (const auto& option : options) { const auto wide = BytesToWide(option, CP_UTF8); SendMessageW(row.editor, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(wide.c_str())); }
                const auto itemCount = static_cast<int>(SendMessageW(row.editor, CB_GETCOUNT, 0, 0));
                if (itemCount > 0) SendMessageW(row.editor, CB_SETMINVISIBLE, static_cast<WPARAM>(std::min(itemCount, 8)), 0);
                COMBOBOXINFO comboInfo{sizeof(comboInfo)};
                if (GetComboBoxInfo(row.editor, &comboInfo)) {
                    if (comboInfo.hwndItem) SetWindowSubclass(comboInfo.hwndItem, ComboEditSubclass, static_cast<UINT_PTR>(editorId), static_cast<DWORD_PTR>(editorId));
                    if (comboInfo.hwndList) SetWindowSubclass(comboInfo.hwndList, ComboListSubclass, static_cast<UINT_PTR>(editorId), static_cast<DWORD_PTR>(editorId));
                }
                SetWindowSubclass(row.editor, ComboEditSubclass, static_cast<UINT_PTR>(editorId), static_cast<DWORD_PTR>(editorId));
            } else {
                SendMessageW(row.editor, EM_LIMITTEXT, 2048, 0);
                SetWindowSubclass(row.editor, TextEditSubclass, static_cast<UINT_PTR>(editorId), static_cast<DWORD_PTR>(editorId));
            }
            SetEditorText(row.editor, value);
            EnableWindow(row.editor, !favorite.duplicate && document && !document->readOnly);
        }
        EnableWindow(row.remove, TRUE);
        g_rows.push_back(std::move(row));
        previousSection = section;
    }
    g_state.rebuilding = false;
    ApplyFonts();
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
    EnableWindow(g_state.saveButton, document && IsOptiScalerDocument(*document) && !document->readOnly);
}
void RefreshRowsNow(HWND window) {
    const auto document = GetActiveDocument();
    const auto favorites = BuildVisibleFavorites(document ? &*document : nullptr);
    g_rowsBuffer = document ? document->bufferId : 0;
    if (!SameVisibleRows(favorites)) CreateRows(window, favorites, document ? &*document : nullptr);
    else UpdateRows(favorites, document ? &*document : nullptr);
    g_stalePendingKeys.clear();
    g_rowsNeedRefresh = false;
}
std::optional<std::wstring> ReadComboSelection(HWND combo) {
    const auto index = SendMessageW(combo, CB_GETCURSEL, 0, 0);
    if (index == CB_ERR) return std::nullopt;
    const auto length = SendMessageW(combo, CB_GETLBTEXTLEN, static_cast<WPARAM>(index), 0);
    if (length == CB_ERR || length < 0 || length > 2048) return std::nullopt;
    std::wstring value(static_cast<std::size_t>(length) + 1, L'\0');
    const auto copied = SendMessageW(combo, CB_GETLBTEXT, static_cast<WPARAM>(index), reinterpret_cast<LPARAM>(value.data()));
    if (copied == CB_ERR || copied < 0) return std::nullopt;
    value.resize(static_cast<std::size_t>(copied));
    return value;
}
bool StageValue(std::size_t rowIndex, std::wstring_view value, bool updateStatus = true, std::wstring_view source = {}) {
    if (rowIndex >= g_rows.size() || g_state.rebuilding) return false;
    const auto& row = g_rows[rowIndex];
    const auto document = GetActiveDocument();
    if (!document || !IsOptiScalerDocument(*document) || document->bufferId != g_state.activeBuffer || document->bufferId != g_rowsBuffer || g_rowsNeedRefresh || row.duplicate || document->readOnly) {
        if (!source.empty()) SetStatus(L"The panel or active document changed; review the current buffer before committing.");
        if (!source.empty()) LogDiagnostic(L"edit_rejected", document ? &*document : nullptr, &row.key,
            L"source=" + std::wstring(source) + L" result=" + std::wstring(g_rowsNeedRefresh ? L"panel_refresh_pending" : row.duplicate ? L"duplicate_key" : document && document->readOnly ? L"read_only" : L"wrong_buffer"));
        return false;
    }
    if (IsStalePending(row.key)) {
        if (!source.empty()) {
            SetStatus(L"The live value changed directly in the buffer; review it before committing a panel value: " + QualifiedKeyCaption(row.key, document->codePage));
            LogDiagnostic(L"edit_rejected", &*document, &row.key, L"source=" + std::wstring(source) + L" result=stale_row_refresh");
        }
        return false;
    }
    if (g_state.pending.empty()) g_state.pendingBuffer = document->bufferId;
    if (g_state.pendingBuffer != document->bufferId) {
        for (const auto& pending : g_state.pending) LogDiagnostic(L"edit_rejected", &*document, &pending.key, L"result=wrong_buffer while_staged=true");
        g_state.pending.clear(); g_state.pendingBuffer = document->bufferId;
        SetStatus(L"Pending values from another document were discarded; the current value was not staged.");
        return false;
    }
    const auto live = optieditor::FindIniEntries(document->bytes, row.key);
    if (live.size() != 1) {
        RemovePending(row.key);
        SetStatus(L"The live key is missing or duplicated; no value was staged: " + QualifiedKeyCaption(row.key, document->codePage));
        if (!source.empty()) LogDiagnostic(L"edit_rejected", &*document, &row.key, L"source=" + std::wstring(source) + (live.size() > 1 ? L" result=duplicate_key" : L" result=missing_key"));
        RefreshPanel();
        return false;
    }
    if (BytesToWide(live.front().value, document->codePage) == value) RemovePending(row.key);
    else if (auto* pending = FindPending(row.key)) pending->value.assign(value);
    else g_state.pending.push_back({row.key, std::wstring(value), live.front().value});
    if (updateStatus) SetStatus(g_state.pending.empty() ? L"Live values update as the document changes." : std::to_wstring(g_state.pending.size()) + L" pending value(s). Press Enter or Save to commit typed values.");
    return true;
}
bool StageRow(std::size_t rowIndex, std::wstring_view source = {}) {
    if (rowIndex >= g_rows.size()) return false;
    return StageValue(rowIndex, GetText(g_rows[rowIndex].editor), true, source);
}
void DiscardRow(std::size_t rowIndex) {
    if (rowIndex >= g_rows.size()) return;
    RemovePending(g_rows[rowIndex].key);
    SetStatus(L"Pending value canceled.");
    RefreshPanel();
}
std::wstring ValueForLog(const IniKey& key, std::wstring_view value) {
    const auto* setting = FindSchemaSetting(key.section, key.name);
    const auto options = setting ? EditorOptions(*setting) : std::vector<std::string>{};
    const auto lowered = Lower(std::wstring(value));
    const bool knownOption = std::any_of(options.begin(), options.end(), [&](const auto& option) {
        return Lower(BytesToWide(option, CP_UTF8)) == lowered;
    });
    bool validUtf8 = false;
    const auto bytes = WideToBytes(value, CP_UTF8, validUtf8);
    if (knownOption || (validUtf8 && setting && (setting->valueType == "integer" || setting->valueType == "double") && ValidateSettingValue(setting, bytes)))
        return L"\"" + std::wstring(value) + L"\"";
    return L"<custom:" + std::to_wstring(value.size()) + L" chars>";
}
bool ApplyPending(const IniKey* onlyKey = nullptr, std::wstring_view source = L"Enter") {
    if (g_state.pending.empty() || (onlyKey && !FindPendingConst(*onlyKey))) return true;
    const auto original = GetActiveDocument();
    if (!original || !IsOptiScalerDocument(*original) || original->bufferId != g_state.activeBuffer ||
        (g_state.pendingBuffer != 0 && g_state.pendingBuffer != original->bufferId)) {
        g_state.pending.clear(); g_state.pendingBuffer = 0;
        SetStatus(L"The active document changed; pending values were discarded.");
        LogDiagnostic(L"edit_rejected", original ? &*original : nullptr, onlyKey, L"source=" + std::wstring(source) + L" result=wrong_buffer");
        RefreshPanel(); return false;
    }
    if (original->readOnly) {
        SetStatus(L"The active document is read only.");
        LogDiagnostic(L"edit_rejected", &*original, onlyKey, L"source=" + std::wstring(source) + L" result=read_only");
        return false;
    }

    struct PreparedEdit { PendingEdit pending; std::string replacement; std::size_t valueStart = 0; std::size_t valueLength = 0; };
    std::vector<PreparedEdit> prepared;
    std::vector<IniKey> unchanged;
    std::vector<IniKey> discarded;
    std::vector<std::wstring> issues;
    for (const auto& pending : g_state.pending) {
        if (onlyKey && !optieditor::SameIniKey(pending.key, *onlyKey)) continue;
        const auto current = GetActiveDocument();
        if (!current || current->bufferId != original->bufferId || current->documentPointer != original->documentPointer || !IsOptiScalerDocument(*current)) {
            const auto pendingKey = pending.key;
            g_state.pending.clear(); g_state.pendingBuffer = 0;
            SetStatus(L"The active document changed; pending values were discarded.");
            LogDiagnostic(L"edit_rejected", current ? &*current : &*original, &pendingKey, L"source=" + std::wstring(source) + L" result=wrong_buffer");
            RefreshPanel(); return false;
        }
        if (current->readOnly) {
            issues.push_back(L"The active document is read only: " + QualifiedKeyCaption(pending.key, current->codePage));
            LogDiagnostic(L"edit_rejected", &*current, &pending.key, L"source=" + std::wstring(source) + L" result=read_only");
            continue;
        }
        const auto entries = optieditor::FindIniEntries(current->bytes, pending.key);
        if (entries.size() != 1 || entries.front().value != pending.originalRawValue) {
            discarded.push_back(pending.key);
            issues.push_back(entries.size() > 1 ? L"The key is duplicated; no value was changed: " + QualifiedKeyCaption(pending.key, current->codePage)
                                                : L"The live value changed; no value was changed: " + QualifiedKeyCaption(pending.key, current->codePage));
            LogDiagnostic(L"edit_rejected", &*current, &pending.key, L"source=" + std::wstring(source) + (entries.size() > 1 ? L" result=duplicate_key" : L" result=stale_value"));
            continue;
        }
        bool validEncoding = false;
        const auto candidate = WideToBytes(pending.value, current->codePage, validEncoding);
        if (!validEncoding) {
            issues.push_back(L"Value is not representable in this document's encoding: " + QualifiedKeyCaption(pending.key, current->codePage));
            LogDiagnostic(L"edit_rejected", &*current, &pending.key, L"source=" + std::wstring(source) + L" result=encoding_rejected");
            continue;
        }
        bool validUtf8 = false;
        const auto candidateUtf8 = WideToBytes(pending.value, CP_UTF8, validUtf8);
        std::string validationError;
        if (!validUtf8 || !optieditor::ValidateSettingValue(FindSchemaSetting(pending.key.section, pending.key.name), candidateUtf8, &validationError)) {
            issues.push_back(QualifiedKeyCaption(pending.key, current->codePage) + L": " + BytesToWide(validationError, CP_UTF8));
            LogDiagnostic(L"edit_rejected", &*current, &pending.key, L"source=" + std::wstring(source) + L" result=validation_rejected");
            continue;
        }
        if (entries.front().value == candidate) unchanged.push_back(pending.key);
        else prepared.push_back({pending, candidate, entries.front().valueStart, entries.front().valueLength});
    }
    if (!issues.empty()) {
        for (const auto& key : discarded) RemovePending(key);
        if (g_state.pending.empty()) g_state.pendingBuffer = 0;
        SetStatus(issues.front()); RefreshPanel(); return false;
    }

    std::vector<IniKey> completed = unchanged;
    struct ApplyingPendingGuard {
        ApplyingPendingGuard() { g_state.applyingPending = true; }
        ~ApplyingPendingGuard() { g_state.applyingPending = false; }
    } applyingPendingGuard;
    if (!prepared.empty()) SendMessageW(original->scintilla, SCI_BEGINUNDOACTION, 0, 0);
    for (const auto& edit : prepared) {
        const auto current = GetActiveDocument();
        if (!current || current->bufferId != original->bufferId || current->documentPointer != original->documentPointer ||
            current->readOnly || !IsOptiScalerDocument(*current)) {
            SetStatus(L"The active document changed before the edit; no additional values were changed.");
            LogDiagnostic(L"edit_rejected", current ? &*current : &*original, &edit.pending.key, L"source=" + std::wstring(source) + L" result=wrong_buffer_before_replace");
            issues.push_back(g_state.statusText);
            break;
        }
        const auto latest = optieditor::FindIniEntries(current->bytes, edit.pending.key);
        if (latest.size() != 1 || latest.front().value != edit.pending.originalRawValue) {
            SetStatus(L"The live value changed before the edit; no value was changed: " + QualifiedKeyCaption(edit.pending.key, current->codePage));
            LogDiagnostic(L"edit_rejected", &*current, &edit.pending.key, L"source=" + std::wstring(source) + (latest.size() > 1 ? L" result=duplicate_before_replace" : L" result=stale_before_replace"));
            issues.push_back(g_state.statusText);
            discarded.push_back(edit.pending.key);
            break;
        }
        SendMessageW(current->scintilla, SCI_SETTARGETSTART, static_cast<WPARAM>(latest.front().valueStart), 0);
        SendMessageW(current->scintilla, SCI_SETTARGETEND, static_cast<WPARAM>(latest.front().valueStart + latest.front().valueLength), 0);
        const auto replaced = SendMessageW(current->scintilla, SCI_REPLACETARGET, static_cast<WPARAM>(edit.replacement.size()), reinterpret_cast<LPARAM>(edit.replacement.c_str()));
        std::wstring details = L"source=" + std::wstring(source) + L" result=" + std::to_wstring(replaced);
        if (replaced >= 0) {
            details += L" old=" + ValueForLog(edit.pending.key, BytesToWide(edit.pending.originalRawValue, current->codePage));
            details += L" new=" + ValueForLog(edit.pending.key, edit.pending.value);
            completed.push_back(edit.pending.key);
            LogDiagnostic(L"edit_committed", &*current, &edit.pending.key, details);
        } else {
            issues.push_back(L"Notepad++ rejected the edit: " + QualifiedKeyCaption(edit.pending.key, current->codePage));
            LogDiagnostic(L"edit_rejected", &*current, &edit.pending.key, details);
        }
    }
    if (!prepared.empty()) SendMessageW(original->scintilla, SCI_ENDUNDOACTION, 0, 0);
    for (const auto& key : completed) RemovePending(key);
    for (const auto& key : discarded) RemovePending(key);
    if (g_state.pending.empty()) g_state.pendingBuffer = 0;
    if (issues.empty()) {
        if (!prepared.empty()) SetStatus(source == L"Dropdown" ? L"Selected value updated in the buffer. Use Save to write it to disk." : source == L"Save" ? L"Typed values updated in the buffer." : L"Typed value updated in the buffer. Use Save to write it to disk.");
    } else SetStatus(issues.front());
    RefreshPanel();
    return issues.empty();
}
void CommitSelection(std::size_t rowIndex) {
    if (rowIndex >= g_rows.size() || !IsCombo(g_rows[rowIndex].editor)) return;
    const auto value = ReadComboSelection(g_rows[rowIndex].editor);
    const auto document = GetActiveDocument();
    const auto& key = g_rows[rowIndex].key;
    if (!value) {
        LogDiagnostic(L"selection_rejected", document ? &*document : nullptr, &key, L"source=Dropdown result=no_list_selection");
        return;
    }
    if (!StageValue(rowIndex, *value, false, L"Dropdown")) return;
    if (FindPendingConst(key)) ApplyPending(&key, L"Dropdown");
    else if (document) LogDiagnostic(L"selection_ignored", &*document, &key, L"source=Dropdown result=same_live_value");
}
void SavePanel() {
    const auto initial = GetActiveDocument();
    if (!initial || !IsOptiScalerDocument(*initial) || initial->bufferId != g_state.activeBuffer) {
        SetStatus(L"Open OptiScaler.ini before using panel Save.");
        LogDiagnostic(L"save_rejected", initial ? &*initial : nullptr, nullptr, L"result=wrong_buffer");
        return;
    }
    if (initial->readOnly) {
        SetStatus(L"This document is read only; Save is unavailable.");
        LogDiagnostic(L"save_rejected", &*initial, nullptr, L"result=read_only");
        return;
    }
    if (g_rowsBuffer != initial->bufferId || g_rowsNeedRefresh) {
        SetStatus(L"The favorites panel is refreshing for the active document; no file was saved.");
        LogDiagnostic(L"save_failed", &*initial, nullptr, L"source=Save result=panel_buffer_not_ready");
        return;
    }
    LogDiagnostic(L"save_started", &*initial, nullptr, L"source=Save pending_count=" + std::to_wstring(g_state.pending.size()));
    std::optional<IniKey> stagingFailure;
    for (std::size_t i = 0; i < g_rows.size(); ++i) {
        if (!g_rows[i].duplicate && !StageRow(i, L"Save") && !stagingFailure) stagingFailure = g_rows[i].key;
    }
    if (stagingFailure) {
        SetStatus((IsStalePending(*stagingFailure) ? L"The live value changed directly in the buffer; no file was saved: "
                                                   : L"Could not verify the live key; no file was saved: ") + QualifiedKeyCaption(*stagingFailure, initial->codePage));
        LogDiagnostic(L"save_failed", &*initial, &*stagingFailure, L"source=Save result=staging_rejected");
        return;
    }
    if (!ApplyPending(nullptr, L"Save")) {
        const auto rejected = GetActiveDocument();
        LogDiagnostic(L"save_failed", rejected ? &*rejected : &*initial, nullptr, L"source=Save result=pending_edit_rejected");
        return;
    }

    const auto current = GetActiveDocument();
    const auto sameIdentity = current && current->bufferId == initial->bufferId && current->scintilla == initial->scintilla &&
        current->documentPointer == initial->documentPointer && current->fullPath == initial->fullPath;
    const auto basename = current ? std::filesystem::path(current->fullPath).filename().wstring() : std::wstring{};
    if (!sameIdentity || !IsOptiScalerDocument(*current) || Lower(basename) != L"optiscaler.ini" || current->readOnly) {
        SetStatus(L"The active document changed or became read only; nothing was saved.");
        LogDiagnostic(L"save_rejected", current ? &*current : &*initial, nullptr, L"result=identity_changed");
        return;
    }

    const auto verified = GetActiveDocument();
    const auto stillSame = verified && verified->bufferId == initial->bufferId && verified->scintilla == initial->scintilla &&
        verified->documentPointer == initial->documentPointer && verified->fullPath == initial->fullPath &&
        IsOptiScalerDocument(*verified) && Lower(std::filesystem::path(verified->fullPath).filename().wstring()) == L"optiscaler.ini" && !verified->readOnly;
    if (!stillSame) {
        SetStatus(L"The active document changed or became read only; nothing was saved.");
        LogDiagnostic(L"save_rejected", verified ? &*verified : &*initial, nullptr, L"result=identity_changed_before_save");
        return;
    }
    const bool dirtyBefore = SendMessageW(verified->scintilla, SCI_GETMODIFY, 0, 0) != 0;
    if (!dirtyBefore) {
        SetStatus(L"All changes are already saved.");
        LogDiagnostic(L"save_completed", &*current, nullptr, L"source=Save result=already_clean");
        return;
    }
    EnableWindow(g_state.saveButton, FALSE);
    const auto immediatelyBefore = GetActiveDocument();
    if (!immediatelyBefore || immediatelyBefore->bufferId != initial->bufferId || immediatelyBefore->scintilla != initial->scintilla ||
        immediatelyBefore->documentPointer != initial->documentPointer || immediatelyBefore->fullPath != initial->fullPath ||
        immediatelyBefore->readOnly || !IsOptiScalerDocument(*immediatelyBefore)) {
        SetStatus(L"The active document changed or became read only; nothing was saved.");
        LogDiagnostic(L"save_rejected", immediatelyBefore ? &*immediatelyBefore : &*initial, nullptr, L"result=identity_changed_before_host_save");
        return;
    }
    const bool hostResult = SendMessageW(g_state.notepad._nppHandle, NPPM_SAVECURRENTFILE, 0, 0) != 0;
    const auto after = GetActiveDocument();
    const bool sameAfter = after && after->bufferId == initial->bufferId && after->scintilla == initial->scintilla &&
        after->documentPointer == initial->documentPointer && after->fullPath == initial->fullPath;
    const bool dirtyAfter = sameAfter && SendMessageW(after->scintilla, SCI_GETMODIFY, 0, 0) != 0;
    std::wstring result = L"source=Save api_result=" + std::wstring(hostResult ? L"true" : L"false") +
        L" dirty_before=true dirty_after=" + std::wstring(dirtyAfter ? L"true" : L"false");
    if (sameAfter && hostResult && !dirtyAfter) {
        SetStatus(L"OptiScaler.ini saved.");
        result += L" result=saved";
        LogDiagnostic(L"save_completed", &*after, nullptr, result);
    } else {
        SetStatus(!sameAfter ? L"The active document changed while saving; verify the host save result."
                             : hostResult ? L"Notepad++ still marks the file as modified after Save."
                                          : L"Notepad++ did not confirm the save. Check its status or any host dialog.");
        result += !sameAfter ? L" result=active_buffer_changed" : hostResult ? L" result=still_dirty" : L" result=host_save_failed";
        LogDiagnostic(L"save_failed", after ? &*after : &*initial, nullptr, result);
    }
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
        const auto caption = QualifiedKeyCaption(state.keys[i], state.codePage);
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
        g_state.addDialog = dialog;
        SendMessageW(g_state.notepad._nppHandle, NPPM_DARKMODESUBCLASSANDTHEME,
                     static_cast<WPARAM>(NppDarkMode::dmfInit), reinterpret_cast<LPARAM>(dialog));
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
    if (message == WM_DESTROY) { if (g_state.addDialog == dialog) g_state.addDialog = nullptr; return FALSE; }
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
        const auto index = static_cast<std::size_t>(static_cast<int>(controlId) - kEditorBase);
        const auto combo = index < g_rows.size() ? g_rows[index].editor : nullptr;
        const auto rows = combo ? GetParent(combo) : nullptr;
        if (!combo || !rows) return DefSubclassProc(window, message, wParam, lParam);
        const bool dropped = SendMessageW(combo, CB_GETDROPPEDSTATE, 0, 0) != 0;
        if (wParam == VK_ESCAPE) {
            SendMessageW(rows, WM_APP_CANCEL_ROW, controlId, 0);
            return dropped ? DefSubclassProc(window, message, wParam, lParam) : 0;
        }
        if (!dropped) { SendMessageW(rows, WM_APP_COMMIT_ROW, controlId, 0); return 0; }
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, ComboEditSubclass, static_cast<UINT_PTR>(controlId));
    return DefSubclassProc(window, message, wParam, lParam);
}
LRESULT CALLBACK ComboListSubclass(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR controlId) {
    if (message == WM_KEYDOWN && wParam == VK_ESCAPE) {
        const auto index = static_cast<std::size_t>(static_cast<int>(controlId) - kEditorBase);
        if (index < g_rows.size()) SendMessageW(GetParent(g_rows[index].editor), WM_APP_CANCEL_ROW, controlId, 0);
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, ComboListSubclass, static_cast<UINT_PTR>(controlId));
    return DefSubclassProc(window, message, wParam, lParam);
}
LRESULT CALLBACK TextEditSubclass(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR controlId) {
    if (message == WM_KEYDOWN && (wParam == VK_RETURN || wParam == VK_ESCAPE)) {
        const auto rows = GetParent(window);
        SendMessageW(rows, wParam == VK_RETURN ? WM_APP_COMMIT_ROW : WM_APP_CANCEL_ROW, controlId, 0);
        return 0;
    }
    if (message == WM_NCDESTROY) RemoveWindowSubclass(window, TextEditSubclass, static_cast<UINT_PTR>(controlId));
    return DefSubclassProc(window, message, wParam, lParam);
}
LRESULT CALLBACK GripSubclass(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR favoriteIndex) {
    const auto rows = GetParent(window);
    if (message == WM_MOUSEMOVE) {
        if (g_hotGrip != window) { g_hotGrip = window; InvalidateRect(window, nullptr, TRUE); }
        TRACKMOUSEEVENT track{sizeof(track), TME_LEAVE, window, HOVER_DEFAULT}; TrackMouseEvent(&track);
        return DefSubclassProc(window, message, wParam, lParam);
    }
    if (message == WM_MOUSELEAVE) {
        if (g_hotGrip == window) { g_hotGrip = nullptr; InvalidateRect(window, nullptr, TRUE); }
        return 0;
    }
    if (message == WM_LBUTTONDOWN) { SetCapture(window); return 0; }
    if (message == WM_LBUTTONUP && GetCapture() == window) {
        POINT point{GET_X_LPARAM(lParam), GET_Y_LPARAM(lParam)}; MapWindowPoints(window, rows, &point, 1);
        ReleaseCapture(); SendMessageW(rows, WM_APP_GRIP_END, static_cast<WPARAM>(favoriteIndex), point.y); return 0;
    }
    if (message == WM_NCDESTROY) {
        if (g_hotGrip == window) g_hotGrip = nullptr;
        RemoveWindowSubclass(window, GripSubclass, static_cast<UINT_PTR>(favoriteIndex));
    }
    return DefSubclassProc(window, message, wParam, lParam);
}
LRESULT CALLBACK RowsWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_SIZE: if (Dpi(window) != g_panelDpi) RecreateFonts(window); LayoutRows(window); return 0;
    case WM_DPICHANGED: RecreateFonts(window); LayoutPanel(GetParent(window)); LayoutRows(window); return 0;
    case WM_DPICHANGED_AFTERPARENT: RecreateFonts(window); LayoutPanel(GetParent(window)); LayoutRows(window); return 0;
    case WM_ERASEBKGND: {
        RECT client{}; GetClientRect(window, &client); FillRect(reinterpret_cast<HDC>(wParam), &client, g_backgroundBrush); return 1;
    }
    case WM_PAINT: {
        PAINTSTRUCT paint{}; const auto dc = BeginPaint(window, &paint);
        SCROLLINFO scroll{}; scroll.cbSize = sizeof(scroll); scroll.fMask = SIF_POS; GetScrollInfo(window, SB_VERT, &scroll);
        RECT client{}; GetClientRect(window, &client);
        const auto pen = CreatePen(PS_SOLID, 1, g_palette.edge);
        const auto previousPen = pen ? SelectObject(dc, pen) : nullptr;
        for (const auto& row : g_rows) {
            const int y = row.top + row.height - scroll.nPos;
            if (y >= 0 && y < client.bottom) { MoveToEx(dc, Scale(8, window), y, nullptr); LineTo(dc, client.right - Scale(8, window), y); }
        }
        if (previousPen) SelectObject(dc, previousPen);
        if (pen) DeleteObject(pen);
        EndPaint(window, &paint); return 0;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: return reinterpret_cast<LRESULT>(ColorControl(window, reinterpret_cast<HDC>(wParam), reinterpret_cast<HWND>(lParam)));
    case WM_APP_REFRESH_ROWS: RefreshRowsNow(window); return 0;
    case WM_VSCROLL: {
        SCROLLINFO info{}; info.cbSize = sizeof(info); info.fMask = SIF_ALL; GetScrollInfo(window, SB_VERT, &info); const auto previous = info.nPos;
        switch (LOWORD(wParam)) {
        case SB_LINEUP: info.nPos -= Scale(42, window); break;
        case SB_LINEDOWN: info.nPos += Scale(42, window); break;
        case SB_PAGEUP: info.nPos -= static_cast<int>(info.nPage); break;
        case SB_PAGEDOWN: info.nPos += static_cast<int>(info.nPage); break;
        case SB_THUMBTRACK: info.nPos = info.nTrackPos; break;
        case SB_THUMBPOSITION: info.nPos = info.nTrackPos; break;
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
        const int logicalY = static_cast<int>(lParam) + info.nPos;
        std::size_t targetRow = 0;
        int distance = INT_MAX;
        for (std::size_t i = 0; i < g_rows.size(); ++i) {
            const int center = g_rows[i].top + g_rows[i].height / 2;
            if (std::abs(logicalY - center) < distance) { targetRow = i; distance = std::abs(logicalY - center); }
        }
        if (optieditor::MoveFavorite(g_state.favorites, from, g_rows[targetRow].favoriteIndex)) {
            PersistFavorites(); SetStatus(L"Favorites reordered; the document was not changed."); RefreshPanel();
        }
        return 0;
    }
    case WM_COMMAND: {
        const auto id = LOWORD(wParam), code = HIWORD(wParam);
        if (id >= kEditorBase && id < kRemoveBase) {
            const auto index = static_cast<std::size_t>(id - kEditorBase);
            if (index >= g_rows.size()) return 0;
            const auto editor = g_rows[index].editor;
            if (code == CBN_SELENDOK) { CommitSelection(index); return 0; }
            if (code == CBN_SELCHANGE && IsCombo(editor) && SendMessageW(editor, CB_GETDROPPEDSTATE, 0, 0) == 0) { CommitSelection(index); return 0; }
            if (code == EN_CHANGE || code == CBN_EDITCHANGE) { StageRow(index); return 0; }
            return 0;
        }
        if (id >= kRemoveBase && id < kGripBase && code == BN_CLICKED) { RemoveFavoriteAt(id - kRemoveBase); return 0; }
        return 0;
    }
    case WM_APP_COMMIT_ROW: {
        const auto controlId = static_cast<int>(wParam);
        if (controlId < kEditorBase || controlId >= kRemoveBase) return 0;
        const auto index = static_cast<std::size_t>(controlId - kEditorBase);
        if (index < g_rows.size() && StageRow(index, L"Enter")) ApplyPending(&g_rows[index].key, L"Enter");
        return 0;
    }
    case WM_APP_CANCEL_ROW: {
        const auto controlId = static_cast<int>(wParam);
        if (controlId >= kEditorBase && controlId < kRemoveBase) DiscardRow(static_cast<std::size_t>(controlId - kEditorBase));
        return 0;
    }
    default: return DefWindowProcW(window, message, wParam, lParam);
    }
}
void ShowActionsMenu(HWND button) {
    const auto menu = CreatePopupMenu();
    if (!menu) return;
    AppendMenuW(menu, MF_STRING, kAddKeys, L"Add keys from this INI…");
    AppendMenuW(menu, MF_STRING, kAddCurrent, L"Add key under caret");
    AppendMenuW(menu, MF_SEPARATOR, 0, nullptr);
    AppendMenuW(menu, MF_STRING, kRestore, L"Restore default favorites");
    RECT bounds{}; GetWindowRect(button, &bounds);
    const auto selected = TrackPopupMenu(menu, TPM_RIGHTBUTTON | TPM_RETURNCMD | TPM_NONOTIFY, bounds.left, bounds.bottom, 0, g_state.panel, nullptr);
    DestroyMenu(menu);
    switch (selected) {
    case kAddKeys: OpenAddFavoriteDialog(); break;
    case kAddCurrent: AddCurrentKeyCommand(); break;
    case kRestore: RestoreFavorites(); break;
    default: break;
    }
}
void LayoutPanel(HWND window) {
    RECT client{}; GetClientRect(window, &client);
    const int width = std::max(static_cast<int>(client.right), 1), margin = Scale(8, window);
    const int buttonHeight = Scale(28, window), titleHeight = Scale(32, window), saveWidth = Scale(72, window);
    MoveWindow(g_title, margin, margin, std::max(width - margin * 3 - saveWidth, Scale(80, window)), titleHeight, TRUE);
    MoveWindow(g_state.saveButton, std::max(width - margin - saveWidth, 0), margin, saveWidth, buttonHeight, TRUE);
    const int actionsY = margin + titleHeight + Scale(2, window);
    MoveWindow(g_actions, margin, actionsY, Scale(104, window), buttonHeight, TRUE);
    const int statusY = actionsY + buttonHeight + Scale(5, window);
    const int statusWidth = std::max(width - margin * 2, 1);
    int statusHeight = Scale(22, window);
    if (g_state.status && !g_state.statusText.empty()) {
        HDC dc = GetDC(g_state.status);
        if (dc) {
            const auto previousFont = SelectObject(dc, g_panelFont);
            RECT measure{0, 0, statusWidth, 0};
            DrawTextW(dc, g_state.statusText.c_str(), static_cast<int>(g_state.statusText.size()), &measure, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX);
            SelectObject(dc, previousFont); ReleaseDC(g_state.status, dc);
            statusHeight = std::max(statusHeight, static_cast<int>(measure.bottom) + Scale(4, window));
        }
    }
    MoveWindow(g_state.status, margin, statusY, statusWidth, statusHeight, TRUE);
    g_panelHeaderHeight = statusY + statusHeight + Scale(7, window);
    MoveWindow(g_state.rows, 0, g_panelHeaderHeight, width, std::max(static_cast<int>(client.bottom) - g_panelHeaderHeight, 0), TRUE);
    const auto document = GetActiveDocument();
    EnableWindow(g_state.saveButton, document && IsOptiScalerDocument(*document) && document->bufferId == g_state.activeBuffer && !document->readOnly);
}
LRESULT CALLBACK PanelWindowProc(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    switch (message) {
    case WM_NCCREATE: g_state.panel = window; return DefWindowProcW(window, message, wParam, lParam);
    case WM_CREATE: {
        RefreshPalette(); RecreateFonts(window);
        const DWORD buttonStyle = WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_PUSHBUTTON;
        g_title = CreateWindowExW(0, L"STATIC", L"OptiEditor", WS_CHILD | WS_VISIBLE | SS_LEFT, 8, 8, 180, 32, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kTitle)), g_module, nullptr);
        g_state.saveButton = CreateWindowExW(0, L"BUTTON", L"Save", WS_CHILD | WS_VISIBLE | WS_TABSTOP | BS_DEFPUSHBUTTON, 0, 8, 72, 28, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kSave)), g_module, nullptr);
        g_actions = CreateWindowExW(0, L"BUTTON", L"Actions…", buttonStyle, 8, 42, 104, 28, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kActions)), g_module, nullptr);
        g_state.status = CreateWindowExW(0, L"STATIC", g_state.statusText.empty() ? L"Open OptiScaler.ini to edit favorites." : g_state.statusText.c_str(), WS_CHILD | WS_VISIBLE | SS_LEFT,
                                        8, 76, 300, 40, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kStatus)), g_module, nullptr);
        g_state.rows = CreateWindowExW(0, kRowsClass, L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_CLIPCHILDREN,
                                       0, 120, 340, 300, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(kRows)), g_module, nullptr);
        ApplyFonts();
        if (!g_title || !g_state.saveButton || !g_actions || !g_state.status || !g_state.rows) return -1;
        LayoutPanel(window); return 0;
    }
    case WM_SIZE: if (Dpi(window) != g_panelDpi) RecreateFonts(window); LayoutPanel(window); return 0;
    case WM_DPICHANGED:
    case WM_DPICHANGED_AFTERPARENT: RecreateFonts(window); LayoutPanel(window); if (g_state.rows) LayoutRows(g_state.rows); return 0;
    case WM_ERASEBKGND: {
        RECT client{}; GetClientRect(window, &client); FillRect(reinterpret_cast<HDC>(wParam), &client, g_backgroundBrush); return 1;
    }
    case WM_CTLCOLORSTATIC:
    case WM_CTLCOLOREDIT:
    case WM_CTLCOLORLISTBOX: return reinterpret_cast<LRESULT>(ColorControl(window, reinterpret_cast<HDC>(wParam), reinterpret_cast<HWND>(lParam)));
    case WM_COMMAND:
        switch (LOWORD(wParam)) {
        case kSave: if (HIWORD(wParam) == BN_CLICKED) SavePanel(); return 0;
        case kActions: if (HIWORD(wParam) == BN_CLICKED) ShowActionsMenu(reinterpret_cast<HWND>(lParam)); return 0;
        default: return 0;
        }
    case WM_CLOSE:
        g_state.wantsPanelVisible = false;
        SendMessageW(g_state.notepad._nppHandle, NPPM_DMMHIDE, 0, reinterpret_cast<LPARAM>(window)); return 0;
    case WM_APP_REFRESH_ROWS:
        if (g_state.rows && IsWindow(g_state.rows)) SendMessageW(g_state.rows, WM_APP_REFRESH_ROWS, 0, 0);
        if (g_state.status) SetWindowTextW(g_state.status, g_state.statusText.empty() ? L"Live values update as the document changes." : g_state.statusText.c_str());
        LayoutPanel(window);
        return 0;
    case WM_DESTROY:
        if (g_panelFont) { DeleteObject(g_panelFont); g_panelFont = nullptr; }
        if (g_titleFont) { DeleteObject(g_titleFont); g_titleFont = nullptr; }
        if (g_backgroundBrush) { DeleteObject(g_backgroundBrush); g_backgroundBrush = nullptr; }
        if (g_hotBrush) { DeleteObject(g_hotBrush); g_hotBrush = nullptr; }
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
void RefreshTheme() {
    RefreshPalette();
    if (g_state.panel && IsWindow(g_state.panel)) RedrawWindow(g_state.panel, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE | RDW_FRAME);
    if (g_state.rows && IsWindow(g_state.rows)) RedrawWindow(g_state.rows, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE | RDW_FRAME);
    if (g_state.addDialog && IsWindow(g_state.addDialog)) {
        SendMessageW(g_state.notepad._nppHandle, NPPM_DARKMODESUBCLASSANDTHEME,
                     static_cast<WPARAM>(NppDarkMode::dmfHandleChange), reinterpret_cast<LPARAM>(g_state.addDialog));
        RedrawWindow(g_state.addDialog, nullptr, nullptr, RDW_INVALIDATE | RDW_ALLCHILDREN | RDW_ERASE | RDW_FRAME);
    }
}
void PluginReady() { g_state.ready = true; g_state.activeBuffer = 0; DocumentSwitched(); }
void DocumentSwitched() {
    g_rowsNeedRefresh = true;
    if (g_state.saveButton && IsWindow(g_state.saveButton)) EnableWindow(g_state.saveButton, FALSE);
    const auto document = GetActiveDocument();
    const auto bufferId = document ? document->bufferId : 0;
    if (!g_state.pending.empty() &&
        (!document || bufferId != g_state.pendingBuffer || !IsOptiScalerDocument(*document))) {
        for (const auto& pending : g_state.pending) {
            MarkStalePending(pending.key);
            LogDiagnostic(L"edit_rejected", document ? &*document : nullptr, &pending.key, L"result=tab_changed while_staged=true");
        }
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
        if (!g_state.applyingPending) {
            g_rowsNeedRefresh = true;
            if (g_state.saveButton && IsWindow(g_state.saveButton)) EnableWindow(g_state.saveButton, FALSE);
        }
        RefreshPanel();
    }
}
void PluginShutdown() { g_state.pending.clear(); g_state.pendingBuffer = 0; }
void SetStatus(std::wstring text) {
    g_state.statusText = std::move(text);
    if (g_state.status && IsWindow(g_state.status)) SetWindowTextW(g_state.status, g_state.statusText.c_str());
    RefreshPanel();
}
void RefreshPanel() { if (g_state.panel && IsWindow(g_state.panel)) PostMessageW(g_state.panel, WM_APP_REFRESH_ROWS, 0, 0); }
}
