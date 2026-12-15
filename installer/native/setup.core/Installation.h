#pragma once
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#include <shlobj.h>
#include <filesystem>
#include <string>
#include <vector>
#include <map>
#include <functional>
#include <stdexcept>
#include <atomic>
#include <array>
#include <memory>
#include <optional>
#include <string_view>
#include "../setup/InstallerPage.h"

namespace setup {
namespace fs = std::filesystem;
inline constexpr auto Manifest = L"._install_manifest";

struct Handle {
    HANDLE value = INVALID_HANDLE_VALUE;
    explicit Handle(HANDLE handle = INVALID_HANDLE_VALUE) : value(handle) {}
    ~Handle() { if (value != INVALID_HANDLE_VALUE && value != nullptr) CloseHandle(value); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
};
struct Key {
    HKEY value = nullptr;
    ~Key() { if (value) RegCloseKey(value); }
    Key() = default;
    Key(const Key&) = delete;
    Key& operator=(const Key&) = delete;
};
struct DirectoryLease {
    Handle installation, update;
    explicit DirectoryLease(const fs::path& root);
};
struct ProductLease {
    Handle mutex;
    explicit ProductLease(const std::wstring& owner);
};
struct Record {
    std::wstring root, id, owner, desktop, menu, version, date, startup;
    DWORD size = 0;
    std::wstring startupTarget;
    std::wstring components;
    std::wstring managed;
    std::wstring systemStartup;
    StartupRegistryScope startupScope = StartupRegistryScope::User;
    explicit operator bool() const { return !id.empty(); }
};
struct ShortcutLocations { std::wstring desktop, menu; };
enum class DataKind { Directory, File, Registry };
struct DataTarget {
    DataKind kind;
    std::wstring path;
    HKEY hive = nullptr;
    std::optional<std::wstring> value;
    REGSAM view = 0;
};
enum class LockDecision { Cancel, Retry, Terminate };
enum class InUsePolicy { Force, Close, Fail, Restart };
struct OperationError : std::runtime_error {
    DWORD code;
    OperationError(DWORD code, const std::string& message) : std::runtime_error(message), code(code) {}
};
struct LockReport {
    std::vector<std::wstring> programs;
    std::vector<fs::path> files;
    bool canTerminate = false;
};
struct Options {
    std::wstring root, owner;
    bool quiet = false, update = false, stage = false, worker = false, help = false, recover = false;
    bool desktop = DefaultDesktopShortcut, menu = DefaultStartMenuShortcut, extract = false;
    bool keepData = DefaultKeepData, dataChoice = false;
    std::shared_ptr<std::atomic_bool> cancellation;
    std::wstring cancelFile;
    std::optional<std::wstring> expectedSha256;
    std::optional<bool> startup;
    std::optional<bool> postAction;
    StartupRegistryScope startupScope = ConfiguredStartupScope;
    std::optional<std::wstring> components;
    std::shared_ptr<const ShortcutLocations> shortcuts;
    std::shared_ptr<const std::vector<DataTarget>> dataTargets;
    std::function<LockDecision(const LockReport&)> onLocks;
    std::function<void(const std::wstring&, std::optional<bool>)> afterUninstall;
    std::function<void(const std::string&)> checkpoint;
    bool interactiveLocks = false;
    bool uninstall = false, unattended = false, repair = false;
    bool restartAfterInstall = false;
    bool checkPrerequisites = false;
    InUsePolicy inUse = InUsePolicy::Force;
    std::wstring logFile;
    DWORD parent = 0;
};
std::wstring Wide(const std::string& value);
std::string Utf8(const std::wstring& value);
std::wstring Text(const std::string& key);
std::wstring BuiltInText(const std::string& key);
std::wstring LabeledText(const std::string& key, const std::wstring& value);
std::wstring Self();
fs::path TemporaryDirectory();
std::wstring Sid();
std::wstring Guid();
std::wstring Folder(REFKNOWNFOLDERID id, DWORD flags = 0);
std::wstring UserPath(const std::wstring& owner, const wchar_t* path, HKEY& hive);
std::wstring DefaultInstallDirectory();
std::wstring ValidateRoot(const std::wstring& value);
std::wstring Destination(const std::wstring& value);
fs::path Owned(const fs::path& root, const std::wstring& relative);
void Check(bool result, const char* operation);
void Log(const std::wstring& message) noexcept;
void ConfigureLog(const Options& options);
std::wstring OperationArguments(const Options& options, bool sameUser);
void RequireElevation(const Options& options);
std::wstring Quote(const std::wstring& value);
Options Parse(bool setupMode, bool& quiet);
std::array<unsigned char, 32> Sha256(HANDLE file);
bool VerifySha256(HANDLE file, std::wstring_view digest);
Record ReadRegistration(const std::wstring& owner);
Record Find(const std::wstring& root, const std::wstring& owner);
Record RegisteredInstallation(const std::wstring& owner);
Record SelectInstallation(Options& options);
ShortcutLocations InstallShortcuts(const Options& options);
const char* InstallVersionRestriction(std::wstring_view installed, std::wstring_view target);
bool EqualDisplayVersions(std::wstring_view installed, std::wstring_view target);
std::wstring SelectComponents(const std::optional<std::wstring>& requested, std::wstring_view previous);
bool ComponentSelected(std::wstring_view selected, std::wstring_view id);
void WriteRegistration(const Record& record);
void RestoreRegistration(const Record& record);
void RemoveRegistration(const Record& record);
const wchar_t* StartupScopeName(StartupRegistryScope scope);
StartupRegistryScope ParseStartupScope(std::wstring_view scope);
std::wstring ReadRunStartup(const std::wstring& owner, StartupRegistryScope scope = StartupRegistryScope::User);
bool RunStartupTargets(const std::wstring& command, const std::wstring& executable);
void ReadOwnedStartup(Record& record);
bool CanWriteSystemStartup();
void UpdateRunStartup(const std::wstring& owner, const std::wstring& before, const std::wstring& after,
    StartupRegistryScope scope = StartupRegistryScope::User);
void UpdateStartupRegistration(const Record& before, const Record& after);
void CheckSystemExecutable(const fs::path& executable, const char* error);
void RestoreTransactionRegistration(const Record& before, const Record& operation);
void UpdateManagedRegistration(const Record& before, const Record& after);
void StopManagedServices(const Record& record);
std::wstring PendingRoot(const std::wstring& owner);
void SetPendingRoot(const std::wstring& owner, const std::wstring& root);
bool HasPendingTransaction(const Options& options);
std::wstring FindInterruptedInstallation(const Options& options);
bool RecoverPendingTransaction(const Options& options);
bool RecoverTransactions(const Options& options, std::optional<bool>* postAction = nullptr);
void CloseApplicationForRecovery(const Options& options);
void RemoveSetupTree(const fs::path& root, const fs::path& directory);
void ApplyTransaction(const Options& options, const Record& before, const Record& operation,
    const std::vector<std::wstring>& files, const std::vector<std::wstring>& shortcuts,
    bool uninstall, const std::function<void()>& apply);
bool UninstallDataNeedsElevation(const Options& options);
std::vector<DataTarget> UninstallDataTargets(const Options& options);
std::vector<std::wstring> UninstallDataPlan(const Options& options);
std::wstring UninstallDataSummary(const Options& options);
void CompleteUninstallData(const Options& options);
std::wstring StartupTarget(const fs::path& root, const std::wstring& executable);
std::wstring ExpandInstallDirectory(std::wstring value, const fs::path& root);
std::wstring ConfiguredStartupTarget(const fs::path& root, bool checkExternal = true);
std::wstring ConfiguredStartupArguments(const fs::path& root);
void Shortcut(const std::wstring& executable, const std::wstring& destination);
bool ShortcutTargets(const std::wstring& destination, const std::wstring& executable);
std::vector<std::wstring> ReadLines(const fs::path& path);
void WriteLines(const fs::path& path, const std::vector<std::wstring>& lines);
std::vector<unsigned char> Resource(int id);
bool CanWrite(const fs::path& root);
DWORD Run(const std::wstring& executable, const std::wstring& arguments, bool elevate, bool wait = true);
DWORD RunTrustedElevation(const Options& options, const std::wstring& executable, const std::wstring& arguments, bool wait = true);
bool VerifyPublisher(const std::wstring& path, HANDLE image);
void CloseApplication(const Options& options, bool force = false);
bool SharingConflict(DWORD error);
void UnlockFiles(const Options& options, const std::vector<fs::path>& files, bool scanInstallDirectory = false,
    DWORD access = GENERIC_READ | DELETE);
void RemoveInstalledFile(const Options& options, const fs::path& file);
std::wstring Install(const Options& options, const std::wstring& package, const std::vector<unsigned char>& uninstaller, const std::wstring& version);
void ExtractOnly(const Options& options, const std::wstring& package);
void CheckCancelled(const Options& options);
bool PrepareUninstallWorker(const Options& options);
DWORD RunRegisteredUninstall(const Options& options);
bool PostActionEnabled(const PostActionSetting& action, std::optional<bool> choice);
void StartPostAction(const PostActionSetting& action, const std::wstring& root, const wchar_t* name) noexcept;
void Uninstall(const Options& options);
LockDecision ShowLockPage(const LockReport& report, bool uninstall);
#ifdef SETUP_DEMO
int DemoWindow(const InstallerPage* eula, const InstallerPage* custom, InstallerHomeDraw drawHome);
#endif
int Window(Options options, const std::function<void(const Options&)>& execute, bool uninstall,
    const InstallerPage* eula = nullptr, const InstallerPage* custom = nullptr, InstallerHomeDraw drawHome = nullptr);
}
