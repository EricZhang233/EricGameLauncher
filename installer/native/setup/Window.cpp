#include "../setup.core/Installation.h"
#include "State.h"
#include <algorithm>
#include <commctrl.h>
#include <dwmapi.h>
#include <gdiplus.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <uxtheme.h>
#include <future>
#include <thread>
#include <type_traits>
#include <utility>

namespace setup {
enum ControlId { Action = 1, Cancel = 2, Back = 3, Extract = 4, BrowseDirectory = 5, OpenDirectory = 6, OpenApplication = 7, Directory = 8, Desktop = 9, Status = 10, KeepData = 11, StartMenu = 12, Startup = 13, RetryLocks = 14, TerminateLocks = 15, Information = 16, InformationSummary = 17, ProjectGitHub = 18, PostAction = 19, LockedItems = 20 };
enum class Page { Welcome, Directory, Confirm, Final, Eula, Custom, Result, Locks, Components, Information };
#ifdef SETUP_DEMO
enum class DemoMode { Install, Upgrade, SameVersion, Downgrade, Extract, Uninstall };
enum class DemoVariation { Default, Alternate, AllSelected, NoneSelected, NoPrograms, NoFiles, NoLocks, KeepData, RemoveData, Unavailable };
struct DemoScene {
    Page page;
    const char* label;
    OperationPhase phase = OperationPhase::Ready;
    DemoVariation variation = DemoVariation::Default;
};
enum DemoControlId { DemoModeChoice = 101, DemoPrevious, DemoNext, DemoPosition, DemoNavigationToggle };
constexpr auto DemoModeLabels = std::array{
    "Installer_DemoInstall", "Installer_DemoUpgrade", "Installer_DemoSameVersion", "Installer_DemoDowngrade",
    "Installer_DemoExtract", "Installer_DemoUninstall"
};
#else
constexpr UINT RefreshInstallerNavigation = WM_APP + 2;
constexpr UINT RequestLockPage = WM_APP + 3;
struct LockRequest { const LockReport& report; std::promise<LockDecision> decision; };
struct Result { bool failed = false, cancelled = false; std::wstring reason; };
#endif
constexpr auto ProjectUrl = L"https://github.com/EricZhang233/EricSoftInstaller";
struct Palette {
    COLORREF background = RGB(243, 243, 243), text = RGB(32, 32, 32), muted = RGB(96, 96, 96);
    COLORREF surface = RGB(255, 255, 255), border = RGB(210, 210, 210), accent = RGB(0, 95, 184);
    COLORREF error = RGB(196, 43, 28), success = RGB(16, 124, 16);
    bool contrast = false;
};
struct View {
    Options options;
    Options choices;
    Record installed;
    InstallerHomeDraw drawHome = nullptr;
    const InstallerPage* eula = nullptr;
    const InstallerPage* custom = nullptr;
#ifdef SETUP_DEMO
    DemoMode demoMode = DemoMode::Install;
    bool demoNavigation = true, demoPendingLocks = false;
    Options demoDefaults;
    UINT_PTR demoTimer = 0, demoTimerSequence = 0;
    std::vector<DemoScene> demoScenes;
    size_t demoIndex = 0;
    LockReport demoLocks;
    HWND demoControls = nullptr;
    HFONT demoFont = nullptr;
#else
    std::function<void(const Options&)> execute;
    LockRequest* lockRequest = nullptr;
    LockDecision lockDecision = LockDecision::Cancel;
#endif
    OperationState operation;
    std::wstring failureReason;
    const LockReport* locks = nullptr;
    Palette colors;
    bool uninstall = false, cancelAccepted = false, animations = true;
    static constexpr int height = 300;
    Page page = Page::Welcome;
    int result = 1, dpi = 96, defaultButton = Action;
    HFONT font = nullptr, titleFont = nullptr, metadataFont = nullptr, emphasisFont = nullptr;
    HICON icon = nullptr;
    HBRUSH background = nullptr, surface = nullptr;
    HWND host = nullptr, directory = nullptr, desktop = nullptr, menu = nullptr, status = nullptr, progress = nullptr, hot = nullptr;
    HWND pageContent = nullptr;
    HWND startup = nullptr;
    HWND componentList = nullptr;
    HWND informationPane = nullptr;
    int informationRowHeight = 1;
    std::vector<HWND> controls;
};
static int Scale(const View& view, int value) { return MulDiv(value, view.dpi, 96); }
static COLORREF Blend(COLORREF first, COLORREF second, int percentage) {
    return RGB((GetRValue(first) * (100 - percentage) + GetRValue(second) * percentage) / 100,
        (GetGValue(first) * (100 - percentage) + GetGValue(second) * percentage) / 100,
        (GetBValue(first) * (100 - percentage) + GetBValue(second) * percentage) / 100);
}
static void Appearance(View& view) {
    view.colors = Palette{};
    HIGHCONTRASTW contrast{ sizeof(contrast) };
    if (SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(contrast), &contrast, 0) && (contrast.dwFlags & HCF_HIGHCONTRASTON)) {
        view.colors.contrast = true;
        view.colors.background = view.colors.surface = GetSysColor(COLOR_WINDOW);
        view.colors.text = GetSysColor(COLOR_WINDOWTEXT);
        view.colors.muted = GetSysColor(COLOR_GRAYTEXT);
        view.colors.border = GetSysColor(COLOR_WINDOWTEXT);
        view.colors.accent = GetSysColor(COLOR_HIGHLIGHT);
        view.colors.success = view.colors.error = view.colors.text;
    } else {
        DWORD color = 0; BOOL opaque = FALSE;
        if (SUCCEEDED(DwmGetColorizationColor(&color, &opaque))) {
            COLORREF accent = RGB((color >> 16) & 255, (color >> 8) & 255, color & 255);
            int lightness = GetRValue(accent) * 299 + GetGValue(accent) * 587 + GetBValue(accent) * 114;
            view.colors.accent = lightness > 150000 ? Blend(accent, RGB(0, 0, 0), 28) : accent;
        }
    }
    BOOL animations = TRUE;
    SystemParametersInfoW(SPI_GETCLIENTAREAANIMATION, 0, &animations, 0);
    view.animations = animations != FALSE;
    if (view.background) DeleteObject(view.background);
    if (view.surface) DeleteObject(view.surface);
    view.background = CreateSolidBrush(view.colors.background);
    view.surface = CreateSolidBrush(view.colors.surface);
    if (view.host && !view.colors.contrast) {
        DWM_WINDOW_CORNER_PREFERENCE corners = DWMWCP_ROUND;
        DwmSetWindowAttribute(view.host, DWMWA_WINDOW_CORNER_PREFERENCE, &corners, sizeof(corners));
        DwmSetWindowAttribute(view.host, DWMWA_CAPTION_COLOR, &view.colors.background, sizeof(COLORREF));
        DwmSetWindowAttribute(view.host, DWMWA_TEXT_COLOR, &view.colors.text, sizeof(COLORREF));
    }
}
static void Fonts(View& view) {
    for (HFONT font : {view.font, view.titleFont, view.metadataFont, view.emphasisFont}) if (font) DeleteObject(font);
    auto family = PRIMARYLANGID(GetUserDefaultUILanguage()) == LANG_CHINESE ? L"Microsoft YaHei UI" : L"Segoe UI";
    view.font = CreateFontW(-Scale(view, 15), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, family);
    view.titleFont = CreateFontW(-Scale(view, 22), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, family);
    view.metadataFont = CreateFontW(-Scale(view, 13), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, family);
    view.emphasisFont = CreateFontW(-Scale(view, 15), 0, 0, 0, FW_SEMIBOLD, FALSE, FALSE, FALSE, DEFAULT_CHARSET, 0, 0, CLEARTYPE_QUALITY, 0, family);
    if (view.icon) DestroyIcon(view.icon);
    view.icon = static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(100), IMAGE_ICON, Scale(view, 56), Scale(view, 56), 0));
}
static void DrawButton(View& view, const DRAWITEMSTRUCT& item);
static LRESULT CALLBACK ButtonProcedure(HWND button, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data) {
    auto& view = *reinterpret_cast<View*>(data);
    if ((message == WM_PAINT || message == WM_PRINTCLIENT) && GetDlgCtrlID(button) == Information) {
        PAINTSTRUCT paint{};
        DRAWITEMSTRUCT item{};
        item.CtlID = Information;
        item.hwndItem = button;
        item.hDC = message == WM_PAINT ? BeginPaint(button, &paint) : reinterpret_cast<HDC>(wParam);
        GetClientRect(button, &item.rcItem);
        if (GetFocus() == button) item.itemState |= ODS_FOCUS;
        if (SendMessageW(button, BM_GETSTATE, 0, 0) & BST_PUSHED) item.itemState |= ODS_SELECTED;
        DrawButton(view, item);
        if (message == WM_PAINT) EndPaint(button, &paint);
        return 0;
    }
    if (message == WM_MOUSEMOVE && view.hot != button) {
        if (view.hot) InvalidateRect(view.hot, nullptr, FALSE);
        view.hot = button;
        TRACKMOUSEEVENT tracking{ sizeof(tracking), TME_LEAVE, button, 0 };
        TrackMouseEvent(&tracking);
        InvalidateRect(button, nullptr, FALSE);
    }
    if (message == WM_MOUSELEAVE || message == WM_NCDESTROY) {
        if (view.hot == button) view.hot = nullptr;
        if (message == WM_MOUSELEAVE) InvalidateRect(button, nullptr, FALSE);
    }
    if (message == WM_SETFOCUS || message == WM_KILLFOCUS) InvalidateRect(button, nullptr, FALSE);
    return DefSubclassProc(button, message, wParam, lParam);
}
static HWND Control(View& view, const wchar_t* type, const std::wstring& text, DWORD style, int x, int y, int width, int height, int id = 0, HFONT font = nullptr, bool secondary = false) {
    bool label = wcscmp(type, L"STATIC") == 0;
    bool button = wcscmp(type, L"BUTTON") == 0;
    if ((label || button) && text.empty()) return nullptr;
    if (label) style |= SS_NOPREFIX;
    HWND control = CreateWindowExW(0, type, text.c_str(), WS_CHILD | WS_VISIBLE | style, Scale(view, x), Scale(view, y), Scale(view, width), Scale(view, height), view.host, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
    Check(control != nullptr, "CreateControl");
    SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font ? font : view.font), TRUE);
    if (secondary) Check(SetPropW(control, L"Setup.SecondaryText", reinterpret_cast<HANDLE>(1)) != FALSE, "SetTextStyle");
    if (!view.colors.contrast) SetWindowTheme(control, L"Explorer", nullptr);
    if (button && ((style & BS_TYPEMASK) == BS_OWNERDRAW || id == Information))
        SetWindowSubclass(control, ButtonProcedure, 1, reinterpret_cast<DWORD_PTR>(&view));
    view.controls.push_back(control);
    return control;
}
static HWND Button(View& view, const std::string& key, int x, int width, int id) {
    return Control(view, L"BUTTON", Text(key), WS_TABSTOP | BS_OWNERDRAW, x, view.height - 52, width, 32, id);
}
static HWND InformationToggle(View& view) {
    auto toggle = Control(view, L"BUTTON", BuiltInText("Installer_InformationTitle"),
        WS_TABSTOP | BS_AUTOCHECKBOX, 11, view.height - 52, 32, 32, Information);
    SendMessageW(toggle, BM_SETCHECK, view.page == Page::Information ? BST_CHECKED : BST_UNCHECKED, 0);
    return toggle;
}
static InstallerPageContext PageContext(const View& view) {
    return {view.pageContent, GetDlgItem(view.host, Action), view.font, view.dpi, view.options.root.c_str()};
}
void InstallerPageContext::RefreshNavigation() const {
#ifndef SETUP_DEMO
    PostMessageW(GetParent(content), RefreshInstallerNavigation, reinterpret_cast<WPARAM>(content), 0);
#endif
}
#ifndef SETUP_DEMO
static LRESULT CALLBACK PageContentProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR) {
    auto parent = GetParent(window);
    auto result = DefSubclassProc(window, message, wParam, lParam);
    if (message == WM_COMMAND || message == WM_NOTIFY)
        PostMessageW(parent, RefreshInstallerNavigation, reinterpret_cast<WPARAM>(window), 0);
    return result;
}
static void UpdatePageNavigation(View& view, const InstallerPage& page) {
    auto context = PageContext(view);
    try {
        bool allowed = page.canContinue && page.canContinue(context);
        EnableWindow(context.nextButton, allowed);
        view.defaultButton = allowed && context.nextButton ? Action : 0;
    } catch (...) {
        EnableWindow(context.nextButton, FALSE);
        view.defaultButton = 0;
        throw;
    }
}
#endif
static HWND CreatePageContent(View& view) {
    DWORD style = WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN;
#ifdef SETUP_DEMO
    if (view.demoNavigation) style |= WS_DISABLED;
#endif
    auto content = CreateWindowExW(WS_EX_CONTROLPARENT, L"STATIC", L"", style,
        Scale(view, 20), Scale(view, 80), Scale(view, 520), Scale(view, 154), view.host, nullptr, GetModuleHandleW(nullptr), nullptr);
    Check(content != nullptr, "CreateInstallerPage");
    view.controls.push_back(content);
    return content;
}
static void DrawPageContent(View& view, const InstallerPage* page) {
#ifdef SETUP_DEMO
    EnableWindow(GetDlgItem(view.host, Action), !view.demoNavigation || view.demoScenes[view.demoIndex].variation != DemoVariation::Unavailable);
    if (!page) {
        auto key = view.page == Page::Eula ? "Installer_DemoMissingEula" : "Installer_DemoMissingCustom";
        Control(view, L"STATIC", BuiltInText(key), 0, 20, 86, 520, 40);
        return;
    }
    view.pageContent = CreatePageContent(view);
    if (page->draw) page->draw(PageContext(view));
#else
    EnableWindow(GetDlgItem(view.host, Action), FALSE);
    Check(page && page->draw && page->canContinue, "MissingInstallerPageCallback");
    view.pageContent = CreatePageContent(view);
    Check(SetWindowSubclass(view.pageContent, PageContentProcedure, 1, 0) != FALSE, "TrackInstallerPageControls");
    page->draw(PageContext(view));
    UpdatePageNavigation(view, *page);
#endif
}
static std::wstring SelectedDirectory(const View& view, const std::wstring& value) {
#ifdef SETUP_DEMO
    auto path = fs::path(value).lexically_normal().make_preferred();
    while (path != path.root_path() && path.filename().empty()) path = path.parent_path();
    if (!path.is_absolute() || path == path.root_path()) throw std::runtime_error(Utf8(Text("Installer_InvalidDirectory")));
    if (AppendInstallDirectoryName && _wcsicmp(path.filename().c_str(), InstallDirectoryName) != 0 &&
        _wcsicmp(path.c_str(), view.demoDefaults.root.c_str()) != 0) path /= InstallDirectoryName;
    return path.wstring();
#else
    static_cast<void>(view);
    return Destination(value);
#endif
}
static void SavePath(View& view, bool validate) {
    if (!view.directory) return;
    wchar_t path[32768]{};
    GetWindowTextW(view.directory, path, 32768);
    view.options.root = validate ? SelectedDirectory(view, path) : std::wstring(path);
    if (view.desktop) view.options.desktop = SendMessageW(view.desktop, BM_GETCHECK, 0, 0) == BST_CHECKED;
    if (view.menu) view.options.menu = SendMessageW(view.menu, BM_GETCHECK, 0, 0) == BST_CHECKED;
    view.choices.root = view.options.root;
    if (!view.options.extract) {
        view.choices.desktop = view.options.desktop;
        view.choices.menu = view.options.menu;
        view.choices.startup = view.options.startup;
    }
    if (validate) SetWindowTextW(view.directory, view.options.root.c_str());
}
static bool StartupAvailable(const View& view) {
    if (StartupMode == StartupPolicy::Disabled || view.options.extract) return false;
#ifdef SETUP_DEMO
    return !view.demoNavigation || view.demoScenes[view.demoIndex].variation != DemoVariation::Unavailable;
#else
    try { return !ConfiguredStartupTarget(Destination(view.options.root)).empty(); }
    catch (const std::exception&) { return false; }
#endif
}
static bool StartupSelected(const View& view) {
    return StartupMode == StartupPolicy::Required ||
        view.options.startup.value_or(StartupMode == StartupPolicy::Checked);
}
static std::wstring StartupLabel() {
    if (ConfiguredStartupScope == StartupRegistryScope::System) {
        auto label = Text("Installer_SystemLoginStartup");
        if (!label.empty()) return label;
    }
    return Text("Installer_LoginStartup");
}
static void RefreshStartupChoice(View& view) {
    if (!view.startup) return;
    bool available = StartupAvailable(view);
    if (!available) view.options.startup.reset();
    ShowWindow(view.startup, available ? SW_SHOW : SW_HIDE);
    EnableWindow(view.startup, available && StartupMode != StartupPolicy::Required);
    SendMessageW(view.startup, BM_SETCHECK, StartupSelected(view) ? BST_CHECKED : BST_UNCHECKED, 0);
}
static void Browse(View& view) {
    IFileOpenDialog* dialog = nullptr;
    Check(SUCCEEDED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&dialog))), "FolderDialog");
    std::unique_ptr<IFileOpenDialog, void(*)(IFileOpenDialog*)> scoped(dialog, [](auto value) { value->Release(); });
    DWORD flags = 0;
    Check(SUCCEEDED(dialog->GetOptions(&flags)) && SUCCEEDED(dialog->SetOptions(flags | FOS_PICKFOLDERS | FOS_FORCEFILESYSTEM | FOS_NOCHANGEDIR)), "FolderOptions");
    auto title = Text(view.options.extract ? "Installer_ExtractDirectory" : "Installer_Directory");
    if (!title.empty()) dialog->SetTitle(title.c_str());
    if (FAILED(dialog->Show(view.host))) return;
    IShellItem* item = nullptr;
    Check(SUCCEEDED(dialog->GetResult(&item)), "FolderResult");
    std::unique_ptr<IShellItem, void(*)(IShellItem*)> folder(item, [](auto value) { value->Release(); });
    PWSTR path = nullptr;
    Check(SUCCEEDED(folder->GetDisplayName(SIGDN_FILESYSPATH, &path)), "FolderPath");
    std::wstring selected(path);
    CoTaskMemFree(path);
    view.options.root = SelectedDirectory(view, selected);
    SetWindowTextW(view.directory, view.options.root.c_str());
    RefreshStartupChoice(view);
}
static std::string WorkingKey(const View& view) {
    return view.uninstall ? "Installer_Uninstalling" : view.options.extract ? "Installer_Extracting" : view.options.update ? "Installer_Upgrading" : "Installer_Installing";
}
static std::string StatusKey(const View& view) {
    switch (view.operation.phase) {
        case OperationPhase::Ready: return "Installer_Ready";
        case OperationPhase::Running: return WorkingKey(view);
        case OperationPhase::Cancelling: return "Installer_Cancelling";
        case OperationPhase::Succeeded: return view.uninstall ? view.options.keepData ? "Installer_UninstalledRetained" : "Installer_Uninstalled" : view.options.extract ? "Installer_Extracted" : view.options.update ? "Installer_Upgraded" : "Installer_Installed";
        case OperationPhase::Failed: return "Installer_Failed";
        case OperationPhase::Cancelled: return "Installer_Cancelled";
    }
    return "Installer_Ready";
}
static bool IsVersionConfirmation(const View& view) {
    return view.page == Page::Confirm && view.options.update && !view.options.extract && !view.uninstall;
}
enum class TextStyle { Normal, Emphasis, Secondary, Warning };
struct TextBlock { std::wstring text; TextStyle style = TextStyle::Normal; int gap = 0; };
static std::vector<TextBlock> UninstallLocationBlocks(const Options& options, bool result) {
    auto directory = LabeledText("Installer_Directory", options.root);
    if (result) {
        auto label = Text("Installer_ProgramDirectory");
        if (label.empty()) label = BuiltInText("Installer_ProgramDirectory");
        directory = label + L": " + options.root;
    }
    std::vector<TextBlock> blocks{{std::move(directory)}};
    auto data = UninstallDataSummary(options);
    auto label = Text("Installer_DataDirectory");
    if (result) {
        if (data.empty()) data = BuiltInText("Installer_InfoNone");
        if (label.empty()) label = BuiltInText("Installer_DataDirectory");
    }
    if (!label.empty() && !data.empty()) {
        auto separator = data.find(L"\r\n") != std::wstring::npos ? L":\r\n" : L": ";
        blocks.push_back({label + separator + data, TextStyle::Secondary, 8});
    }
    return blocks;
}
static std::vector<TextBlock> OverviewBlocks(const View& view, const char* versionRestriction) {
    if (view.uninstall) return UninstallLocationBlocks(view.options, false);
    if (view.options.update && !view.options.extract) {
        if (!versionRestriction) return {};
        auto warning = Text(versionRestriction);
        if (warning.empty()) warning = BuiltInText(versionRestriction);
        return {{std::move(warning), TextStyle::Warning}};
    }
    std::vector<TextBlock> blocks{
        {Text(view.options.extract ? "Installer_ExtractDirectory" : "Installer_Directory"), TextStyle::Emphasis},
        {view.options.root}};
    if (view.options.extract)
        blocks.push_back({Text("Installer_ExtractOnly"), TextStyle::Secondary, 8});
    return blocks;
}
static std::wstring Overview(const std::vector<TextBlock>& blocks) {
    std::wstring text;
    for (const auto& block : blocks) {
        if (block.text.empty()) continue;
        if (!text.empty()) text += block.gap ? L"\r\n\r\n" : L"\r\n";
        text += block.text;
    }
    return text;
}
static std::wstring HomeText(const View& view) {
    if (view.uninstall) return Text("Installer_UninstallDescription");
    if (!view.installed) return Text("Installer_WelcomeBody");
    auto body = Text("Installer_RegisteredBody");
    auto version = LabeledText("Installer_InstalledVersion", view.installed.version);
    if (!body.empty() && !version.empty()) body += L"\r\n";
    return body + version;
}
static int TextHeight(View& view, const std::wstring& text, HFONT font = nullptr, int width = 520) {
    if (text.empty()) return 0;
    HDC context = GetDC(view.host);
    HGDIOBJ previous = SelectObject(context, font ? font : view.font);
    RECT rectangle{0, 0, Scale(view, width), 0};
    DrawTextW(context, text.c_str(), static_cast<int>(text.size()), &rectangle, DT_CALCRECT | DT_WORDBREAK | DT_NOPREFIX | DT_EDITCONTROL);
    SelectObject(context, previous);
    ReleaseDC(view.host, context);
    return std::max(20, MulDiv(rectangle.bottom, 96, view.dpi) + 4);
}
static HFONT BlockFont(const View& view, const TextBlock& block) {
    return block.style == TextStyle::Emphasis ? view.emphasisFont : block.style == TextStyle::Secondary ? view.metadataFont : view.font;
}
static int BlocksHeight(View& view, const std::vector<TextBlock>& blocks) {
    int height = 0;
    for (const auto& block : blocks)
        if (!block.text.empty()) height += block.gap + TextHeight(view, block.text, BlockFont(view, block));
    return height;
}
static void RenderBlocks(View& view, const std::vector<TextBlock>& blocks, int top) {
    for (const auto& block : blocks) {
        if (block.text.empty()) continue;
        top += block.gap;
        int height = TextHeight(view, block.text, BlockFont(view, block));
        auto label = Control(view, L"STATIC", block.text, 0, 20, top, 520, height, 0, BlockFont(view, block), block.style == TextStyle::Secondary);
        if (block.style == TextStyle::Warning) SetPropW(label, L"Setup.WarningText", reinterpret_cast<HANDLE>(1));
        top += height;
    }
}
struct ConfirmationItem {
    std::wstring label;
    int id = 0;
    bool selected = false, required = false;
    int x = 0, y = 0, width = 0, height = 0;
    bool multiline = false;
};
static std::vector<ConfirmationItem> ConfirmationItems(View& view) {
    std::vector<ConfirmationItem> items;
    if (view.options.extract) return items;
    if (!view.uninstall && !view.options.update) {
        items.push_back({Text(view.options.menu ? "Installer_WillCreateStartMenu" : "Installer_WillSkipStartMenu")});
        if (view.options.desktop) items.push_back({Text("Installer_WillCreateDesktop")});
        if (StartupAvailable(view) && StartupSelected(view)) items.push_back({StartupLabel()});
    }
    if (view.operation.Pending()) return items;
    if (view.uninstall && !UninstallDataTargets(view.options).empty()) {
        auto label = Text("Installer_RetainData");
        if (label.empty()) view.options.keepData = true;
        else items.push_back({std::move(label), KeepData, view.options.keepData});
    }
    const auto& action = view.uninstall ? PostUninstall : PostInstall;
    if (action.mode != PostActionPolicy::Disabled) {
        auto label = Text(action.friendlyName);
        if (label.empty()) label = BuiltInText(action.friendlyName);
        items.push_back({std::move(label), PostAction, PostActionEnabled(action, view.options.postAction), action.mode == PostActionPolicy::Required});
    }
    return items;
}
static HFONT ConfirmationFont(const View& view, const ConfirmationItem& item) {
    if (item.id == KeepData) return view.emphasisFont;
    return item.id ? view.font : view.metadataFont;
}
static int SingleLineWidth(HDC context, const std::wstring& text) {
    RECT bounds{};
    DrawTextW(context, text.c_str(), static_cast<int>(text.size()), &bounds, DT_CALCRECT | DT_NOPREFIX | DT_SINGLELINE);
    return bounds.right;
}
static int LayoutConfirmationItems(View& view, std::vector<ConfirmationItem>& items) {
    constexpr int width = 520, gap = 16, checkboxSpace = 26;
    int left = 0, top = 0, rowHeight = 0;
    HDC context = GetDC(view.host);
    auto original = SelectObject(context, view.font);
    for (auto& item : items) {
        if (item.label.empty()) continue;
        auto font = ConfirmationFont(view, item);
        SelectObject(context, font);
        int inset = item.id ? checkboxSpace : 0;
        int needed = MulDiv(SingleLineWidth(context, item.label), 96, view.dpi) + inset + 2;
        item.multiline = needed > width || item.label.find_first_of(L"\r\n") != std::wstring::npos;
        item.width = item.multiline ? width : needed;
        item.height = item.multiline ? std::clamp(TextHeight(view, item.label, font, width - inset), 24, 52) : 24;
        if (left + item.width > width) {
            left = 0;
            top += rowHeight;
            rowHeight = 0;
        }
        item.x = left;
        item.y = top;
        left += item.width + gap;
        rowHeight = std::max(rowHeight, item.height);
    }
    SelectObject(context, original);
    ReleaseDC(view.host, context);
    return top + rowHeight;
}
static void RenderConfirmationItems(View& view, const std::vector<ConfirmationItem>& items, int top) {
    for (const auto& item : items) {
        if (item.label.empty()) continue;
        auto font = ConfirmationFont(view, item);
        if (item.id) {
            DWORD style = BS_AUTOCHECKBOX | (item.required ? WS_DISABLED : WS_TABSTOP) | (item.multiline ? BS_MULTILINE : 0);
            auto checkbox = Control(view, L"BUTTON", item.label, style, 20 + item.x, top + item.y, item.width, item.height, item.id, font);
            SendMessageW(checkbox, BM_SETCHECK, item.selected ? BST_CHECKED : BST_UNCHECKED, 0);
        } else {
            Control(view, L"STATIC", item.label, item.multiline ? 0 : SS_CENTERIMAGE, 20 + item.x, top + item.y, item.width, item.height, 0, font, true);
        }
    }
}
static void ClearControls(View& view) {
    for (auto control = view.controls.rbegin(); control != view.controls.rend(); ++control) DestroyWindow(*control);
    view.controls.clear();
    view.directory = view.desktop = view.menu = view.status = view.progress = view.hot = view.pageContent = nullptr;
    view.startup = nullptr;
    view.componentList = nullptr;
    view.informationPane = nullptr;
}
static Page ComponentDetails(const View& view) {
    return !view.options.extract && !Components.empty() ? Page::Components : Page::Confirm;
}
static Page InstallDetails(const View& view) {
    return view.options.update ? ComponentDetails(view) : Page::Directory;
}
static bool HasCustomResultPage(const View& view) {
    return !view.uninstall && view.custom && (!view.options.extract || ShowCustomAfterExtract);
}
static std::wstring HeadingText(const View& view) {
    switch (view.page) {
        case Page::Welcome: return Text(view.uninstall ? "Installer_UninstallTitle" : view.installed ? "Installer_UpgradeTitle" : "Installer_Title");
        case Page::Directory: return Text("Installer_Choose");
        case Page::Confirm: return Text(IsVersionConfirmation(view) ? "Installer_VersionChange" : "Installer_Overview");
        case Page::Eula:
        case Page::Custom: {
            auto page = view.page == Page::Eula ? view.eula : view.custom;
            auto title = page && page->title ? page->title() : nullptr;
            if (title && std::wstring_view(title).find_first_not_of(L" \t\r\n") != std::wstring_view::npos) return title;
            const auto* key = view.page == Page::Eula ? "Installer_EulaTitle" : "Installer_CustomTitle";
            auto fallback = Text(key);
            return fallback.empty() ? BuiltInText(key) : fallback;
        }
        case Page::Result:
        case Page::Final: return Text(view.operation.phase == OperationPhase::Succeeded ? "Installer_Complete" : "Installer_FailedTitle");
        case Page::Locks: break;
        case Page::Components: {
            auto title = Text("Installer_Components");
            return title.empty() ? BuiltInText("Installer_Components") : title;
        }
        case Page::Information: break;
    }
    return {};
}
static void RenderVersionComparison(View& view) {
    constexpr int valueWidth = 212;
    auto onPanel = [](HWND control) {
        if (control) SetPropW(control, L"Setup.Surface", reinterpret_cast<HANDLE>(1));
    };
    auto version = [&](const char* key, std::wstring value, int x) {
        onPanel(Control(view, L"STATIC", Text(key), 0, x, 86, valueWidth, 20, 0, view.metadataFont, true));
        if (value.empty()) value = Text("Installer_UnknownVersion");
        auto context = GetDC(view.host);
        auto previous = SelectObject(context, view.titleFont);
        auto font = SingleLineWidth(context, value) <= Scale(view, valueWidth) ? view.titleFont : view.emphasisFont;
        SelectObject(context, previous);
        ReleaseDC(view.host, context);
        onPanel(Control(view, L"STATIC", value, SS_CENTERIMAGE | SS_ENDELLIPSIS, x, 106, valueWidth, 28, 0, font));
    };
    version("Installer_InstalledVersion", view.installed.version, 36);
    auto arrow = Control(view, L"STATIC", L"\u2192", SS_CENTER | SS_CENTERIMAGE, 254, 97, 52, 30, 0, view.titleFont);
    onPanel(arrow);
    SetPropW(arrow, L"Setup.AccentText", reinterpret_cast<HANDLE>(1));
    version("Installer_TargetVersion", Version, 312);
}
static std::wstring LockText(const char* key) {
    auto translated = Text(key);
    return translated.empty() ? BuiltInText(key) : translated;
}
static void RenderLocks(View& view) {
    const auto& report = *view.locks;
    auto heading = LockText("Installer_LocksTitle");
    constexpr int headingWidth = 444;
    Control(view, L"STATIC", heading, 0, 20, 14, headingWidth, 32, 0, view.titleFont);
    Control(view, L"STATIC", LockText("Installer_LockedItems"), 0, 20, 60, headingWidth, 20, 0, view.emphasisFont);
    if (report.programs.empty() && report.files.empty()) {
        Control(view, L"STATIC", LockText("Installer_NoLockedItems"), 0, 20, 90, 520, 24, 0, view.metadataFont, true);
    } else {
        auto list = Control(view, WC_LISTVIEWW, L"", WS_TABSTOP | LVS_REPORT | LVS_NOCOLUMNHEADER | LVS_SINGLESEL,
            20, 84, 520, 148, LockedItems);
        ListView_SetExtendedListViewStyle(list, LVS_EX_FULLROWSELECT | LVS_EX_DOUBLEBUFFER | LVS_EX_LABELTIP);
        ListView_SetBkColor(list, view.colors.background);
        ListView_SetTextBkColor(list, view.colors.background);
        ListView_SetTextColor(list, view.colors.text);
        LVCOLUMNW column{};
        column.mask = LVCF_WIDTH;
        column.cx = Scale(view, 520);
        SendMessageW(list, LVM_INSERTCOLUMNW, 0, reinterpret_cast<LPARAM>(&column));
        int index = 0;
        auto add = [&](const std::wstring& text) {
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = index++;
            item.pszText = const_cast<wchar_t*>(text.c_str());
            SendMessageW(list, LVM_INSERTITEMW, 0, reinterpret_cast<LPARAM>(&item));
        };
        for (const auto& program : report.programs) add(program);
        for (const auto& file : report.files) add(file.wstring());
        ListView_SetColumnWidth(list, 0, LVSCW_AUTOSIZE);
        RECT bounds{};
        GetClientRect(list, &bounds);
        ListView_SetColumnWidth(list, 0, std::max(static_cast<int>(bounds.right), ListView_GetColumnWidth(list, 0)));
    }
    Control(view, L"BUTTON", LockText("Installer_Cancel"),
        WS_TABSTOP | BS_OWNERDRAW, 20, view.height - 52, 100, 32, Cancel);
    auto retry = Control(view, L"BUTTON", LockText("Installer_LocksRetry"),
        WS_TABSTOP | BS_OWNERDRAW, 246, view.height - 52, 100, 32, RetryLocks);
    auto terminate = Control(view, L"BUTTON", LockText("Installer_LocksTerminate"),
        WS_TABSTOP | BS_OWNERDRAW, 354, view.height - 52, 186, 32, TerminateLocks);
    EnableWindow(terminate, report.canTerminate);
    view.defaultButton = RetryLocks;
    SetFocus(retry);
    InvalidateRect(view.host, nullptr, TRUE);
}
static void ScrollInformation(View& view, HWND pane, int position) {
    SCROLLINFO scroll{sizeof(scroll), SIF_POS};
    int height = view.informationRowHeight;
    scroll.nPos = (std::max(0, position) + height / 2) / height * height;
    auto top = SetScrollInfo(pane, SB_VERT, &scroll, TRUE);
    if (auto content = GetWindow(pane, GW_CHILD))
        SetWindowPos(content, nullptr, 0, -top, 0, 0, SWP_NOSIZE | SWP_NOZORDER | SWP_NOACTIVATE);
}
static LRESULT CALLBACK InformationPaneProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data) {
    auto& view = *reinterpret_cast<View*>(data);
    if (message == WM_CTLCOLORSTATIC) return SendMessageW(view.host, message, wParam, lParam);
    if (message == WM_GETDLGCODE) return DLGC_WANTARROWS;
    if (message == WM_VSCROLL || message == WM_MOUSEWHEEL || message == WM_KEYDOWN) {
        SCROLLINFO scroll{sizeof(scroll), SIF_ALL};
        GetScrollInfo(window, SB_VERT, &scroll);
        int amount = view.informationRowHeight;
        int position = scroll.nPos;
        if (message == WM_MOUSEWHEEL) {
            UINT lines = 3;
            SystemParametersInfoW(SPI_GETWHEELSCROLLLINES, 0, &lines, 0);
            amount = lines == WHEEL_PAGESCROLL ? static_cast<int>(scroll.nPage) : amount * static_cast<int>(lines);
            position -= MulDiv(GET_WHEEL_DELTA_WPARAM(wParam), amount, WHEEL_DELTA);
        } else {
            UINT action = LOWORD(wParam);
            if (message == WM_KEYDOWN) {
                switch (wParam) {
                    case VK_UP: action = SB_LINEUP; break;
                    case VK_DOWN: action = SB_LINEDOWN; break;
                    case VK_PRIOR: action = SB_PAGEUP; break;
                    case VK_NEXT: action = SB_PAGEDOWN; break;
                    case VK_HOME: action = SB_TOP; break;
                    case VK_END: action = SB_BOTTOM; break;
                    default: return DefSubclassProc(window, message, wParam, lParam);
                }
            }
            switch (action) {
                case SB_LINEUP: position -= amount; break;
                case SB_LINEDOWN: position += amount; break;
                case SB_PAGEUP: position -= static_cast<int>(scroll.nPage); break;
                case SB_PAGEDOWN: position += static_cast<int>(scroll.nPage); break;
                case SB_TOP: position = scroll.nMin; break;
                case SB_BOTTOM: position = scroll.nMax; break;
                case SB_THUMBPOSITION: case SB_THUMBTRACK: position = scroll.nTrackPos; break;
                default: return 0;
            }
        }
        ScrollInformation(view, window, position);
        return 0;
    }
    return DefSubclassProc(window, message, wParam, lParam);
}
static LRESULT CALLBACK InformationContentProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam, UINT_PTR, DWORD_PTR data) {
    auto& view = *reinterpret_cast<View*>(data);
    if (message == WM_CTLCOLORSTATIC) return SendMessageW(view.host, message, wParam, lParam);
    if (message == WM_NOTIFY) {
        auto notification = reinterpret_cast<NMHDR*>(lParam);
        if (notification->idFrom == ProjectGitHub) {
            if (notification->code == NM_CLICK || notification->code == NM_RETURN) {
#ifndef SETUP_DEMO
                auto result = ShellExecuteW(view.host, L"open", ProjectUrl, nullptr, nullptr, SW_SHOWNORMAL);
                if (reinterpret_cast<INT_PTR>(result) <= 32) Log(L"Could not open the EricSoftInstaller project page");
#endif
                return 0;
            }
            if (notification->code == NM_SETFOCUS) ScrollInformation(view, GetParent(window), 0);
        }
    }
    return DefSubclassProc(window, message, wParam, lParam);
}
static std::vector<std::wstring> InformationLines(HDC dc, std::wstring_view text, int width) {
    std::vector<std::wstring> lines;
    while (!text.empty()) {
        auto end = text.find_first_of(L"\r\n");
        auto paragraph = text.substr(0, end);
        if (paragraph.empty()) lines.emplace_back();
        while (!paragraph.empty()) {
            int fit = 0;
            SIZE extent{};
            Check(GetTextExtentExPointW(dc, paragraph.data(), static_cast<int>(paragraph.size()), width, &fit, nullptr, &extent) != FALSE,
                "MeasureInformationLine");
            auto count = static_cast<size_t>(std::max(1, fit));
            if (count < paragraph.size()) {
                auto fitted = paragraph.substr(0, count);
                auto separator = fitted.find_last_of(L"\\/");
                auto space = fitted.find_last_of(L" \t");
                if (separator != std::wstring_view::npos && separator + 1 >= count / 2) count = separator + 1;
                else if (space != std::wstring_view::npos && space + 1 >= count * 2 / 3) count = space + 1;
                else if (IS_HIGH_SURROGATE(paragraph[count - 1]) && IS_LOW_SURROGATE(paragraph[count]))
                    count = count > 1 ? count - 1 : count + 1;
            }
            lines.emplace_back(paragraph.substr(0, count));
            paragraph.remove_prefix(count);
        }
        if (end == std::wstring_view::npos) break;
        text.remove_prefix(end + (text.substr(end).starts_with(L"\r\n") ? 2 : 1));
    }
    return lines;
}
static void RenderInformation(View& view) {
    auto instance = GetModuleHandleW(nullptr);
    HGDIOBJ previousFont = nullptr;
    auto release = [&](HDC dc) {
        if (previousFont) SelectObject(dc, previousFont);
        ReleaseDC(view.host, dc);
    };
    std::unique_ptr<std::remove_pointer_t<HDC>, decltype(release)> measurement(GetDC(view.host), release);
    Check(measurement != nullptr, "MeasureInformationView");
    HDC dc = measurement.get();
    previousFont = SelectObject(dc, view.metadataFont);
    TEXTMETRICW metrics{};
    Check(GetTextMetricsW(dc, &metrics) != FALSE, "MeasureInformationFont");
    const int pitch = std::max(Scale(view, 17), static_cast<int>(metrics.tmHeight) + Scale(view, 2));
    view.informationRowHeight = pitch;
    const int paneTop = Scale(view, 8);
    const int paneHeight = (Scale(view, view.height - 57) - paneTop) / pitch * pitch;
    constexpr int leftMargin = 24, paneWidth = 516;
    auto pane = CreateWindowExW(WS_EX_CONTROLPARENT, L"STATIC", L"", WS_CHILD | WS_VISIBLE | WS_VSCROLL | WS_TABSTOP | WS_CLIPCHILDREN,
        Scale(view, leftMargin), paneTop, Scale(view, paneWidth), paneHeight, view.host,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(InformationSummary)), instance, nullptr);
    Check(pane != nullptr, "CreateInformationPane");
    view.informationPane = pane;
    view.controls.push_back(pane);
    Check(SetWindowSubclass(pane, InformationPaneProcedure, 1, reinterpret_cast<DWORD_PTR>(&view)) != FALSE, "SubclassInformationPane");

    RECT bounds{};
    GetClientRect(pane, &bounds);
    const int width = bounds.right - Scale(view, 10);
    auto content = CreateWindowExW(WS_EX_CONTROLPARENT, L"STATIC", L"", WS_CHILD | WS_VISIBLE | WS_CLIPCHILDREN,
        0, 0, width, 0, pane, nullptr, instance, nullptr);
    Check(content != nullptr, "CreateInformationContent");
    Check(SetWindowSubclass(content, InformationContentProcedure, 1, reinterpret_cast<DWORD_PTR>(&view)) != FALSE, "SubclassInformationContent");
    auto addLabel = [&](std::wstring_view text, int x, int y, int labelWidth, bool secondary = false) {
        auto lines = InformationLines(dc, text, labelWidth);
        for (const auto& line : lines) {
            auto label = CreateWindowExW(0, L"STATIC", line.c_str(), WS_CHILD | WS_VISIBLE | SS_LEFTNOWORDWRAP | SS_NOPREFIX,
                x, y, labelWidth, pitch, content, nullptr, instance, nullptr);
            Check(label != nullptr, "CreateInformationLabel");
            SendMessageW(label, WM_SETFONT, reinterpret_cast<WPARAM>(view.metadataFont), FALSE);
            if (secondary) SetPropW(label, L"Setup.SecondaryText", reinterpret_cast<HANDLE>(1));
            y += pitch;
        }
        return y;
    };
    int top = addLabel(BuiltInText("Installer_InfoInternal"), 0, 0, width, true);
    top = addLabel(std::wstring(L"EricSoftInstaller  ·  ") + InstallerEngineVersion, 0, top, width);
    top = addLabel(BuiltInText("Installer_AboutProject"), 0, top, width);
    auto linkText = std::wstring(L"<a>") + ProjectUrl + L"</a>";
    auto link = CreateWindowExW(0, WC_LINK, linkText.c_str(), WS_CHILD | WS_VISIBLE | WS_TABSTOP | LWS_TRANSPARENT,
        0, top, width, pitch, content,
        reinterpret_cast<HMENU>(static_cast<INT_PTR>(ProjectGitHub)), instance, nullptr);
    Check(link != nullptr, "CreateInstallerProjectLink");
    SendMessageW(link, WM_SETFONT, reinterpret_cast<WPARAM>(view.metadataFont), FALSE);
    top += 2 * pitch;
    top = addLabel(BuiltInText("Installer_InfoApp"), 0, top, width, true);

    auto installedDirectory = view.installed.root;
