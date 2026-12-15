#include "../setup.core/Installation.h"
#include <fstream>
#include <iostream>
#include <string_view>

using namespace setup;
namespace setup { extern HKEY SystemStartupHive; }

static void Require(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}
template<class Operation> static void Reject(Operation operation, const char* message) {
    try { operation(); }
    catch (const std::exception&) { return; }
    throw std::runtime_error(message);
}
static fs::path FixtureBase() {
    return fs::canonical(fs::temp_directory_path()) / L"eric" / L"installer-recovery-tests";
}
static std::wstring FixtureKey(const std::wstring& id) {
    return L"Software\\EricSoft\\InstallerRecovery.Test." + id;
}
struct RegistrySandbox {
    Key machine;
    explicit RegistrySandbox(HKEY user) {
        Require(RegCreateKeyExW(user, L"MachineHive", 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &machine.value, nullptr)
            == ERROR_SUCCESS, "cannot create isolated machine registry");
        Require(RegOverridePredefKey(HKEY_CURRENT_USER, user) == ERROR_SUCCESS, "cannot isolate user registry");
        SystemStartupHive = machine.value;
    }
    ~RegistrySandbox() {
        RegOverridePredefKey(HKEY_CURRENT_USER, nullptr);
        SystemStartupHive = nullptr;
    }
};
static constexpr auto DataKey = L"Software\\EricSoft\\FixtureData";
static constexpr auto SingleValueKey = L"Software\\EricSoft\\FixtureValue";
static Options FixtureOptions(const fs::path& fixture) {
    Options options;
    options.root = (fixture / Product).wstring();
    options.owner = Sid();
    options.stage = true;
    options.keepData = false;
    if (options.startupScope == StartupRegistryScope::System) options.startupScope = StartupRegistryScope::User;
    options.dataTargets = std::make_shared<const std::vector<DataTarget>>(std::vector<DataTarget>{
        {DataKind::Directory, (fixture / L"settings").wstring()},
        {DataKind::File, (fixture / L"cache.bin").wstring()},
        {DataKind::Registry, DataKey, HKEY_CURRENT_USER},
        {DataKind::Registry, SingleValueKey, HKEY_CURRENT_USER, L"Remove"}
    });
    options.shortcuts = std::make_shared<ShortcutLocations>(ShortcutLocations{
        (fixture / L"desktop.lnk").wstring(), (fixture / L"menu.lnk").wstring()});
    return options;
}
static void WriteFixtureValue(const wchar_t* path, const wchar_t* name) {
    Key key;
    Require(RegCreateKeyExW(HKEY_CURRENT_USER, path, 0, nullptr, 0, KEY_SET_VALUE, nullptr, &key.value, nullptr) == ERROR_SUCCESS,
        "cannot create application data fixture");
    DWORD value = 7;
    Require(RegSetValueExW(key.value, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value)) == ERROR_SUCCESS,
        "cannot write application data fixture");
}
static bool FixtureValueExists(const wchar_t* path, const wchar_t* value) {
    DWORD data = 0, size = sizeof(data);
    return RegGetValueW(HKEY_CURRENT_USER, path, value, RRF_RT_REG_DWORD, nullptr, &data, &size) == ERROR_SUCCESS;
}
static std::vector<unsigned char> TestUninstaller() {
    std::ifstream stub(Self(), std::ios::binary);
    return {std::istreambuf_iterator<char>(stub), {}};
}
static void CrashAt(const fs::path& package, const fs::path& fixture, const std::wstring& checkpoint) {
    auto self = Self();
    auto arguments = Quote(self) + L" --crash " + Quote(package.wstring()) + L" "
        + Quote(fixture.filename().wstring()) + L" " + Quote(checkpoint);
    STARTUPINFOW start{sizeof(start)};
    PROCESS_INFORMATION child{};
    Require(CreateProcessW(self.c_str(), arguments.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
        nullptr, nullptr, &start, &child) != 0, "cannot start crash fixture");
    Handle process(child.hProcess), thread(child.hThread);
    if (WaitForSingleObject(process.value, 30000) != WAIT_OBJECT_0) {
        TerminateProcess(process.value, 1);
        throw std::runtime_error("crash fixture timed out");
    }
    DWORD result = 0;
    Require(GetExitCodeProcess(process.value, &result) && result == 77, "fixture missed the requested interruption point");
}
static void CrashFixture(const fs::path& package, const std::wstring& id, const std::wstring& checkpoint) {
    Require(id.size() == 32 && id.find_first_not_of(L"0123456789abcdefABCDEF") == std::wstring::npos, "invalid crash fixture id");
    auto fixture = FixtureBase() / id;
    Key sandbox;
    auto key = FixtureKey(id);
    Require(RegOpenKeyExW(HKEY_CURRENT_USER, key.c_str(), 0, KEY_ALL_ACCESS, &sandbox.value) == ERROR_SUCCESS, "crash fixture registry missing");
    RegistrySandbox registry(sandbox.value);
    auto options = FixtureOptions(fixture);
    if (checkpoint == L"uninstall-committed") options.postAction = false;
    options.checkpoint = [&](const std::string& current) {
        if (current == Utf8(checkpoint)) Require(TerminateProcess(GetCurrentProcess(), 77) != 0, "cannot interrupt fixture");
    };
    if (checkpoint.starts_with(L"uninstall-")) Uninstall(options);
    else {
        options.update = options.quiet = static_cast<bool>(ReadRegistration(options.owner));
        Install(options, package.wstring(), TestUninstaller(), L"3.0.0");
    }
}
static void Exercise(const fs::path& package, const fs::path& fixtures) {
    auto root = fixtures / Product;
    auto desktop = fixtures / L"desktop.lnk";
    auto menu = fixtures / L"menu.lnk";
    auto app = root / MainExecutable;
    auto options = FixtureOptions(fixtures);
    options.keepData = true;
    options.menu = true;
    options.desktop = false;
    if (StartupMode != StartupPolicy::Required) options.startup = false;
    auto uninstaller = TestUninstaller();

    Install(options, package.wstring(), uninstaller, L"1.0.0");
    auto initial = Find(root.wstring(), options.owner);
    Require(initial && initial.version == L"1.0.0" && fs::exists(root / Manifest), "fresh registration or manifest missing");
    Require(!fs::exists(desktop), "unexpected default desktop shortcut");
    Require(fs::is_regular_file(menu), "default Start menu shortcut is missing");
    Require(ShortcutTargets(menu.wstring(), app.wstring()), "default Start menu shortcut target is incorrect");
    Require(!fs::exists(root / L"legacy-helper.exe"), "the updater must not be a loose installed file");
    fs::remove(app);
    fs::remove(menu);
    options.repair = options.update = true;
    Install(options, package.wstring(), uninstaller, L"1.0.0");
    Require(Find(root.wstring(), options.owner).id == initial.id && ShortcutTargets(menu.wstring(), app.wstring()),
        "same-version repair did not restore files and shortcuts");
    options.repair = options.update = false;
    auto dataFolder = fixtures / L"settings";
    auto dataFile = fixtures / L"cache.bin";
    auto unrelated = fixtures / L"unrelated.bin";
    fs::create_directories(dataFolder);
    std::ofstream(dataFolder / L"settings.yaml") << "preserve";
    std::ofstream(dataFile) << "cache";
    std::ofstream(unrelated) << "keep";
    WriteFixtureValue(DataKey, L"Remove");
    WriteFixtureValue(SingleValueKey, L"Remove");
    WriteFixtureValue(SingleValueKey, L"Keep");
    auto hasSettings = [&] {
        return fs::is_regular_file(dataFolder / L"settings.yaml") && fs::is_regular_file(dataFile) &&
            FixtureValueExists(DataKey, L"Remove") && FixtureValueExists(SingleValueKey, L"Remove");
    };
    Uninstall(options);
    Require(!fs::exists(root) && !fs::exists(menu) && !ReadRegistration(options.owner) && hasSettings(), "uninstall did not honor keep settings");

    options.desktop = true;
    Install(options, package.wstring(), uninstaller, L"1.0.0");
    initial = Find(root.wstring(), options.owner);
    Require(ShortcutTargets(desktop.wstring(), app.wstring()), "selected desktop shortcut missing");
    std::ofstream(root / L"user-data.txt") << "keep";
    std::ofstream(root / L"legacy-helper.exe") << "old helper";
    auto previousFiles = ReadLines(root / Manifest);
    previousFiles.push_back(L"legacy-helper.exe");
    WriteLines(root / Manifest, previousFiles);
    options.quiet = options.update = true;
    Install(options, package.wstring(), uninstaller, L"2.0.0");
    auto upgraded = Find(root.wstring(), options.owner);
    Require(upgraded.id == initial.id && upgraded.version == L"2.0.0", "upgrade changed installation identity");
    if (upgraded.startup.empty() && StartupMode != StartupPolicy::Disabled && !ConfiguredStartupTarget(root).empty()) {
        upgraded.startup = Quote(app.wstring()) + L" --fixture";
        RestoreRegistration(upgraded);
    }
    options.startup.reset();
    Require(ShortcutTargets(desktop.wstring(), app.wstring()) && fs::exists(root / L"user-data.txt"), "upgrade discarded shortcut or unowned file");
    Require(!fs::exists(root / L"legacy-helper.exe"), "upgrade left the old standalone updater installed");
    if (AllowSameVersion) {
        Install(options, package.wstring(), uninstaller, L"2.0.0");
        Require(Find(root.wstring(), options.owner).id == initial.id, "reinstall changed installation identity");
    } else {
        Reject([&] { Install(options, package.wstring(), uninstaller, L"2.0.0.0"); }, "equivalent four-part version was allowed to reinstall");
        Require(Find(root.wstring(), options.owner).version == L"2.0.0", "rejected reinstall changed the installed version");
    }
    if (AllowDowngrade) {
        Install(options, package.wstring(), uninstaller, L"1.10.0");
        Require(Find(root.wstring(), options.owner).version == L"1.10.0", "allowed downgrade did not update the installed version");
        Install(options, package.wstring(), uninstaller, L"2.0.0");
    } else {
        Reject([&] { Install(options, package.wstring(), uninstaller, L"1.10.0"); }, "downgrade was allowed");
        Require(Find(root.wstring(), options.owner).version == L"2.0.0", "rejected downgrade changed the installed version");
    }

    options.keepData = false;
    fs::rename(dataFile, fixtures / L"saved-cache.bin");
    fs::create_directory(dataFile);
    Reject([&] { Uninstall(options); }, "single-file cleanup accepted a directory");
    Require(Find(root.wstring(), options.owner).id == initial.id, "invalid data target changed installation");
    fs::remove(dataFile);
    fs::rename(fixtures / L"saved-cache.bin", dataFile);
    options.checkpoint = [](const std::string& stage) {
        if (stage == "uninstall-registration-removed") throw std::runtime_error("fixture rollback");
    };
    Reject([&] { Uninstall(options); }, "uninstall rollback injection did not fail");
    Require(Find(root.wstring(), options.owner).id == initial.id && ShortcutTargets(menu.wstring(), app.wstring())
        && ShortcutTargets(desktop.wstring(), app.wstring()) && hasSettings(), "uninstall rollback did not restore all state");
    options.checkpoint = {};
    auto oldFile = root / L"prior-owned.bin";
    std::ofstream(oldFile) << "previous content";
    auto manifest = ReadLines(root / Manifest);
    manifest.push_back(oldFile.filename().wstring());
    WriteLines(root / Manifest, manifest);
    auto installedFilesRestored = [&] {
        return fs::is_regular_file(app) && fs::is_regular_file(root / UninstallerName)
            && ShortcutTargets(desktop.wstring(), app.wstring()) && ShortcutTargets(menu.wstring(), app.wstring());
    };
    {
        auto legacy = root / L"._uninstall_backup";
        auto record = Find(root.wstring(), options.owner);
        fs::create_directories(legacy / L"files");
        WriteLines(legacy / L"registration", {record.root, record.id, record.owner, record.version, record.date,
            record.desktop, record.menu, std::to_wstring(record.size), record.startup});
        WriteLines(legacy / L"files.list", {MainExecutable, UninstallerName, Manifest});
        for (const auto& name : { MainExecutable, UninstallerName, Manifest })
            fs::rename(root / name, legacy / L"files" / name);
        fs::rename(desktop, legacy / L"shortcut-0.lnk");
        fs::rename(menu, legacy / L"shortcut-1.lnk");
        Require(FindInterruptedInstallation(options) == root.wstring(),
            "previous installer backup was not found at the registered custom directory");
        RemoveRegistration(record);
        Require(!RecoverPendingTransaction(options) && Find(root.wstring(), options.owner).version == L"2.0.0"
            && installedFilesRestored() && hasSettings() && !fs::exists(legacy),
            "an uninstall interrupted by the previous installer format was not recovered");
    }
    CrashAt(package, fixtures, L"install-registration-written");
    Require(ReadRegistration(options.owner).version == L"3.0.0" && !fs::exists(oldFile), "upgrade fixture did not reach its failure window");
    Require(!RecoverPendingTransaction(options) && Find(root.wstring(), options.owner).version == L"2.0.0"
        && fs::exists(oldFile) && installedFilesRestored(), "interrupted upgrade did not restore files, shortcuts and registration");
    CrashAt(package, fixtures, L"install-committed");
    Require(!RecoverPendingTransaction(options) && Find(root.wstring(), options.owner).version == L"3.0.0"
        && !fs::exists(oldFile) && installedFilesRestored(), "setup rolled back a committed upgrade");

    CrashAt(package, fixtures, L"uninstall-files-staged");
    Require(!fs::exists(app) && fs::exists(root / UninstallerName) && !PendingRoot(options.owner).empty(),
        "an interrupted uninstall lost its retry entry");
    Require(!RecoverPendingTransaction(options) && installedFilesRestored() && hasSettings()
        && Find(root.wstring(), options.owner).startup == upgraded.startup,
        "uninstall retry did not restore the old installation");
    CrashAt(package, fixtures, L"uninstall-registration-removed");
    Require(!ReadRegistration(options.owner) && PendingRoot(options.owner) == root.wstring(),
        "recovery could not discover an unregistered custom directory");
    Install(options, package.wstring(), uninstaller, L"4.0.0");
    auto retried = Find(root.wstring(), options.owner);
    Require(retried.id == initial.id && retried.version == L"4.0.0" && installedFilesRestored() && hasSettings()
        && Find(root.wstring(), options.owner).startup == upgraded.startup,
        "setup retry did not recover the interrupted uninstall");
    CrashAt(package, fixtures, L"uninstall-committed");
    int completedUninstalls = 0;
    options.postAction = true;
    options.afterUninstall = [&](const std::wstring& directory, std::optional<bool> postAction) {
        Require(PendingRoot(options.owner).empty() && !ReadRegistration(options.owner) &&
            !fs::exists(app) && !fs::exists(dataFile), "recovered uninstall notified before cleanup");
        Require(directory == root.wstring() && postAction == false, "recovered uninstall lost the original post-action choice");
        ++completedUninstalls;
    };
    Require(RecoverPendingTransaction(options) && PendingRoot(options.owner).empty(),
        "committed uninstall did not finish disk and settings cleanup");
    Require(!RecoverPendingTransaction(options) && completedUninstalls == 1,
        "recovered uninstall did not notify exactly once");
    Require(fs::exists(root / L"user-data.txt") && !fs::exists(app) && !ReadRegistration(options.owner)
        && !fs::exists(root / UninstallerName) && !fs::exists(desktop) && !fs::exists(menu) &&
        !fs::exists(dataFolder) && !fs::exists(dataFile) && fs::is_regular_file(unrelated) &&
        !FixtureValueExists(DataKey, L"Remove") && !FixtureValueExists(SingleValueKey, L"Remove") &&
        FixtureValueExists(SingleValueKey, L"Keep"),
        "uninstall removed unowned files or left settings, registration or shortcuts");
    CrashAt(package, fixtures, L"install-registration-written");
    Require(ReadRegistration(options.owner) && fs::exists(menu), "fresh install did not reach registration");
    Require(!RecoverPendingTransaction(options) && !ReadRegistration(options.owner) && !fs::exists(app)
        && !fs::exists(menu) && fs::exists(root / L"user-data.txt") && PendingRoot(options.owner).empty()
        && completedUninstalls == 1,
        "interrupted fresh install did not clean its new files, shortcut and registration");
}
static void ExerciseStartup(const fs::path& package, const fs::path& fixture) {
    auto options = FixtureOptions(fixture);
    options.root = (fixture / L"s").wstring();
    if (StartupMode == StartupPolicy::Disabled || ConfiguredStartupTarget(options.root).empty()) return;
    options.keepData = true;
    auto uninstaller = TestUninstaller();
    bool observedDeployment = false;
    options.checkpoint = [&](const std::string& stage) {
        if (stage != "install-files-replaced") return;
        observedDeployment = true;
        Require(fs::is_regular_file(fs::path(options.root) / MainExecutable) && ReadRunStartup(options.owner).empty(),
            "startup was registered before deploying the application");
    };
    Install(options, package.wstring(), uninstaller, L"1.0.0");
    Require(observedDeployment, "startup fixture did not observe payload deployment");
    options.checkpoint = {};
    auto target = ConfiguredStartupTarget(options.root);
    if (!fs::is_regular_file(target)) {
        Require(ReadRunStartup(options.owner).empty(), "startup registered an unavailable program");
        Uninstall(options);
        return;
    }
    auto arguments = ConfiguredStartupArguments(options.root);
    auto expected = Quote(target) + (arguments.empty() ? L"" : L" " + arguments);
    bool defaultEnabled = StartupMode == StartupPolicy::Checked || StartupMode == StartupPolicy::Required;
    Require(ReadRunStartup(options.owner) == (defaultEnabled ? expected : L""), "startup default was not applied");
    options.update = true;
    if (StartupMode != StartupPolicy::Required) {
        options.startup = false;
        Install(options, package.wstring(), uninstaller, L"2.0.0");
        Require(ReadRunStartup(options.owner).empty(), "startup opt-out left a Run entry");
        options.startup.reset();
        Install(options, package.wstring(), uninstaller, L"3.0.0");
        Require(ReadRunStartup(options.owner).empty(), "upgrade re-enabled startup");
    }
    options.startup = true;
    Install(options, package.wstring(), uninstaller, L"4.0.0");
    Require(ReadRunStartup(options.owner) == expected && RunStartupTargets(expected, target), "startup target or arguments are wrong");
    auto scope = options.startupScope;
    options.startupScope = StartupRegistryScope::Off;
    options.startup.reset();
    Install(options, package.wstring(), uninstaller, L"5.0.0");
    Require(ReadRunStartup(options.owner).empty() && Find(options.root, options.owner).startupScope == StartupRegistryScope::Off,
        "switching startup off did not remove the user's entry");
    options.startupScope = scope;
    options.startup = true;
    Install(options, package.wstring(), uninstaller, L"6.0.0");
    Require(ReadRunStartup(options.owner) == expected, "enabling startup again did not restore the user entry");
    auto installed = Find(options.root, options.owner);
    installed.startupTarget.clear();
    WriteRegistration(installed);
    Uninstall(options);
    Require(ReadRunStartup(options.owner).empty(), "uninstall left configured startup without a recorded target");

    auto unrelated = Quote((fixture / L"Unrelated.exe").wstring());
    UpdateRunStartup(options.owner, {}, unrelated);
    options.update = false;
    Reject([&] { Install(options, package.wstring(), uninstaller, L"1.0.0"); }, "setup overwrote a foreign Run entry");
    Require(ReadRunStartup(options.owner) == unrelated, "failed setup changed a foreign Run entry");
    UpdateRunStartup(options.owner, unrelated, {});
    options.checkpoint = [](const std::string& stage) {
        if (stage == "install-registration-written") throw std::runtime_error("startup fixture rollback");
    };
    Reject([&] { Install(options, package.wstring(), uninstaller, L"1.0.0"); }, "startup rollback injection did not fail");
    Require(ReadRunStartup(options.owner).empty() && !ReadRegistration(options.owner), "rollback left a Run entry");
    std::cout << "PASS configured Run target, arguments and rollback\n";
}
static void ExerciseStartupScopes(const fs::path& fixture) {
    auto options = FixtureOptions(fixture);
    auto system = StartupRegistryScope::System;
    auto userTarget = (fixture / L"User.exe").wstring();
    auto machineTarget = (fixture / L"Machine.exe").wstring();
    auto userCommand = Quote(userTarget);
    auto machineCommand = Quote(machineTarget) + L" --background";
    UpdateRunStartup(options.owner, {}, userCommand);
    UpdateRunStartup(options.owner, {}, machineCommand, system);
    Require(CanWriteSystemStartup() && ReadRunStartup(options.owner, system) == machineCommand &&
        ReadRunStartup(options.owner) == userCommand && ReadRunStartup(options.owner, StartupRegistryScope::Off).empty(),
        "startup scopes are not isolated");
    Record record;
    record.root = options.root;
    record.id = Guid();
    record.owner = options.owner;
    record.startupScope = system;
    record.startupTarget = machineTarget;
    WriteRegistration(record);
    auto installed = ReadRegistration(options.owner);
    Require(installed.startupScope == system && installed.systemStartup == machineCommand && installed.startup.empty(),
        "system startup ownership could not be reloaded or claimed an unrelated user entry");
    record.startupScope = StartupRegistryScope::User;
    record.startupTarget = userTarget;
    WriteRegistration(record);
    installed = ReadRegistration(options.owner);
    Require(installed.startupScope == StartupRegistryScope::User && installed.startup == userCommand && installed.systemStartup.empty(),
        "user startup ownership could not be reloaded or claimed an unrelated system entry");
    Reject([&] { UpdateRunStartup(options.owner, {}, userCommand, system); }, "setup overwrote an unrelated system Run entry");
    UpdateRunStartup(options.owner, machineCommand, {}, system);
    Require(ReadRunStartup(options.owner, system).empty() && ReadRunStartup(options.owner) == userCommand,
        "removing a system Run entry changed the user entry");
    UpdateRunStartup(options.owner, userCommand, {});
    RemoveRegistration(installed);
    std::cout << "PASS isolated system, user and off startup scopes\n";
}
struct FileHolder {
    Handle process;
    FileHolder(const fs::path& executable, const fs::path& file) {
        auto eventName = L"Local\\EricSoftInstaller.FileHolder." + Guid();
        Handle ready(CreateEventW(nullptr, TRUE, FALSE, eventName.c_str()));
        Require(ready.value != nullptr, "cannot create file holder readiness event");
        auto command = Quote(executable.wstring()) + L" --hold " + Quote(eventName) + L" " + Quote(file.wstring());
        STARTUPINFOW start{sizeof(start)};
        PROCESS_INFORMATION child{};
        Require(CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW,
            nullptr, nullptr, &start, &child) != 0, "cannot start file holder");
        process.value = child.hProcess;
        CloseHandle(child.hThread);
        HANDLE signals[]{ready.value, process.value};
        if (WaitForMultipleObjects(2, signals, FALSE, 15000) != WAIT_OBJECT_0) {
            TerminateProcess(process.value, 1);
            throw std::runtime_error("file holder did not activate");
        }
    }
    ~FileHolder() {
        if (WaitForSingleObject(process.value, 0) == WAIT_TIMEOUT) {
            TerminateProcess(process.value, 1);
            WaitForSingleObject(process.value, 5000);
        }
    }
    bool Exited() const { return WaitForSingleObject(process.value, 0) == WAIT_OBJECT_0; }
};
static int HoldFile(const wchar_t* eventName, const wchar_t* path) {
    Handle ready(OpenEventW(EVENT_MODIFY_STATE, FALSE, eventName));
    Handle file;
    if (*path) {
        file.value = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
        if (file.value == INVALID_HANDLE_VALUE) return 4;
    }
    if (!ready.value || !SetEvent(ready.value)) return 5;
    Sleep(60000);
    return 0;
}
static void ExerciseOccupiedUpgrade(const fs::path& package, const fs::path& fixture) {
    fs::create_directories(fixture);
    auto options = FixtureOptions(fixture);
    auto root = fs::path(options.root);
    auto uninstaller = TestUninstaller();
    Install(options, package.wstring(), uninstaller, L"1.0.0");
    auto initial = Find(options.root, options.owner);
    auto app = root / MainExecutable;
    auto helper = root / L"tools" / L"RunningHelper.exe";
    auto obsolete = root / L"prior-owned.bin";
    auto unrelated = root / L"unowned.bin";
    fs::create_directories(helper.parent_path());
    fs::copy_file(Self(), app, fs::copy_options::overwrite_existing);
    fs::copy_file(Self(), helper);
    std::ofstream(obsolete) << "obsolete";
    std::ofstream(unrelated) << "keep";
    auto manifest = ReadLines(root / Manifest);
    manifest.push_back(obsolete.filename().wstring());
    WriteLines(root / Manifest, manifest);

    FileHolder runningApp(app, {});
    FileHolder runningHelper(helper, {});
    FileHolder replacedFile(Self(), root / UninstallerName);
    FileHolder obsoleteFile(Self(), obsolete);
    FileHolder unrelatedFile(Self(), unrelated);
    options.update = options.quiet = true;
    for (const auto& [policy, code] : {std::pair{InUsePolicy::Fail, static_cast<DWORD>(ERROR_SHARING_VIOLATION)},
        std::pair{InUsePolicy::Restart, static_cast<DWORD>(ERROR_INSTALL_SUSPEND)}}) {
        options.inUse = policy;
        try {
            Install(options, package.wstring(), uninstaller, L"2.0.0");
            Require(false, "a non-terminating policy ignored file occupancy");
        } catch (const OperationError& error) { Require(error.code == code, "unexpected occupancy exit code"); }
        Require(!runningApp.Exited() && !replacedFile.Exited() && Find(options.root, options.owner).version == L"1.0.0",
            "a non-terminating policy modified the installation");
    }
    options.inUse = InUsePolicy::Force;
    Install(options, package.wstring(), uninstaller, L"2.0.0");

    Require(runningApp.Exited() && runningHelper.Exited() && replacedFile.Exited() && obsoleteFile.Exited(),
        "upgrade did not terminate the running application, helper and holders of affected files");
    Require(!unrelatedFile.Exited() && fs::exists(unrelated) && fs::exists(helper),
        "upgrade touched an unowned file or its external holder");
    auto upgraded = Find(options.root, options.owner);
    Require(upgraded.id == initial.id && upgraded.version == L"2.0.0" && !fs::exists(obsolete),
        "upgrade did not finish safely after releasing file locks");
    options.keepData = true;
    Uninstall(options);
    std::cout << "PASS upgrade taskkill for a running application, nested helper and affected file locks\n";
}
static void ExerciseLockChoices(const fs::path& package, const fs::path& fixture) {
    fs::create_directories(fixture);
    auto options = FixtureOptions(fixture);
    auto root = fs::path(options.root);
    auto uninstaller = TestUninstaller();
    int prompts = 0;
    options.onLocks = [&](const LockReport&) {
        ++prompts;
        return LockDecision::Cancel;
    };
    Install(options, package.wstring(), uninstaller, L"1.0.0");
    Require(prompts == 0, "setup opened the lock page without blockers");

    auto app = root / MainExecutable;
    auto holder = std::make_unique<FileHolder>(Self(), app);
    options.update = true;
    options.onLocks = [&](const LockReport& report) {
        Require(report.canTerminate && !report.programs.empty() &&
            std::find(report.files.begin(), report.files.end(), app) != report.files.end(),
            "upgrade did not report the program and locked file");
        return ++prompts == 1 ? LockDecision::Retry : LockDecision::Cancel;
    };
    try {
        Install(options, package.wstring(), uninstaller, L"2.0.0");
        Require(false, "upgrade ignored cancellation from the lock page");
    } catch (const std::exception& error) {
        Require(std::string_view(error.what()) == "INSTALL_CANCELLED", "upgrade did not report cancellation");
    }
    Require(prompts == 2 && !holder->Exited() && Find(options.root, options.owner).version == L"1.0.0",
        "retry or cancel ended a program or changed the installed version");

    options.onLocks = [&](const LockReport&) {
        ++prompts;
        holder.reset();
        return LockDecision::Retry;
    };
    Install(options, package.wstring(), uninstaller, L"2.0.0");
    Require(prompts == 3 && Find(options.root, options.owner).version == L"2.0.0",
        "upgrade did not continue after the user released the lock");

    auto data = fixture / L"cache.bin";
    std::ofstream(data) << "locked data";
    FileHolder appData(Self(), data);
    FileHolder appFile(Self(), app);
    int completedUninstalls = 0;
    options.afterUninstall = [&](const std::wstring&, std::optional<bool>) {
        Require(!ReadRegistration(options.owner) && !fs::exists(app) && !fs::exists(data),
            "uninstall notified before cleanup");
        ++completedUninstalls;
    };
    options.onLocks = [&](const LockReport& report) {
        Require(report.programs.size() == 2 && report.canTerminate &&
            std::find(report.files.begin(), report.files.end(), app) != report.files.end() &&
            std::find(report.files.begin(), report.files.end(), data) != report.files.end(),
            "uninstall did not report the installed and application data file locks together");
        return ++prompts == 4 ? LockDecision::Cancel : LockDecision::Terminate;
    };
    try {
        Uninstall(options);
        Require(false, "uninstall ignored cancellation from the lock page");
    } catch (const std::exception& error) {
        Require(std::string_view(error.what()) == "INSTALL_CANCELLED", "uninstall did not report cancellation");
    }
    Require(!appData.Exited() && !appFile.Exited() && ReadRegistration(options.owner) && fs::exists(data) && completedUninstalls == 0,
        "cancelled uninstall modified the installation or released its locks");
    Uninstall(options);
    Require(prompts == 5 && completedUninstalls == 1 && appData.Exited() && appFile.Exited() && !ReadRegistration(options.owner) &&
        !fs::exists(app) && !fs::exists(data), "an approved lock release did not finish uninstall");
    std::cout << "PASS lock page decisions, reported programs and files, and the no-lock path\n";
}
static void ExerciseOccupiedFiles(const fs::path& package, const fs::path& fixture) {
    fs::create_directories(fixture);
    auto options = FixtureOptions(fixture);
    options.root = (fixture / L"app").wstring();
    Install(options, package.wstring(), TestUninstaller(), L"1.0.0");
    auto helper = fs::path(options.root) / L"RunningHelper.exe";
    fs::copy_file(Self(), helper);
    auto dataFile = fixture / L"cache.bin";
    std::ofstream(dataFile) << "locked data";
    FileHolder installedProcess(helper, {});
    FileHolder installedFile(Self(), fs::path(options.root) / MainExecutable);
    FileHolder applicationData(Self(), dataFile);
    FileHolder unrelated(Self(), {});
    Uninstall(options);
    Require(installedProcess.Exited() && installedFile.Exited() && applicationData.Exited(),
        "uninstall did not terminate the running executable or its file holders");
    Require(!unrelated.Exited(), "uninstall terminated an unrelated process");
    Require(!fs::exists(fs::path(options.root) / MainExecutable) && !fs::exists(dataFile) &&
        !ReadRegistration(options.owner) && fs::exists(helper), "uninstall did not finish safely after releasing file locks");
    std::cout << "PASS uninstall taskkill for an installed-directory process and two verified file locks\n";
}
int wmain(int argc, wchar_t* argv[]) {
    if (argc == 4 && std::wstring_view(argv[1]) == L"--hold") return HoldFile(argv[2], argv[3]);
    bool crash = argc == 5 && std::wstring_view(argv[1]) == L"--crash";
    if (argc != 2 && !crash) return 2;
    std::wstring keyPath;
    fs::path fixtures;
    HRESULT initialized = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    int result = 1;
    try {
        Require(SUCCEEDED(initialized), "cannot initialize COM");
        if (crash) {
            CrashFixture(argv[2], argv[3], argv[4]);
            CoUninitialize();
            return 3;
        }
        auto id = Guid();
        keyPath = FixtureKey(id);
        fixtures = FixtureBase() / id;
        fs::create_directories(fixtures);
        Key sandbox;
        Require(RegCreateKeyExW(HKEY_CURRENT_USER, keyPath.c_str(), 0, nullptr, 0, KEY_ALL_ACCESS, nullptr, &sandbox.value, nullptr)
            == ERROR_SUCCESS, "cannot create test registry");
        {
            RegistrySandbox registry(sandbox.value);
            auto package = fs::absolute(argv[1]);
            Exercise(package, fixtures);
            ExerciseStartup(package, fixtures);
            ExerciseStartupScopes(fixtures);
            ExerciseOccupiedUpgrade(package, fixtures / L"upgrade-occupied");
            ExerciseLockChoices(package, fixtures / L"lock-choices");
            ExerciseOccupiedFiles(package, fixtures / L"occupied");
        }
        std::cout << "PASS installer lifecycle, application data, startup and six abrupt interruption cases\n";
        result = 0;
    } catch (const std::exception& error) { std::cerr << error.what() << '\n'; }
    if (!keyPath.empty()) RegDeleteTreeW(HKEY_CURRENT_USER, keyPath.c_str());
    if (!fixtures.empty()) fs::remove_all(fixtures);
    if (SUCCEEDED(initialized)) CoUninitialize();
    return result;
}
