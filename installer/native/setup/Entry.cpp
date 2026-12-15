#include "../setup.core/Installation.h"
#include <shellapi.h>
#include <iostream>

#ifndef SETUP_UNINSTALL
namespace {
#ifdef SETUP_HOME_PAGE
constexpr setup::InstallerHomeDraw Home = setup::DrawHomePage;
#else
constexpr setup::InstallerHomeDraw Home = nullptr;
#endif
#ifdef SETUP_EULA_PAGE
constexpr const setup::InstallerPage* Eula = &setup::EulaPage;
#else
constexpr const setup::InstallerPage* Eula = nullptr;
#endif
#ifdef SETUP_CUSTOM_PAGE
constexpr const setup::InstallerPage* Custom = &setup::CustomPage;
#else
constexpr const setup::InstallerPage* Custom = nullptr;
#endif
}
#endif

#ifdef SETUP_DEMO
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int result = 1;
    try {
        setup::Check(SUCCEEDED(initialized), "CoInitializeEx");
        result = setup::DemoWindow(Eula, Custom, Home);
    } catch (const std::exception& error) {
        MessageBoxW(nullptr, setup::Wide(error.what()).c_str(), setup::Product, MB_OK | MB_ICONERROR);
    }
    if (SUCCEEDED(initialized)) CoUninitialize();
    return result;
}
#else
int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    bool quiet = false;
    try {
        setup::Check(SUCCEEDED(initialized), "CoInitializeEx");
#ifdef SETUP_UNINSTALL
        auto options = setup::Parse(false, quiet);
        if (setup::PostUninstall.mode != setup::PostActionPolicy::Disabled) {
            options.afterUninstall = [](const std::wstring& root, std::optional<bool> choice) {
                if (setup::PostActionEnabled(setup::PostUninstall, choice))
                    setup::StartPostAction(setup::PostUninstall, root, L"post-uninstall");
            };
        }
        if (!quiet || options.interactiveLocks)
            options.onLocks = [](const setup::LockReport& report) { return setup::ShowLockPage(report, true); };
#else
        auto options = setup::Parse(true, quiet);
        options.checkPrerequisites = true;
        if (!quiet || options.interactiveLocks)
            options.onLocks = [](const setup::LockReport& report) { return setup::ShowLockPage(report, false); };
#endif
        setup::ConfigureLog(options);
        setup::Log(std::wstring(L"EricSoftInstaller version=") + setup::InstallerEngineVersion);
        if (options.extract && !setup::AllowExtract)
            throw std::runtime_error(setup::Utf8(setup::Text("Installer_ExtractDisabled")));
        if (options.help) {
            AttachConsole(ATTACH_PARENT_PROCESS);
#ifdef SETUP_UNINSTALL
            std::cout << setup::Utf8(setup::Text("Installer_UninstallHelp")) << std::endl;
#else
            auto help = setup::Text("Installer_Help");
            if (setup::AllowExtract) {
                auto extractHelp = setup::Text("Installer_ExtractHelp");
                if (!help.empty() && !extractHelp.empty()) help += L"\n";
                help += extractHelp;
            }
            if (setup::StartupMode != setup::StartupPolicy::Disabled) {
                auto startupHelp = setup::Text(setup::StartupMode == setup::StartupPolicy::Required ?
                    "Installer_StartupRequiredHelp" : "Installer_StartupHelp");
                if (!help.empty() && !startupHelp.empty()) help += L"\n";
                help += startupHelp;
            }
            auto advancedHelp = setup::Text("Installer_AdvancedHelp");
            if (!help.empty() && !advancedHelp.empty()) help += L"\n";
            help += advancedHelp;
            std::cout << setup::Utf8(help) << std::endl;
#endif
            CoUninitialize();
            return 0;
        }
#ifdef SETUP_UNINSTALL
        if (quiet && !options.dataChoice && !options.recover) throw std::runtime_error(setup::Utf8(setup::Text("Installer_UninstallDataRequired")));
        if (options.recover && !options.worker) throw std::runtime_error(setup::Utf8(setup::Text("Installer_InvalidArguments")));
        if (options.root.empty()) options.root = setup::fs::path(setup::Self()).parent_path().wstring();
        options.root = setup::ValidateRoot(options.root);
        if (!setup::PrepareUninstallWorker(options)) { CoUninitialize(); return 0; }
        int result = 0;
        if (setup::RecoverPendingTransaction(options) || options.recover) { CoUninitialize(); return 0; }
        if (quiet) setup::Uninstall(options);
        else result = setup::Window(options, setup::Uninstall, true);
#else
        auto package = setup::Self();
        setup::Handle packageFile;
        if (options.expectedSha256) {
            packageFile.value = CreateFileW(package.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr);
            setup::Check(packageFile.value != INVALID_HANDLE_VALUE, "OpenPackageForVerification");
            if (!setup::VerifySha256(packageFile.value, *options.expectedSha256)) {
                setup::Log(L"PACKAGE_SHA256_VERIFICATION_FAILED");
                auto message = setup::Text("Installer_VerificationFailed");
                if (!quiet && !message.empty()) MessageBoxW(nullptr, message.c_str(), setup::Product, MB_OK | MB_ICONERROR);
                CoUninitialize();
                return 2;
            }
        }
        if (options.uninstall) {
            auto result = setup::RunRegisteredUninstall(options);
            CoUninitialize();
            return static_cast<int>(result);
        }
        auto current = options.repair ? setup::ReadRegistration(options.owner) : setup::RegisteredInstallation(options.owner);
        auto pending = options.extract || !options.root.empty() ? std::wstring{} : setup::FindInterruptedInstallation(options);
        if (options.root.empty()) options.root = !pending.empty() ? pending : current && !options.extract ? current.root : setup::DefaultInstallDirectory();
        if (!options.extract) {
            options.root = setup::ValidateRoot(options.root);
            setup::RecoverPendingTransaction(options);
        }
        if (options.recover) { CoUninitialize(); return 0; }
        if (quiet && !options.update && !options.extract && !options.stage) setup::SelectInstallation(options);
        int result = 0;
        auto operation = [package](const setup::Options& selected) {
            if (selected.extract) {
                setup::ExtractOnly(selected, package);
                return;
            }
            auto root = setup::Install(selected, package, setup::Resource(102), setup::Version);
            if (!selected.stage && !selected.repair && setup::PostActionEnabled(setup::PostInstall, selected.postAction))
                setup::StartPostAction(setup::PostInstall, root, L"post-install");
            if (selected.restartAfterInstall) {
                auto executable = setup::fs::path(root) / setup::MainExecutable;
                SHELLEXECUTEINFOW start{ sizeof(start) };
                start.fMask = SEE_MASK_FLAG_NO_UI | SEE_MASK_NOASYNC;
                start.lpVerb = L"open";
                start.lpFile = executable.c_str();
                start.lpDirectory = root.c_str();
                start.nShow = SW_SHOWNORMAL;
                if (!ShellExecuteExW(&start)) setup::Log(L"Application restart failed: " + std::to_wstring(GetLastError()));
            }
        };
        if (quiet) operation(options);
        else result = setup::Window(options, operation, false, Eula, Custom, Home);
#endif
        CoUninitialize();
        return result;
    } catch (const std::exception& error) {
        auto message = setup::Wide(error.what());
        setup::Log(message);
        const auto operationError = dynamic_cast<const setup::OperationError*>(&error);
        if (message == L"INSTALL_CANCELLED" || (operationError && operationError->code == ERROR_CANCELLED)) {
            if (SUCCEEDED(initialized)) CoUninitialize();
            return ERROR_CANCELLED;
        }
        auto failure = setup::Text("Installer_Failed");
        if (!quiet && !failure.empty()) {
            if (!message.empty()) failure += L"\n" + message;
            MessageBoxW(nullptr, failure.c_str(), setup::Product, MB_OK | MB_ICONERROR);
        }
        if (SUCCEEDED(initialized)) CoUninitialize();
        return operationError ? static_cast<int>(operationError->code) : 1;
    }
}
#endif