#ifndef SETUP_DEMO
    if (view.uninstall) {
        try { installedDirectory = Find(view.options.root, view.options.owner).root; }
        catch (const std::exception&) { Log(L"Could not read the installed directory for the information page"); }
    }
#endif
    auto installDirectory = fs::path(installedDirectory);
    if (installDirectory.empty() && HasConfiguredInstallDirectory) {
        for (const auto& row : InstallerInformation) {
            if (row.format == InstallerInfoFormat::DefaultDirectory && row.value) {
                installDirectory = row.value;
                break;
            }
        }
    }
    const int valueLeft = Scale(view, 136);
    auto addRow = [&](const InstallerInformationEntry& row) {
        auto label = row.label ? BuiltInText(row.label) : std::wstring{};
        auto value = row.value ? std::wstring(row.value) : BuiltInText(row.translation);
        switch (row.format) {
            case InstallerInfoFormat::DefaultDirectory:
                if (!installedDirectory.empty()) {
                    label = BuiltInText("Installer_InfoInstalledDirectory");
                    value = installedDirectory;
                }
                break;
            case InstallerInfoFormat::StartupExecutable: {
                if (!installedDirectory.empty()) {
#ifdef SETUP_DEMO
                    auto target = fs::path(ExpandInstallDirectory(value, installDirectory));
                    value = (installDirectory / target).lexically_normal().make_preferred().wstring();
                    break;
#else
                    auto target = ConfiguredStartupTarget(installDirectory, false);
                    if (!target.empty()) { value = std::move(target); break; }
#endif
                }
                if (!installDirectory.empty()) value = ExpandInstallDirectory(std::move(value), installDirectory);
                break;
            }
            case InstallerInfoFormat::InstallDirectory:
                if (!installDirectory.empty()) value = ExpandInstallDirectory(std::move(value), installDirectory);
                break;
            case InstallerInfoFormat::Text: break;
        }
        const int afterLabel = addLabel(label, 0, top, valueLeft - Scale(view, 10), true);
        top = std::max(afterLabel, addLabel(value, valueLeft, top, width - valueLeft));
    };
    for (const auto& row : InstallerPackageInformation) addRow(row);
    top = addLabel(BuiltInText("Installer_InfoInstallConfiguration"), 0, top, width, true);
    for (const auto& row : InstallerInformation) addRow(row);
    top = addLabel(BuiltInText("Installer_InfoUninstallConfiguration"), 0, top, width, true);
    for (const auto& row : InstallerUninstallInformation) addRow(row);
    SetWindowPos(content, nullptr, 0, 0, width, top, SWP_NOZORDER | SWP_NOACTIVATE);
    SCROLLINFO scroll{sizeof(scroll), SIF_RANGE | SIF_PAGE};
    scroll.nMax = top - 1;
    scroll.nPage = static_cast<UINT>(bounds.bottom);
    SetScrollInfo(pane, SB_VERT, &scroll, TRUE);
    auto toggle = InformationToggle(view);
    view.defaultButton = Information;
    SetFocus(toggle);
    InvalidateRect(view.host, nullptr, TRUE);
}
static void Render(View& view) {
    ClearControls(view);
    if (view.page == Page::Locks) { RenderLocks(view); return; }
    if (view.page == Page::Information) { RenderInformation(view); return; }
#ifndef SETUP_DEMO
    if (view.page == Page::Welcome && !view.uninstall) view.installed = RegisteredInstallation(view.options.owner);
#endif
    bool upgradeConfirmation = IsVersionConfirmation(view);
    auto versionRestriction = upgradeConfirmation ? InstallVersionRestriction(view.installed.version, Version) : nullptr;
    int contentTop = upgradeConfirmation ? 154 : 86;
    auto blocks = view.page == Page::Confirm ? OverviewBlocks(view, versionRestriction) : std::vector<TextBlock>{};
    auto items = view.page == Page::Confirm ? ConfirmationItems(view) : std::vector<ConfirmationItem>{};
    int itemHeight = items.empty() ? 0 : LayoutConfirmationItems(view, items);
    int confirmationSpace = view.height - 64 - contentTop - (view.operation.Pending() ? 47 : 0);
    if (itemHeight > confirmationSpace - 24) {
        for (auto& item : items) {
            if (!item.id) blocks.push_back({std::move(item.label), TextStyle::Secondary});
        }
        std::erase_if(items, [](const ConfirmationItem& item) { return !item.id; });
        itemHeight = items.empty() ? 0 : LayoutConfirmationItems(view, items);
    }
    auto body = view.page == Page::Welcome ? HomeText(view) : Overview(blocks);
    int measuredBodyHeight = view.page == Page::Welcome ? TextHeight(view, body) : BlocksHeight(view, blocks);
    int bodyLimit = itemHeight || upgradeConfirmation ? std::min(104, confirmationSpace - itemHeight) : 104;
    int bodyHeight = std::min(bodyLimit, measuredBodyHeight);
    auto statusMessage = Text(StatusKey(view));
    if (!view.failureReason.empty()) statusMessage += L"\r\n" + view.failureReason;
    int statusHeight = TextHeight(view, statusMessage, view.emphasisFont);
    int messageHeight = std::min(64, statusHeight);
    int pathHeight = std::min(64, TextHeight(view, view.options.root, view.metadataFont));
    int statusTop = contentTop + bodyHeight + (itemHeight ? itemHeight + 8 : 12);
    int pathTop = 86 + messageHeight + 12;
    SetWindowTextW(view.host, Text(view.uninstall ? "Installer_UninstallWindowTitle" : "Installer_WindowTitle").c_str());
    Control(view, L"STATIC", HeadingText(view), 0, 20, 14, 444, 32, 0, view.titleFont);
    if (!upgradeConfirmation) {
        auto publisher = LabeledText("Installer_Publisher", Publisher);
        auto version = LabeledText("Installer_Version", Version);
        if (!publisher.empty() && !version.empty()) publisher += L"  ·  ";
        Control(view, L"STATIC", publisher + version, 0, 20, 50, 444, 20, 0, view.metadataFont, true);
    }
    if (view.page == Page::Welcome) {
        bool showExtract = AllowExtract && !view.uninstall && !Text("Installer_Extract").empty();
        InformationToggle(view);
        Button(view, view.uninstall ? "Installer_Next" : view.installed ? "Installer_Upgrade" : "Installer_Install", showExtract ? 224 : 332, 100, Action);
        if (showExtract) Button(view, "Installer_Extract", 332, 100, Extract);
        if (view.drawHome && !view.uninstall) view.drawHome({CreatePageContent(view), view.font, view.dpi});
        else Control(view, L"STATIC", body, 0, 20, contentTop, 520, bodyHeight);
    } else if (view.page == Page::Eula) {
        Button(view, "Installer_Back", 20, 100, Back);
        Button(view, "Installer_Next", 332, 100, Action);
        DrawPageContent(view, view.eula);
    } else if (view.page == Page::Directory) {
        Control(view, L"STATIC", Text(view.options.extract ? "Installer_ExtractDirectory" : "Installer_Directory"), 0, 20, 86, 520, 20, 0, view.emphasisFont);
        view.directory = Control(view, L"EDIT", view.options.root, WS_BORDER | WS_TABSTOP | ES_AUTOHSCROLL, 20, 110, 412, 30, Directory);
        SendMessageW(view.directory, EM_SETLIMITTEXT, 32767, 0);
        Control(view, L"BUTTON", Text("Installer_Browse"), WS_TABSTOP | BS_OWNERDRAW, 444, 109, 96, 32, BrowseDirectory);
        if (view.options.extract) Control(view, L"STATIC", Text("Installer_ExtractOnly"), 0, 20, 154, 520, TextHeight(view, Text("Installer_ExtractOnly"), view.metadataFont), 0, view.metadataFont, true);
        else {
            view.menu = Control(view, L"BUTTON", Text("Installer_StartMenu"), WS_TABSTOP | BS_AUTOCHECKBOX, 20, 152, 264, 24, StartMenu);
            SendMessageW(view.menu, BM_SETCHECK, view.options.menu ? BST_CHECKED : BST_UNCHECKED, 0);
            view.desktop = Control(view, L"BUTTON", Text("Installer_Desktop"), WS_TABSTOP | BS_AUTOCHECKBOX, 292, 152, 248, 24, Desktop);
            SendMessageW(view.desktop, BM_SETCHECK, view.options.desktop ? BST_CHECKED : BST_UNCHECKED, 0);
            if (StartupMode != StartupPolicy::Disabled) {
                view.startup = Control(view, L"BUTTON", StartupLabel(), WS_TABSTOP | BS_AUTOCHECKBOX, 20, 178, 520, 24, Startup);
                RefreshStartupChoice(view);
            }
            auto description = Text(MachineInstall ? "Installer_MachineDescription" : "Installer_Description");
            int descriptionTop = view.startup ? 214 : 188;
            Control(view, L"STATIC", description, 0, 20, descriptionTop, 520, TextHeight(view, description, view.metadataFont), 0, view.metadataFont, true);
        }
        Button(view, "Installer_Back", 20, 100, Back);
        Button(view, "Installer_Next", 332, 100, Action);
    } else if (view.page == Page::Components) {
        view.componentList = Control(view, WC_LISTVIEWW, L"", WS_BORDER | WS_TABSTOP | LVS_REPORT | LVS_NOCOLUMNHEADER,
            20, 82, 520, 150);
        ListView_SetExtendedListViewStyle(view.componentList, LVS_EX_CHECKBOXES | LVS_EX_FULLROWSELECT);
        LVCOLUMNW column{};
        column.mask = LVCF_WIDTH;
        column.cx = Scale(view, 490);
        SendMessageW(view.componentList, LVM_INSERTCOLUMNW, 0, reinterpret_cast<LPARAM>(&column));
        auto selected = SelectComponents(view.options.components, view.installed.components);
        for (size_t i = 0; i < Components.size(); ++i) {
            LVITEMW item{};
            item.mask = LVIF_TEXT;
            item.iItem = static_cast<int>(i);
            item.pszText = const_cast<wchar_t*>(Components[i].label);
            SendMessageW(view.componentList, LVM_INSERTITEMW, 0, reinterpret_cast<LPARAM>(&item));
            ListView_SetCheckState(view.componentList, item.iItem, ComponentSelected(selected, Components[i].id));
        }
        Button(view, "Installer_Back", 20, 100, Back);
        Button(view, "Installer_Next", 332, 100, Action);
    } else if (view.page == Page::Confirm) {
        if (upgradeConfirmation) RenderVersionComparison(view);
        if (measuredBodyHeight > bodyHeight) {
            auto summary = Control(view, L"EDIT", body, ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP, 20, contentTop, 520, bodyHeight);
            if (versionRestriction) SetPropW(summary, L"Setup.WarningText", reinterpret_cast<HANDLE>(1));
        } else RenderBlocks(view, blocks, contentTop);
        RenderConfirmationItems(view, items, contentTop + bodyHeight);
        HWND back = Button(view, "Installer_Back", 20, 100, Back);
        HWND action = Button(view, view.uninstall ? "Installer_Uninstall" : view.options.extract ? "Installer_BeginExtract" : view.options.update ? "Installer_BeginUpgrade" : "Installer_BeginInstall", 332, 100, Action);
        EnableWindow(back, !view.operation.Pending());
        EnableWindow(action, !view.operation.Pending() && !versionRestriction);
    } else if (view.page == Page::Custom) {
        Button(view, "Installer_Next", 332, 100, Action);
        DrawPageContent(view, view.custom);
    } else {
        if (statusHeight > messageHeight)
            Control(view, L"EDIT", statusMessage, ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP,
                20, 86, 520, messageHeight, Status, view.emphasisFont);
        else Control(view, L"STATIC", statusMessage, 0, 20, 86, 520, messageHeight, Status, view.emphasisFont);
        if (view.uninstall) {
            auto locations = UninstallLocationBlocks(view.options, true);
            int space = view.height - 64 - pathTop;
            if (BlocksHeight(view, locations) > space) {
                Control(view, L"EDIT", Overview(locations), ES_MULTILINE | ES_READONLY | ES_AUTOVSCROLL | WS_VSCROLL | WS_TABSTOP,
                    20, pathTop, 520, space);
            } else RenderBlocks(view, locations, pathTop);
        } else Control(view, L"STATIC", view.options.root, 0, 20, pathTop, 520, pathHeight, 0, view.metadataFont, true);
        if (view.page == Page::Result) {
            Button(view, "Installer_Next", 332, 100, Action);
        } else if (!view.uninstall && view.operation.phase == OperationPhase::Succeeded) {
            HWND path = Button(view, "Installer_OpenDirectory", view.options.extract ? 332 : 192, view.options.extract ? 100 : 116, OpenDirectory);
#ifdef SETUP_DEMO
            bool available = view.demoNavigation && view.demoScenes[view.demoIndex].variation != DemoVariation::Unavailable;
            EnableWindow(path, available);
#else
            EnableWindow(path, fs::is_directory(view.options.root));
#endif
            if (!view.options.extract) {
                HWND app = Button(view, "Installer_OpenApplication", 316, 116, OpenApplication);
#ifdef SETUP_DEMO
                EnableWindow(app, available);
#else
                EnableWindow(app, fs::is_regular_file(fs::path(view.options.root) / MainExecutable));
#endif
            }
        }
    }
    if (view.operation.Pending()) {
        view.status = Control(view, L"STATIC", Text(StatusKey(view)), SS_LEFT, 20, statusTop, 520, 24, Status, view.emphasisFont);
        view.progress = Control(view, PROGRESS_CLASSW, L"", PBS_SMOOTH | (view.animations ? PBS_MARQUEE : 0), 20, statusTop + (view.status ? 30 : 0), 520, 5);
        SendMessageW(view.progress, PBM_SETRANGE32, 0, 100);
        if (view.animations) SendMessageW(view.progress, PBM_SETMARQUEE, TRUE, 28);
        else SendMessageW(view.progress, PBM_SETPOS, 0, 0);
    }
    HWND cancel = Button(view, view.operation.Terminal() ? "Installer_Close" : "Installer_Cancel", 440, 100, Cancel);
    EnableWindow(cancel, !view.cancelAccepted || view.operation.Terminal());
    view.defaultButton = view.page == Page::Final ? Cancel : view.page == Page::Welcome && view.options.extract && !view.uninstall ? Extract : Action;
    HWND focus = GetDlgItem(view.host, view.defaultButton);
    if (!focus || !IsWindowEnabled(focus)) view.defaultButton = 0;
    if (!view.operation.Pending() && view.defaultButton) SetFocus(focus);
    InvalidateRect(view.host, nullptr, TRUE);
#ifndef SETUP_DEMO
    Log(L"Modern installer page=" + std::to_wstring(static_cast<int>(view.page)) + L" phase=" + std::to_wstring(static_cast<int>(view.operation.phase)));
#endif
}
static void DrawButton(View& view, const DRAWITEMSTRUCT& item) {
    bool enabled = (item.itemState & ODS_DISABLED) == 0;
    bool information = item.CtlID == Information;
    UINT primaryAction = view.page == Page::Locks ? RetryLocks :
        view.page == Page::Welcome && view.options.extract && !view.uninstall ? Extract : Action;
    bool primary = item.CtlID == primaryAction || item.CtlID == OpenApplication || (view.page == Page::Final && item.CtlID == Cancel) ||
        (information && view.page == Page::Information);
    COLORREF background = primary ? view.colors.accent : view.colors.surface;
    COLORREF foreground = primary ? view.colors.contrast ? GetSysColor(COLOR_HIGHLIGHTTEXT) : RGB(255, 255, 255) : view.colors.text;
    if (!enabled) { background = Blend(view.colors.background, view.colors.border, 28); foreground = view.colors.muted; }
    else if (item.itemState & ODS_SELECTED) background = Blend(background, view.colors.text, 12);
    else if (view.hot == item.hwndItem) background = Blend(background, primary ? RGB(255, 255, 255) : view.colors.accent, primary ? 9 : 5);
    FillRect(item.hDC, &item.rcItem, view.background);
    if (information) {
        auto color = [](COLORREF rgb) { return Gdiplus::Color(255, GetRValue(rgb), GetGValue(rgb), GetBValue(rgb)); };
        auto unit = static_cast<float>(view.dpi) / 96.0f;
        auto x = static_cast<float>(item.rcItem.left);
        auto y = static_cast<float>(item.rcItem.top);
        auto ink = view.colors.contrast ? view.colors.text : Blend(view.colors.text, view.colors.accent, 42);
        Gdiplus::Graphics graphics(item.hDC);
        graphics.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
        Gdiplus::Pen border(color(ink), 1.0f * unit);
        Gdiplus::RectF bounds(x + 8.25f * unit, y + 8.25f * unit, 15.5f * unit, 15.5f * unit);
        if (primary || view.hot == item.hwndItem || (item.itemState & ODS_SELECTED)) {
            int tint = (item.itemState & ODS_SELECTED) ? 24 : primary ? 16 : 9;
            Gdiplus::SolidBrush circle(color(Blend(view.colors.background, view.colors.accent, tint)));
            graphics.FillEllipse(&circle, bounds);
        }
        graphics.DrawEllipse(&border, bounds);
        Gdiplus::SolidBrush dot(color(ink));
        graphics.FillEllipse(&dot, x + 15.2f * unit, y + 11.9f * unit, 1.6f * unit, 1.6f * unit);
        Gdiplus::Pen stem(color(ink), 1.15f * unit);
        stem.SetStartCap(Gdiplus::LineCapRound);
        stem.SetEndCap(Gdiplus::LineCapRound);
        graphics.DrawLine(&stem, x + 16.0f * unit, y + 15.2f * unit, x + 16.0f * unit, y + 20.0f * unit);
        if (enabled && (item.itemState & ODS_FOCUS) && !(SendMessageW(item.hwndItem, WM_QUERYUISTATE, 0, 0) & UISF_HIDEFOCUS)) {
            Gdiplus::Pen focus(color(view.colors.accent), 1.0f * unit);
            graphics.DrawEllipse(&focus, x + 5.25f * unit, y + 5.25f * unit, 21.5f * unit, 21.5f * unit);
        }
        return;
    }
    HBRUSH fill = CreateSolidBrush(background);
    HPEN outline = CreatePen(PS_SOLID, Scale(view, 1), primary ? background : view.colors.border);
    HGDIOBJ oldBrush = SelectObject(item.hDC, fill), oldPen = SelectObject(item.hDC, outline);
    int radius = Scale(view, view.colors.contrast ? 0 : 8);
    RoundRect(item.hDC, item.rcItem.left, item.rcItem.top, item.rcItem.right, item.rcItem.bottom, radius, radius);
    SetBkMode(item.hDC, TRANSPARENT);
    SetTextColor(item.hDC, foreground);
    HGDIOBJ oldFont = SelectObject(item.hDC, primary ? view.emphasisFont : view.font);
    wchar_t text[512]{};
    GetWindowTextW(item.hwndItem, text, 512);
    RECT label = item.rcItem;
    DrawTextW(item.hDC, text, -1, &label, DT_CENTER | DT_VCENTER | DT_SINGLELINE | DT_HIDEPREFIX);
    if (enabled && (item.itemState & ODS_FOCUS)) { RECT focus = item.rcItem; InflateRect(&focus, -Scale(view, 4), -Scale(view, 4)); DrawFocusRect(item.hDC, &focus); }
    SelectObject(item.hDC, oldFont); SelectObject(item.hDC, oldBrush); SelectObject(item.hDC, oldPen);
    DeleteObject(fill); DeleteObject(outline);
}
static void Paint(View& view) {
    PAINTSTRUCT paint{};
    HDC output = BeginPaint(view.host, &paint);
    RECT client{}; GetClientRect(view.host, &client);
    HDC memory = CreateCompatibleDC(output);
    HBITMAP bitmap = CreateCompatibleBitmap(output, client.right, client.bottom);
    HGDIOBJ old = SelectObject(memory, bitmap);
    FillRect(memory, &client, view.background);
    if (view.icon && ShowHomeIcon && view.page != Page::Information)
        DrawIconEx(memory, Scale(view, 484), Scale(view, 16), view.icon, Scale(view, 56), Scale(view, 56), 0, nullptr, DI_NORMAL);
    if (IsVersionConfirmation(view)) {
        auto outline = CreatePen(PS_SOLID, Scale(view, 1), view.colors.border);
        auto previousPen = SelectObject(memory, outline);
        auto previousBrush = SelectObject(memory, view.surface);
        RoundRect(memory, Scale(view, 20), Scale(view, 74), Scale(view, 540), Scale(view, 144), Scale(view, 16), Scale(view, 16));
        SelectObject(memory, previousBrush);
        SelectObject(memory, previousPen);
        DeleteObject(outline);
    }
    BitBlt(output, 0, 0, client.right, client.bottom, memory, 0, 0, SRCCOPY);
    SelectObject(memory, old); DeleteObject(bitmap); DeleteDC(memory);
    EndPaint(view.host, &paint);
}
#ifdef SETUP_DEMO
static bool DemoIsUpdate(DemoMode mode) {
    return mode == DemoMode::Upgrade || mode == DemoMode::SameVersion || mode == DemoMode::Downgrade;
}
static void SetDemoLocks(View& view, DemoVariation variation) {
    view.demoLocks = {};
    if (variation != DemoVariation::NoPrograms && variation != DemoVariation::NoLocks)
        view.demoLocks.programs = {std::wstring(MainExecutable) + L" (PID 4242)"};
    if (variation != DemoVariation::NoFiles && variation != DemoVariation::NoLocks)
        view.demoLocks.files = {fs::path(view.options.root) / MainExecutable};
    view.demoLocks.canTerminate = variation == DemoVariation::Default || variation == DemoVariation::NoFiles;
    view.locks = &view.demoLocks;
}
static void SetDemoMode(View& view, DemoMode mode) {
    using Phase = OperationPhase;
    using Variation = DemoVariation;
    view.demoMode = mode;
    view.demoIndex = 0;
    auto& scenes = view.demoScenes;
    scenes = {{Page::Welcome, "Installer_DemoWelcome"}, {Page::Information, "Installer_InformationTitle"}};
    const bool uninstall = mode == DemoMode::Uninstall, extract = mode == DemoMode::Extract;
    if (!uninstall) {
        scenes.push_back({Page::Eula, "Installer_DemoEula", Phase::Ready, Variation::Unavailable});
        scenes.push_back({Page::Eula, "Installer_DemoEulaReady"});
        if (mode == DemoMode::Install || extract) {
            scenes.push_back({Page::Directory, "Installer_DemoDirectory"});
            if (!extract) {
                scenes.push_back({Page::Directory, "Installer_DemoAlternate", Phase::Ready, Variation::Alternate});
                if (StartupMode != StartupPolicy::Disabled)
                    scenes.push_back({Page::Directory, "Installer_DemoStartupUnavailable", Phase::Ready, Variation::Unavailable});
            }
        }
        if (!extract) {
            scenes.push_back({Page::Components, "Installer_Components"});
            if (!Components.empty()) {
                scenes.push_back({Page::Components, "Installer_DemoAllComponents", Phase::Ready, Variation::AllSelected});
                scenes.push_back({Page::Components, "Installer_DemoNoComponents", Phase::Ready, Variation::NoneSelected});
            }
        }
    }
    scenes.push_back({Page::Confirm, "Installer_Overview"});
    if (!extract)
        scenes.push_back({Page::Confirm, "Installer_DemoAlternate", Phase::Ready, Variation::Alternate});
    scenes.insert(scenes.end(), {
        {Page::Confirm, "Installer_DemoRunning", Phase::Running},
        {Page::Locks, "Installer_DemoLocks", Phase::Running},
        {Page::Locks, "Installer_DemoLocksRetryOnly", Phase::Running, Variation::Alternate},
        {Page::Locks, "Installer_NoLockedPrograms", Phase::Running, Variation::NoPrograms},
        {Page::Locks, "Installer_NoLockedFiles", Phase::Running, Variation::NoFiles},
        {Page::Locks, "Installer_DemoNoLocks", Phase::Running, Variation::NoLocks},
        {Page::Confirm, "Installer_DemoCancelling", Phase::Cancelling}
    });
    if (uninstall) {
        scenes.push_back({Page::Final, "Installer_DemoDataRetained", Phase::Succeeded, Variation::KeepData});
        scenes.push_back({Page::Final, "Installer_DemoDataRemoved", Phase::Succeeded, Variation::RemoveData});
    } else {
        scenes.insert(scenes.end(), {
            {Page::Result, "Installer_DemoResult", Phase::Succeeded},
            {Page::Custom, "Installer_DemoCustom", Phase::Succeeded, Variation::Unavailable},
            {Page::Custom, "Installer_DemoCustomReady", Phase::Succeeded},
            {Page::Final, "Installer_Complete", Phase::Succeeded},
            {Page::Final, "Installer_DemoOpenUnavailable", Phase::Succeeded, Variation::Unavailable}
        });
    }
    scenes.push_back({Page::Final, "Installer_FailedTitle", Phase::Failed});
    scenes.push_back({Page::Final, "Installer_DemoCancelled", Phase::Cancelled});
}
static void ApplyDemoScene(View& view) {
    const auto& scene = view.demoScenes[view.demoIndex];
    view.options = view.choices;
    view.uninstall = view.demoMode == DemoMode::Uninstall;
    view.options.extract = view.demoMode == DemoMode::Extract;
    view.options.update = DemoIsUpdate(view.demoMode);
    view.installed = {};
    if (view.options.update || view.uninstall) {
        view.installed.id = L"demo";
        view.installed.root = view.options.root;
        view.installed.version = Version;
        if (view.demoMode == DemoMode::Upgrade) view.installed.version = L"0.0.0";
        if (view.demoMode == DemoMode::Downgrade) view.installed.version = L"65535.65535.65535.65535";
    }
    view.page = scene.page;
    view.operation.phase = scene.phase;
    view.cancelAccepted = scene.phase == OperationPhase::Cancelling;
    view.failureReason = scene.phase == OperationPhase::Failed ? BuiltInText("Installer_DemoFailureDetail") : std::wstring{};
    if (scene.variation == DemoVariation::Alternate && scene.page != Page::Locks) {
        view.options.desktop = !view.options.desktop;
        view.options.menu = !view.options.menu;
        view.options.keepData = !view.options.keepData;
        view.options.startup = !StartupSelected(view);
        const auto& action = view.uninstall ? PostUninstall : PostInstall;
        view.options.postAction = !PostActionEnabled(action, {});
    }
    if (scene.variation == DemoVariation::KeepData) view.options.keepData = true;
    if (scene.variation == DemoVariation::RemoveData) view.options.keepData = false;
    if (scene.variation == DemoVariation::NoneSelected) view.options.components = L"none";
    if (scene.variation == DemoVariation::AllSelected) {
        std::wstring selected;
        for (const auto& component : Components) {
            if (!selected.empty()) selected += L',';
            selected += component.id;
        }
        view.options.components = std::move(selected);
    }
    if (scene.page == Page::Locks) SetDemoLocks(view, scene.variation);
    else view.locks = nullptr;
}
static void UpdateDemoPosition(const View& view) {
    const auto controls = view.demoControls;
    const auto& scene = view.demoScenes[view.demoIndex];
    auto position = std::to_wstring(view.demoIndex + 1) + L"/" + std::to_wstring(view.demoScenes.size()) +
        L"  \u00b7  " + BuiltInText(scene.label);
    if (!view.demoNavigation) position = BuiltInText("Installer_DemoInteractive");
    SetDlgItemTextW(controls, DemoPosition, position.c_str());
    EnableWindow(GetDlgItem(controls, DemoPrevious), view.demoNavigation && view.demoIndex > 0);
    EnableWindow(GetDlgItem(controls, DemoNext), view.demoNavigation && view.demoIndex + 1 < view.demoScenes.size());
}
static void RenderDemoScene(View& view) {
    const auto previousFocus = GetFocus();
    ApplyDemoScene(view);
    Render(view);
    UpdateDemoPosition(view);
    const auto controls = view.demoControls;
    if (IsChild(controls, previousFocus)) {
        SetFocus(IsWindowEnabled(previousFocus) ? previousFocus : GetDlgItem(controls, DemoModeChoice));
    }
}
static void StopDemoTimer(View& view) {
    if (view.demoTimer) KillTimer(view.host, std::exchange(view.demoTimer, 0));
}
static void ResetDemo(View& view, DemoMode mode) {
    StopDemoTimer(view);
    ++view.demoTimerSequence;
    view.demoPendingLocks = false;
    view.choices = view.demoDefaults;
    SetDemoMode(view, mode);
    RenderDemoScene(view);
}
static void StartDemoTimer(View& view, UINT delay) {
    StopDemoTimer(view);
    view.demoTimer = SetTimer(view.host, ++view.demoTimerSequence, delay, nullptr);
    Check(view.demoTimer != 0, "StartDemoTimer");
}
static void AdvanceDemoOperation(View& view) {
    StopDemoTimer(view);
    if (std::exchange(view.demoPendingLocks, false)) {
        SetDemoLocks(view, DemoVariation::Default);
        view.page = Page::Locks;
    } else {
        view.operation.Finish(view.cancelAccepted, true);
        view.page = !view.cancelAccepted && HasCustomResultPage(view) ? Page::Result : Page::Final;
    }
    Render(view);
}
static void Begin(View& view) {
    view.operation.Begin();
    view.demoPendingLocks = view.uninstall || view.options.update;
    StartDemoTimer(view, 750);
    Render(view);
}
static void FinishLockPage(View& view, LockDecision choice) {
    view.locks = nullptr;
    view.page = Page::Confirm;
    if (choice == LockDecision::Cancel) {
        view.cancelAccepted = true;
        view.operation.Cancel();
    }
    StartDemoTimer(view, choice == LockDecision::Cancel ? 300 : 750);
    Render(view);
}
static void CancelOperation(View& view) {
    if (view.page == Page::Locks) { FinishLockPage(view, LockDecision::Cancel); return; }
    if (view.cancelAccepted && view.operation.Pending()) return;
    auto confirmation = Text("Installer_CancelConfirm");
    if (view.page != Page::Welcome && !view.operation.Terminal() && !confirmation.empty()) {
        StopDemoTimer(view);
        auto sequence = view.demoTimerSequence;
        auto choice = MessageBoxW(view.host, confirmation.c_str(), Product, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2);
        if (sequence != view.demoTimerSequence) return;
        if (choice != IDYES) {
            if (view.operation.Pending()) StartDemoTimer(view, 750);
            return;
        }
    }
    if (!view.operation.Pending()) { ResetDemo(view, view.demoMode); return; }
    view.demoPendingLocks = false;
    view.cancelAccepted = true;
    view.operation.Cancel();
    StartDemoTimer(view, 300);
    Render(view);
}
static void LayoutDemoControls(View& view) {
    auto window = view.demoControls;
    const auto dpi = static_cast<int>(GetDpiForWindow(window));
    const auto scale = [dpi](int value) { return MulDiv(value, dpi, 96); };
    auto font = CreateFontW(-scale(14), 0, 0, 0, FW_NORMAL, FALSE, FALSE, FALSE, DEFAULT_CHARSET,
        0, 0, CLEARTYPE_QUALITY, 0, L"Segoe UI");
    auto place = [&](int id, int x, int y, int width, int height) {
        auto control = GetDlgItem(window, id);
        MoveWindow(control, scale(x), scale(y), scale(width), scale(height), TRUE);
        SendMessageW(control, WM_SETFONT, reinterpret_cast<WPARAM>(font), TRUE);
    };
    place(DemoModeChoice, 10, 8, 328, 180);
    place(DemoPrevious, 10, 38, 75, 26);
    place(DemoNext, 263, 38, 75, 26);
    place(DemoPosition, 90, 38, 168, 26);
    place(DemoNavigationToggle, 10, 69, 328, 24);
    if (view.demoFont) DeleteObject(view.demoFont);
    view.demoFont = font;
}
static LRESULT CALLBACK DemoControlsProcedure(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_NCCREATE) {
        auto view = static_cast<View*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        view->demoControls = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(view));
    }
    auto view = reinterpret_cast<View*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (!view) return DefWindowProcW(window, message, wParam, lParam);
    try {
        switch (message) {
            case WM_CREATE: {
                auto add = [&](const wchar_t* type, const wchar_t* label, DWORD style, int id) {
                    auto control = CreateWindowExW(0, type, label, WS_CHILD | WS_VISIBLE | style,
                        0, 0, 0, 0, window, reinterpret_cast<HMENU>(static_cast<INT_PTR>(id)), GetModuleHandleW(nullptr), nullptr);
                    Check(control != nullptr, "CreateDemoControl");
                    return control;
                };
                auto modes = add(L"COMBOBOX", L"", CBS_DROPDOWNLIST | WS_TABSTOP | WS_VSCROLL, DemoModeChoice);
                for (const auto* key : DemoModeLabels) {
                    auto label = BuiltInText(key);
                    SendMessageW(modes, CB_ADDSTRING, 0, reinterpret_cast<LPARAM>(label.c_str()));
                }
                SendMessageW(modes, CB_SETCURSEL, static_cast<WPARAM>(view->demoMode), 0);
                add(L"BUTTON", BuiltInText("Installer_DemoPrevious").c_str(), WS_TABSTOP, DemoPrevious);
                add(L"BUTTON", BuiltInText("Installer_DemoNext").c_str(), WS_TABSTOP, DemoNext);
                add(L"STATIC", L"", SS_CENTER | SS_CENTERIMAGE | SS_ENDELLIPSIS | SS_NOPREFIX, DemoPosition);
                auto navigation = add(L"BUTTON", BuiltInText("Installer_DemoForceNavigation").c_str(), WS_TABSTOP | BS_AUTOCHECKBOX, DemoNavigationToggle);
                SendMessageW(navigation, BM_SETCHECK, view->demoNavigation ? BST_CHECKED : BST_UNCHECKED, 0);
                LayoutDemoControls(*view);
                UpdateDemoPosition(*view);
                return 0;
            }
            case WM_COMMAND:
                if (LOWORD(wParam) == DemoModeChoice && HIWORD(wParam) == CBN_SELCHANGE) {
                    auto selection = SendDlgItemMessageW(window, DemoModeChoice, CB_GETCURSEL, 0, 0);
                    if (selection >= 0 && selection < static_cast<LRESULT>(DemoModeLabels.size())) {
                        ResetDemo(*view, static_cast<DemoMode>(selection));
                    }
                } else if (HIWORD(wParam) == BN_CLICKED) {
                    if (LOWORD(wParam) == DemoNavigationToggle) {
                        const bool enabled = SendDlgItemMessageW(window, DemoNavigationToggle, BM_GETCHECK, 0, 0) == BST_CHECKED;
                        if (view->demoNavigation != enabled) {
                            view->demoNavigation = enabled;
                            ResetDemo(*view, view->demoMode);
                        }
                    } else if (view->demoNavigation && LOWORD(wParam) == DemoPrevious && view->demoIndex > 0) {
                        --view->demoIndex;
                        RenderDemoScene(*view);
                    } else if (view->demoNavigation && LOWORD(wParam) == DemoNext && view->demoIndex + 1 < view->demoScenes.size()) {
                        ++view->demoIndex;
                        RenderDemoScene(*view);
                    }
                }
                return 0;
            case WM_DPICHANGED: {
                auto position = reinterpret_cast<RECT*>(lParam);
                SetWindowPos(window, nullptr, position->left, position->top, position->right - position->left,
                    position->bottom - position->top, SWP_NOZORDER | SWP_NOACTIVATE);
                LayoutDemoControls(*view);
                return 0;
            }
            case WM_CLOSE: return 0;
            case WM_DESTROY:
                if (view->demoFont) DeleteObject(view->demoFont);
                view->demoFont = nullptr;
                view->demoControls = nullptr;
                return 0;
        }
    } catch (const std::exception& error) {
        MessageBoxW(window, Wide(error.what()).c_str(), Product, MB_OK | MB_ICONERROR);
        if (message == WM_CREATE) return -1;
    }
    return DefWindowProcW(window, message, wParam, lParam);
}
static void OpenDemoControls(View& view) {
    const auto instance = GetModuleHandleW(nullptr);
    auto className = std::wstring(WindowClass) + L".DemoControls";
    WNDCLASSW registration{};
    registration.lpfnWndProc = DemoControlsProcedure;
    registration.hInstance = instance;
    registration.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    registration.hbrBackground = GetSysColorBrush(COLOR_BTNFACE);
    registration.lpszClassName = className.c_str();
    Check(RegisterClassW(&registration) != 0, "RegisterDemoControls");
    constexpr DWORD style = WS_POPUP | WS_CAPTION | WS_CLIPCHILDREN;
    constexpr DWORD exStyle = WS_EX_TOOLWINDOW | WS_EX_CONTROLPARENT;
    RECT bounds{0, 0, Scale(view, 348), Scale(view, 101)};
    AdjustWindowRectExForDpi(&bounds, style, FALSE, exStyle, static_cast<UINT>(view.dpi));
    POINT origin{Scale(view, 8), Scale(view, 8)};
    ClientToScreen(view.host, &origin);
    auto controls = CreateWindowExW(exStyle, className.c_str(), BuiltInText("Installer_DemoNavigation").c_str(), style,
        origin.x, origin.y, bounds.right - bounds.left, bounds.bottom - bounds.top, view.host, nullptr, instance, &view);
    Check(controls != nullptr, "CreateDemoControls");
    ShowWindow(controls, SW_SHOWNOACTIVATE);
}
#else
static void Begin(View& view) {
    view.options.cancellation = std::make_shared<std::atomic_bool>(false);
    auto folder = TemporaryDirectory() / L"setup";
    fs::create_directories(folder);
    view.options.cancelFile = (folder / (L"cancel-" + Guid())).wstring();
    view.options.onLocks = [window = view.host](const LockReport& report) {
        LockRequest request{report, {}};
        auto decision = request.decision.get_future();
        if (!PostMessageW(window, RequestLockPage, 0, reinterpret_cast<LPARAM>(&request))) return LockDecision::Cancel;
        return decision.get();
    };
    view.operation.Begin();
    Render(view);
    std::thread([window = view.host, execute = view.execute, options = view.options] {
        auto result = std::make_unique<Result>();
        HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        try { Check(SUCCEEDED(initialized), "CoInitializeEx"); ConfigureLog(options); execute(options); }
        catch (const std::exception& error) {
            auto failure = Wide(error.what());
            result->failed = true;
            const auto operationError = dynamic_cast<const OperationError*>(&error);
            result->cancelled = failure == L"INSTALL_CANCELLED" || (operationError && operationError->code == ERROR_CANCELLED);
            result->reason = failure;
            Log(failure.empty() ? L"INSTALL_OPERATION_FAILED" : failure);
        }
        catch (...) { result->failed = true; Log(L"UNEXPECTED_OPERATION_FAILURE"); }
        if (SUCCEEDED(initialized)) CoUninitialize();
        if (PostMessageW(window, WM_APP + 1, 0, reinterpret_cast<LPARAM>(result.get()))) result.release();
    }).detach();
}
static void FinishLockPage(View& view, LockDecision choice) {
    view.locks = nullptr;
    if (auto request = std::exchange(view.lockRequest, nullptr)) {
        if (choice == LockDecision::Cancel) {
            view.cancelAccepted = true;
            view.operation.Cancel();
        }
        view.page = Page::Confirm;
        request->decision.set_value(choice);
        Render(view);
    } else {
        view.lockDecision = choice;
        DestroyWindow(view.host);
    }
}
static void CancelOperation(View& view) {
    if (view.page == Page::Locks) { FinishLockPage(view, LockDecision::Cancel); return; }
    if (view.cancelAccepted && view.operation.Pending()) return;
    auto confirmation = Text("Installer_CancelConfirm");
    if (view.page != Page::Welcome && view.page != Page::Information && !view.operation.Terminal() && !confirmation.empty() &&
        MessageBoxW(view.host, confirmation.c_str(), Product, MB_YESNO | MB_ICONQUESTION | MB_DEFBUTTON2) != IDYES) return;
    if (!view.operation.Pending()) { DestroyWindow(view.host); return; }
    view.cancelAccepted = true;
    view.operation.Cancel();
    view.options.cancellation->store(true);
    Handle signal(CreateFileW(view.options.cancelFile.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_TEMPORARY, nullptr));
    Render(view);
}
#endif
static LRESULT CALLBACK Dispatch(HWND window, UINT message, WPARAM wParam, LPARAM lParam) {
    auto view = reinterpret_cast<View*>(GetWindowLongPtrW(window, GWLP_USERDATA));
    if (message == WM_NCCREATE) {
        view = static_cast<View*>(reinterpret_cast<CREATESTRUCTW*>(lParam)->lpCreateParams);
        view->host = window;
        SetWindowLongPtrW(window, GWLP_USERDATA, reinterpret_cast<LONG_PTR>(view));
    }
    if (!view) return DefWindowProcW(window, message, wParam, lParam);
    try {
        switch (message) {
            case WM_CREATE: Appearance(*view); Render(*view); return 0;
            case WM_ERASEBKGND: return 1;
            case WM_PAINT: Paint(*view); return 0;
            case WM_DRAWITEM: DrawButton(*view, *reinterpret_cast<DRAWITEMSTRUCT*>(lParam)); return TRUE;
            case WM_MOUSEWHEEL:
                if (view->informationPane) return SendMessageW(view->informationPane, message, wParam, lParam);
                break;
            case WM_CTLCOLORSTATIC: case WM_CTLCOLOREDIT: {
                HDC context = reinterpret_cast<HDC>(wParam);
                HWND control = reinterpret_cast<HWND>(lParam);
                bool surface = message == WM_CTLCOLOREDIT || GetPropW(control, L"Setup.Surface");
                SetBkMode(context, TRANSPARENT);
                COLORREF foreground = view->colors.text;
                if ((GetDlgCtrlID(control) == Status && view->operation.phase == OperationPhase::Failed) ||
                    GetPropW(control, L"Setup.WarningText")) foreground = view->colors.error;
                else if (!view->colors.contrast) {
                    if (GetPropW(control, L"Setup.AccentText")) foreground = view->colors.accent;
                    else if (GetPropW(control, L"Setup.SecondaryText")) foreground = view->colors.muted;
                }
                SetTextColor(context, foreground);
                SetBkColor(context, surface ? view->colors.surface : view->colors.background);
                return reinterpret_cast<LRESULT>(surface ? view->surface : view->background);
            }
            case DM_GETDEFID: return view->defaultButton ? MAKELRESULT(view->defaultButton, DC_HASDEFID) : 0;
            case DM_SETDEFID: view->defaultButton = static_cast<int>(wParam); return TRUE;
            case WM_COMMAND: {
#ifdef SETUP_DEMO
                if (view->demoNavigation) return 0;
#endif
                int id = LOWORD(wParam);
                if ((id == Information && view->page == Page::Welcome) ||
                    (view->page == Page::Information && (id == Information || id == Cancel))) {
                    view->page = view->page == Page::Welcome ? Page::Information : Page::Welcome;
                    Render(*view);
                    if (view->page == Page::Welcome) SetFocus(GetDlgItem(window, Information));
                    return 0;
                }
                if (view->page == Page::Information) return 0;
                if (view->page == Page::Locks) {
                    if (id == Cancel) FinishLockPage(*view, LockDecision::Cancel);
                    else if (id == RetryLocks) FinishLockPage(*view, LockDecision::Retry);
                    else if (id == TerminateLocks && view->locks->canTerminate) FinishLockPage(*view, LockDecision::Terminate);
                    return 0;
                }
                if (id == Cancel) { CancelOperation(*view); return 0; }
                if (view->operation.Pending()) return 0;
                if (view->page == Page::Directory && id == Directory && HIWORD(wParam) == EN_CHANGE && view->startup) {
                    SavePath(*view, false);
                    RefreshStartupChoice(*view);
                    return 0;
                }
                if (view->page == Page::Directory && id == Directory && HIWORD(wParam) == EN_KILLFOCUS) {
                    try { SavePath(*view, true); }
                    catch (const std::exception& error) {
#ifdef SETUP_DEMO
                        static_cast<void>(error);
#else
                        Log(Wide(error.what()));
#endif
                    }
                    return 0;
                }
                if (id == Back && IsWindowEnabled(GetDlgItem(window, Back))) {
                    if (view->page == Page::Directory) SavePath(*view, false);
                    if (view->page == Page::Confirm && !view->uninstall && ComponentDetails(*view) == Page::Components)
                        view->page = Page::Components;
                    else if ((view->page == Page::Confirm || view->page == Page::Components) && !view->uninstall && !view->options.update)
                        view->page = Page::Directory;
                    else if (view->page != Page::Eula && !view->uninstall && view->eula) view->page = Page::Eula;
                    else view->page = Page::Welcome;
                    Render(*view);
                    return 0;
                }
                if (id == BrowseDirectory) { Browse(*view); return 0; }
                if (id == KeepData && HIWORD(wParam) == BN_CLICKED) { view->options.keepData = SendMessageW(reinterpret_cast<HWND>(lParam), BM_GETCHECK, 0, 0) == BST_CHECKED; return 0; }
                if (id == PostAction && HIWORD(wParam) == BN_CLICKED && IsWindowEnabled(reinterpret_cast<HWND>(lParam))) {
                    view->options.postAction = SendMessageW(reinterpret_cast<HWND>(lParam), BM_GETCHECK, 0, 0) == BST_CHECKED;
                    view->choices.postAction = view->options.postAction;
                    return 0;
                }
                if (id == Startup && HIWORD(wParam) == BN_CLICKED && view->startup && StartupMode != StartupPolicy::Required) {
                    view->options.startup = SendMessageW(view->startup, BM_GETCHECK, 0, 0) == BST_CHECKED;
                    view->choices.startup = view->options.startup;
                    return 0;
                }
#ifndef SETUP_DEMO
                if (id == OpenDirectory) { ShellExecuteW(window, L"open", view->options.root.c_str(), nullptr, nullptr, SW_SHOWNORMAL); DestroyWindow(window); return 0; }
                if (id == OpenApplication) { auto path = fs::path(view->options.root) / MainExecutable; ShellExecuteW(window, L"open", path.c_str(), nullptr, view->options.root.c_str(), SW_SHOWNORMAL); DestroyWindow(window); return 0; }
#endif
                if (id != Action && !(AllowExtract && !view->uninstall && id == Extract)) return 0;
                if (!IsWindowEnabled(GetDlgItem(window, id))) return 0;
                if (view->page == Page::Welcome) {
                    if (view->uninstall) view->page = Page::Confirm;
                    else {
                        view->options = view->choices;
#ifdef SETUP_DEMO
                        view->options.extract = id == Extract;
                        view->options.update = !view->options.extract && DemoIsUpdate(view->demoMode);
#else
                        if (id == Extract) { view->options.extract = true; view->options.update = false; }
                        else view->installed = SelectInstallation(view->options);
#endif
                        view->page = view->eula ? Page::Eula : InstallDetails(*view);
                    }
                    Render(*view);
                }
                else if (view->page == Page::Eula || view->page == Page::Custom) {
#ifndef SETUP_DEMO
                    const auto& page = view->page == Page::Eula ? *view->eula : *view->custom;
                    UpdatePageNavigation(*view, page);
                    auto context = PageContext(*view);
                    if (!IsWindowEnabled(context.nextButton)) return 0;
                    if (page.onContinue) page.onContinue(context);
#endif
                    view->page = view->page == Page::Eula ? InstallDetails(*view) : Page::Final;
                    Render(*view);
                }
                else if (view->page == Page::Directory) { SavePath(*view, true); view->page = ComponentDetails(*view); Render(*view); }
                else if (view->page == Page::Components) {
                    std::wstring selected;
                    for (size_t i = 0; i < Components.size(); ++i) {
                        if (!ListView_GetCheckState(view->componentList, static_cast<int>(i))) continue;
                        if (!selected.empty()) selected += L",";
                        selected += Components[i].id;
                    }
                    view->options.components = selected.empty() ? L"none" : selected;
                    view->page = Page::Confirm;
                    Render(*view);
                }
                else if (view->page == Page::Confirm) Begin(*view);
                else if (view->page == Page::Result) { view->page = Page::Custom; Render(*view); }
                return 0;
            }
#ifdef SETUP_DEMO
            case WM_TIMER:
                if (view->demoTimer && wParam == view->demoTimer) AdvanceDemoOperation(*view);
                return 0;
#else
            case WM_APP + 1: {
                std::unique_ptr<Result> result(reinterpret_cast<Result*>(lParam));
                if (!view->operation.Pending()) return 0;
                view->operation.Finish(result->cancelled, !result->failed);
                DeleteFileW(view->options.cancelFile.c_str());
                if (view->operation.phase == OperationPhase::Cancelled) { DestroyWindow(window); return 0; }
                view->result = view->operation.phase == OperationPhase::Succeeded ? 0 : 1;
                view->failureReason = std::move(result->reason);
                bool showCustom = view->result == 0 && HasCustomResultPage(*view);
                view->page = showCustom ? Page::Result : Page::Final;
                Render(*view);
                return 0;
            }
            case RefreshInstallerNavigation:
                if (view->pageContent && reinterpret_cast<HWND>(wParam) == view->pageContent) {
                    const auto& page = view->page == Page::Eula ? *view->eula : *view->custom;
                    UpdatePageNavigation(*view, page);
                }
                return 0;
            case RequestLockPage: {
                auto request = reinterpret_cast<LockRequest*>(lParam);
                if (!view->operation.Pending() || view->cancelAccepted) {
                    request->decision.set_value(LockDecision::Cancel);
                    return 0;
                }
                view->lockRequest = request;
                view->locks = &request->report;
                view->page = Page::Locks;
                try { Render(*view); }
                catch (...) { FinishLockPage(*view, LockDecision::Cancel); throw; }
                return 0;
            }
#endif
            case WM_SETTINGCHANGE: case WM_THEMECHANGED:
#ifdef SETUP_DEMO
                if (!view->demoNavigation && view->page == Page::Directory) SavePath(*view, false);
#else
                if (view->page == Page::Directory) SavePath(*view, false);
#endif
                Appearance(*view); Render(*view); return 0;
            case WM_DPICHANGED: {
#ifdef SETUP_DEMO
                if (!view->demoNavigation && view->page == Page::Directory) SavePath(*view, false);
#else
                if (view->page == Page::Directory) SavePath(*view, false);
#endif
                ClearControls(*view);
                view->dpi = HIWORD(wParam);
                Fonts(*view);
                auto position = reinterpret_cast<RECT*>(lParam);
                SetWindowPos(window, nullptr, position->left, position->top, position->right - position->left, position->bottom - position->top, SWP_NOZORDER | SWP_NOACTIVATE);
                Render(*view);
                return 0;
            }
#ifdef SETUP_DEMO
            case WM_CLOSE: StopDemoTimer(*view); DestroyWindow(window); return 0;
#else
            case WM_CLOSE: CancelOperation(*view); return 0;
#endif
            case WM_DESTROY: PostQuitMessage(0); return 0;
        }
    } catch (const std::exception& error) {
#ifdef SETUP_DEMO
        MessageBoxW(window, Wide(error.what()).c_str(), Product, MB_OK | MB_ICONERROR);
        if (message == WM_CREATE) return -1;
#else
        Log(Wide(error.what()));
        auto failure = Text(view->page == Page::Directory ? "Installer_InvalidDirectory" : "Installer_Failed");
        if (!failure.empty()) MessageBoxW(window, failure.c_str(), Product, MB_OK | MB_ICONERROR);
#endif
    }
    return DefWindowProcW(window, message, wParam, lParam);
}
static void RunWindow(View& view) {
    struct GraphicsSession {
        ULONG_PTR token = 0;
        GraphicsSession() {
            Gdiplus::GdiplusStartupInput input;
            Check(Gdiplus::GdiplusStartup(&token, &input, nullptr) == Gdiplus::Ok, "StartInstallerGraphics");
        }
        ~GraphicsSession() { Gdiplus::GdiplusShutdown(token); }
    } graphics;
    INITCOMMONCONTROLSEX controls{ sizeof(controls), ICC_STANDARD_CLASSES | ICC_PROGRESS_CLASS | ICC_LISTVIEW_CLASSES | ICC_LINK_CLASS };
    Check(InitCommonControlsEx(&controls) != 0, "InitCommonControlsEx");
    view.dpi = static_cast<int>(GetDpiForSystem());
    Fonts(view);
    WNDCLASSEXW registration{ sizeof(registration) };
    registration.lpfnWndProc = Dispatch; registration.hInstance = GetModuleHandleW(nullptr);
    registration.hIcon = LoadIconW(registration.hInstance, MAKEINTRESOURCEW(100));
    if (!registration.hIcon) registration.hIcon = LoadIconW(nullptr, IDI_APPLICATION);
    registration.hCursor = LoadCursorW(nullptr, IDC_ARROW);
    registration.lpszClassName = WindowClass;
    Check(RegisterClassExW(&registration) != 0 || GetLastError() == ERROR_CLASS_ALREADY_EXISTS, "RegisterWindowClass");
    RECT rectangle{0, 0, Scale(view, 560), Scale(view, view.height)};
    DWORD style = WS_CAPTION | WS_SYSMENU | WS_MINIMIZEBOX | WS_CLIPCHILDREN;
    AdjustWindowRectExForDpi(&rectangle, style, FALSE, WS_EX_CONTROLPARENT, view.dpi);
    int width = rectangle.right - rectangle.left, height = rectangle.bottom - rectangle.top;
    auto caption = Text(view.uninstall ? "Installer_UninstallWindowTitle" : "Installer_WindowTitle");
    HWND window = CreateWindowExW(WS_EX_CONTROLPARENT, registration.lpszClassName, caption.c_str(), style, (GetSystemMetrics(SM_CXSCREEN) - width) / 2, (GetSystemMetrics(SM_CYSCREEN) - height) / 2, width, height, nullptr, nullptr, registration.hInstance, &view);
    Check(window != nullptr, "CreateInstallerWindow");
    ShowWindow(window, SW_SHOW);
#ifdef SETUP_DEMO
    OpenDemoControls(view);
#endif
    MSG message{};
    while (GetMessageW(&message, nullptr, 0, 0) > 0) {
#ifdef SETUP_DEMO
        const auto dialog = IsChild(view.demoControls, message.hwnd) || message.hwnd == view.demoControls ? view.demoControls : window;
#else
        const auto dialog = window;
#endif
        if (!IsDialogMessageW(dialog, &message)) { TranslateMessage(&message); DispatchMessageW(&message); }
    }
    ClearControls(view);
    for (HFONT font : {view.font, view.titleFont, view.metadataFont, view.emphasisFont}) if (font) DeleteObject(font);
    if (view.icon) DestroyIcon(view.icon);
    DeleteObject(view.background); DeleteObject(view.surface);
}
#ifdef SETUP_DEMO
int DemoWindow(const InstallerPage* eula, const InstallerPage* custom, InstallerHomeDraw drawHome) {
    View view;
    view.eula = eula;
    view.custom = custom;
    view.drawHome = drawHome;
    view.demoDefaults.root = DefaultInstallDirectory();
    view.demoDefaults.owner = Sid();
    view.demoDefaults.dataTargets = std::make_shared<const std::vector<DataTarget>>(UninstallDataTargets(view.demoDefaults));
    view.choices = view.demoDefaults;
    SetDemoMode(view, DemoMode::Install);
    ApplyDemoScene(view);
    RunWindow(view);
    return 0;
}
#else
LockDecision ShowLockPage(const LockReport& report, bool uninstall) {
    View view;
    view.uninstall = uninstall;
    view.page = Page::Locks;
    view.locks = &report;
    RunWindow(view);
    return view.lockDecision;
}
int Window(Options options, const std::function<void(const Options&)>& execute, bool uninstall,
    const InstallerPage* eula, const InstallerPage* custom, InstallerHomeDraw drawHome) {
    View view;
    view.options = options; view.choices = options; view.choices.update = false; view.execute = execute; view.uninstall = uninstall;
    view.eula = eula;
    view.custom = custom;
    view.drawHome = drawHome;
    RunWindow(view);
    return view.result;
}
#endif
}
