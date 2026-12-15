#pragma once
#include <windows.h>

namespace setup {
struct InstallerHomeContext {
    HWND content;
    HFONT font;
    int dpi;
};

using InstallerHomeDraw = void (*)(const InstallerHomeContext&);

void DrawHomePage(const InstallerHomeContext&);

struct InstallerPageContext {
    HWND content;
    HWND nextButton;
    HFONT font;
    int dpi;
    // Borrowed for the duration of the callback.
    const wchar_t* installDirectory;

    void RefreshNavigation() const;
};

struct InstallerPage {
    void (*draw)(const InstallerPageContext&);
    bool (*canContinue)(const InstallerPageContext&);
    void (*onContinue)(const InstallerPageContext&);
    // A missing or blank title uses the localized page default.
    const wchar_t* (*title)();

    constexpr InstallerPage(void (*drawPage)(const InstallerPageContext&), bool (*allowNext)(const InstallerPageContext&),
        void (*continuePage)(const InstallerPageContext&) = nullptr, const wchar_t* (*pageTitle)() = nullptr)
        : draw(drawPage), canContinue(allowNext), onContinue(continuePage), title(pageTitle) {}
};

extern const InstallerPage EulaPage;
extern const InstallerPage CustomPage;
}
