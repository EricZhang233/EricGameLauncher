#include "Installation.h"
#include <algorithm>
#include <fstream>
#include <winver.h>

namespace setup {
namespace {
constexpr auto TransactionDirectory = L"._setup_transaction";
constexpr auto CleanupDirectory = L"._setup_cleanup";
constexpr auto InstallBackup = L"._install_backup";
constexpr auto UninstallBackup = L"._uninstall_backup";

bool SamePath(const fs::path& a, const fs::path& b) {
    return _wcsicmp(a.c_str(), b.c_str()) == 0;
}
bool ValidId(const std::wstring& value) {
    return value.size() == 32 && value.find_first_not_of(L"0123456789abcdefABCDEF") == std::wstring::npos;
}
fs::path TransactionFile(const fs::path& root, const std::wstring& relative) {
    auto path = Owned(root, relative);
    if (fs::path(relative).begin()->wstring().starts_with(L"._") && relative != Manifest)
        throw std::runtime_error("INVALID_TRANSACTION_PATH");
    return path;
}
void CopyDurably(const fs::path& source, const fs::path& destination, const Options* options = nullptr) {
    BOOL copied = CopyFileW(source.c_str(), destination.c_str(), FALSE);
    if (!copied && options && SharingConflict(GetLastError())) {
        UnlockFiles(*options, {source}, false, GENERIC_READ);
        copied = CopyFileW(source.c_str(), destination.c_str(), FALSE);
    }
    Check(copied != 0, "CopyTransactionFile");
    DWORD attributes = GetFileAttributesW(destination.c_str());
    Check(attributes != INVALID_FILE_ATTRIBUTES, "ReadTransactionFileAttributes");
    if (attributes & FILE_ATTRIBUTE_READONLY)
        Check(SetFileAttributesW(destination.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY) != 0, "WriteTransactionFileAttributes");
    {
        Handle file(CreateFileW(destination.c_str(), GENERIC_WRITE, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        Check(file.value != INVALID_HANDLE_VALUE && FlushFileBuffers(file.value) != 0, "FlushTransactionFile");
    }
    if (attributes & FILE_ATTRIBUTE_READONLY)
        Check(SetFileAttributesW(destination.c_str(), attributes) != 0, "RestoreTransactionFileAttributes");
}
void RemoveFile(const fs::path& path) {
    if (!DeleteFileW(path.c_str())) {
        auto error = GetLastError();
        Check(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND, "RemoveTransactionFile");
    }
}
void Mark(const fs::path& transaction, const wchar_t* phase) {
    auto temporary = transaction / L"phase.tmp";
    WriteLines(temporary, {phase});
    Check(MoveFileExW(temporary.c_str(), (transaction / phase).c_str(), MOVEFILE_WRITE_THROUGH) != 0, "CommitTransactionPhase");
}
struct TransactionState {
    Record before, operation;
    bool uninstall = false, removeData = false;
};
void SaveState(const fs::path& transaction, const TransactionState& state) {
    std::vector<std::wstring> values{state.operation.root, state.operation.owner, state.operation.id,
        state.before.id, state.before.version, state.before.date, state.before.desktop, state.before.menu, state.before.startup, std::to_wstring(state.before.size),
        state.uninstall ? L"uninstall" : L"install", state.removeData ? L"remove" : L"keep",
        state.before.startupTarget, state.operation.startupTarget, state.operation.startup, state.before.components,
        state.before.managed, state.operation.managed, state.before.systemStartup, state.operation.systemStartup,
        StartupScopeName(state.before.startupScope), StartupScopeName(state.operation.startupScope)};
    for (auto& value : values) value.insert(0, 1, L'=');
    WriteLines(transaction / L"registration", values);
}
TransactionState ReadState(const fs::path& transaction, const fs::path& root, const Options& options) {
    auto values = ReadLines(Owned(transaction, L"registration"));
    if ((values.size() != 12 && values.size() != 15 && values.size() != 16 && values.size() != 18 && values.size() != 22) ||
        std::any_of(values.begin(), values.end(), [](const auto& value) { return value.empty() || value.front() != L'='; }))
        throw std::runtime_error("INVALID_TRANSACTION_STATE");
    for (auto& value : values) value.erase(0, 1);
    if (!SamePath(values[0], root) || ((!MachineInstall || values.size() >= 15) && values[1] != options.owner) || !ValidId(values[2])
        || (!values[3].empty() && values[3] != values[2])
        || (values[10] != L"install" && values[10] != L"uninstall")
        || (values[11] != L"remove" && values[11] != L"keep"))
        throw std::runtime_error("INVALID_TRANSACTION_IDENTITY");
    TransactionState state;
    state.operation.root = root.wstring();
    state.operation.owner = options.owner;
    state.operation.id = values[2];
    state.before = state.operation;
    state.before.id = values[3];
    state.before.version = values[4];
    state.before.date = values[5];
    state.before.desktop = values[6];
    state.before.menu = values[7];
    state.before.startup = values[8];
    state.before.size = std::stoul(values[9]);
    state.uninstall = values[10] == L"uninstall";
    state.removeData = values[11] == L"remove";
    if (values.size() >= 15) {
        state.before.startupTarget = values[12];
        state.operation.startupTarget = values[13];
        state.operation.startup = values[14];
    }
    if (values.size() >= 16) state.before.components = values[15];
    if (values.size() >= 18) {
        state.before.managed = values[16];
        state.operation.managed = values[17];
    }
    if (values.size() == 22) {
        state.before.systemStartup = values[18];
        state.operation.systemStartup = values[19];
        state.before.startupScope = ParseStartupScope(values[20]);
        state.operation.startupScope = ParseStartupScope(values[21]);
    }
    if (state.uninstall && !state.before) throw std::runtime_error("INVALID_TRANSACTION_IDENTITY");
    return state;
}
void Discard(const fs::path& root, const fs::path& transaction) {
    if (!fs::exists(transaction)) return;
    auto cleanup = Owned(root, CleanupDirectory);
    RemoveSetupTree(root, cleanup);
    Check(MoveFileExW(transaction.c_str(), cleanup.c_str(), MOVEFILE_WRITE_THROUGH) != 0, "RetireSetupTransaction");
    try { RemoveSetupTree(root, cleanup); }
    catch (const std::exception&) { Log(L"Setup transaction cleanup will be retried"); }
}
bool SameFileContents(const fs::path& original, const fs::path& backup) {
    if (!fs::is_regular_file(original) || fs::file_size(original) != fs::file_size(backup)) return false;
    std::ifstream first(original, std::ios::binary), second(backup, std::ios::binary);
    if (!first || !second) return false;
    char left[16384], right[16384];
    while (first.read(left, sizeof(left)) || first.gcount()) {
        auto count = first.gcount();
        if (second.read(right, count).gcount() != count || !std::equal(left, left + count, right)) return false;
    }
    return first.eof();
}
void RestoreFile(const fs::path& root, const fs::path& transaction, const std::wstring& name, const Options* options = nullptr) {
    auto path = TransactionFile(root, name);
    auto backup = Owned(transaction / L"files", name);
    if (!fs::exists(backup)) {
        if (options) UnlockFiles(*options, {path});
        RemoveFile(path);
        return;
    }
    if (SameFileContents(path, backup)) return;
    if (options) UnlockFiles(*options, {path});
    fs::create_directories(path.parent_path());
    auto copy = Owned(transaction, L"restore.tmp");
    RemoveFile(copy);
    CopyDurably(backup, copy);
    Check(MoveFileExW(copy.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0, "RestoreTransactionFile");
}
std::vector<std::wstring> LegacyLines(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("READ_SETUP_BACKUP_FAILED");
    std::vector<std::wstring> values;
    for (std::string line; std::getline(input, line) && !input.eof();) {
        if (line.ends_with('\r')) line.pop_back();
        values.push_back(Wide(line));
    }
    if (input.bad()) throw std::runtime_error("READ_SETUP_BACKUP_FAILED");
    return values;
}
std::wstring InstalledFileVersion(const fs::path& file) {
    DWORD unused = 0, size = GetFileVersionInfoSizeW(file.c_str(), &unused);
    if (!size) return {};
    std::vector<unsigned char> block(size);
    Check(GetFileVersionInfoW(file.c_str(), 0, size, block.data()) != 0, "ReadInstalledFileVersion");
    void* data = nullptr;
    UINT bytes = 0;
    if (!VerQueryValueW(block.data(), L"\\StringFileInfo\\040904B0\\ProductVersion", &data, &bytes) || !bytes) return {};
    return static_cast<const wchar_t*>(data);
}
void RecoverLegacyInstall(const fs::path& root, const fs::path& backup, const Options& options) {
    if (!fs::exists(backup)) return;
    auto journal = Owned(backup, L"journal");
    if (fs::exists(journal)) {
        auto lines = LegacyLines(journal);
        if (std::find(lines.begin(), lines.end(), L"COMMIT") == lines.end()) {
            auto record = ReadRegistration(options.owner);
            if (record && !SamePath(record.root, root)) throw std::runtime_error("INSTALL_ID_MISMATCH");
            bool hasPreviousApp = fs::is_regular_file(Owned(backup / L"files", MainExecutable));
            bool hasPreviousUninstaller = fs::is_regular_file(Owned(backup / L"files", UninstallerName));
            bool addedApp = false;
            for (const auto& line : lines) {
                if (line.size() < 3 || line[1] != L'\t' || (line[0] != L'B' && line[0] != L'I'))
                    throw std::runtime_error("INVALID_INSTALL_JOURNAL");
                TransactionFile(root, line.substr(2));
            }
            for (auto item = lines.rbegin(); item != lines.rend(); ++item) {
                auto relative = item->substr(2);
                if ((*item)[0] == L'I') {
                    RemoveFile(TransactionFile(root, relative));
                    if (SamePath(relative, MainExecutable)) addedApp = true;
                } else if (fs::exists(Owned(backup / L"files", relative))) RestoreFile(root, backup, relative);
            }
            if (record && hasPreviousApp && hasPreviousUninstaller) {
                record.version = InstalledFileVersion(Owned(root, UninstallerName));
                WriteRegistration(record);
            } else if (record && addedApp && !hasPreviousApp) {
                auto executable = (root / MainExecutable).wstring();
                auto locations = InstallShortcuts(options);
                for (const auto& link : {locations.desktop, locations.menu})
                    if (ShortcutTargets(link, executable)) RemoveFile(link);
                RemoveRegistration(record);
            }
        }
    } else if (fs::exists(Owned(backup, L"files")) && !fs::is_empty(Owned(backup, L"files")))
        throw std::runtime_error("MISSING_INSTALL_JOURNAL");
    Discard(root, backup);
    Log(L"Recovered earlier install transaction");
}
bool RecoverLegacyUninstall(const fs::path& root, const fs::path& backup, const Options& options) {
    if (!fs::exists(backup)) return false;
    auto commit = Owned(backup, L"commit");
    if (fs::exists(commit) && ReadLines(commit) == std::vector<std::wstring>{L"COMMIT"}) {
        Discard(root, backup);
        return true;
    }
    auto savedFiles = Owned(backup, L"files");
    if (fs::exists(savedFiles)) {
        auto values = LegacyLines(Owned(backup, L"registration"));
        if (values.size() != 9 || !SamePath(values[0], root) || !ValidId(values[1]) || (!MachineInstall && values[2] != options.owner))
            throw std::runtime_error("INVALID_TRANSACTION_IDENTITY");
        Record before{values[0], values[1], options.owner, values[5], values[6], values[3], values[4], values[8], std::stoul(values[7])};
        auto current = ReadRegistration(options.owner);
        if (current && (current.id != before.id || !SamePath(root, current.root))) throw std::runtime_error("INSTALL_ID_MISMATCH");
        for (const auto& name : ReadLines(Owned(backup, L"files.list"))) {
            TransactionFile(root, name);
            if (fs::exists(Owned(savedFiles, name))) RestoreFile(root, backup, name);
        }
        auto locations = InstallShortcuts(options);
        auto executable = (root / MainExecutable).wstring();
        for (const auto& [link, expected] : {std::pair{before.desktop, locations.desktop}, std::pair{before.menu, locations.menu}})
            if (!link.empty() && SamePath(link, expected) && !fs::exists(link)) Shortcut(executable, link);
        auto operation = before;
        operation.startup.clear();
        operation.systemStartup.clear();
        RestoreTransactionRegistration(before, operation);
    }
    Discard(root, backup);
    Log(L"Recovered earlier uninstall transaction");
    return false;
}
void RestoreLinks(const fs::path& root, const fs::path& transaction, const Options& options) {
    auto locations = InstallShortcuts(options);
    auto executable = (root / MainExecutable).wstring();
    for (const auto& line : ReadLines(Owned(transaction, L"links"))) {
        if (line.size() < 3 || line[1] != L'=' || (line[0] != L'D' && line[0] != L'M'))
            throw std::runtime_error("INVALID_TRANSACTION_SHORTCUT");
        const auto& location = line[0] == L'D' ? locations.desktop : locations.menu;
        if (!SamePath(location, line.substr(2))) throw std::runtime_error("TRANSACTION_SHORTCUT_LOCATION_CHANGED");
        auto backup = Owned(transaction, line[0] == L'D' ? L"desktop.lnk" : L"menu.lnk");
        if (fs::exists(location) && ((fs::exists(backup) && SameFileContents(location, backup)) || !ShortcutTargets(location, executable))) continue;
        if (fs::exists(backup)) {
            fs::create_directories(fs::path(location).parent_path());
            auto temporary = location + L"." + Guid() + L".tmp";
            try {
                CopyDurably(backup, temporary);
                Check(MoveFileExW(temporary.c_str(), location.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0,
                    "RestoreTransactionShortcut");
            } catch (...) {
                DeleteFileW(temporary.c_str());
                throw;
            }
        } else RemoveFile(location);
    }
}
void VerifyDataPlan(const fs::path& transaction, const Options& options) {
    auto plan = Owned(transaction, L"data.list");
    if (!fs::exists(plan) || ReadLines(plan) != UninstallDataPlan(options))
        throw std::runtime_error("UNINSTALL_DATA_CONFIGURATION_CHANGED");
}
bool Resolve(const fs::path& root, const fs::path& transaction, const Options& options, bool locatedByRegistration,
    std::optional<bool>* postAction) {
    if (!fs::exists(transaction)) return false;
    bool uninstalled = false;
    if (fs::exists(Owned(transaction, L"prepared"))) {
        if (!locatedByRegistration) throw std::runtime_error("SETUP_RECOVERY_IDENTITY_MISSING");
        auto state = ReadState(transaction, root, options);
        auto current = ReadRegistration(options.owner);
        if (current && (current.id != state.operation.id || !SamePath(root, current.root)))
            throw std::runtime_error("INSTALL_ID_MISMATCH");
        if (!fs::exists(Owned(transaction, L"committed"))) {
            StopManagedServices(state.operation);
            for (const auto& name : ReadLines(Owned(transaction, L"files.list"))) RestoreFile(root, transaction, name, &options);
            RestoreLinks(root, transaction, options);
            RestoreTransactionRegistration(state.before, state.operation);
            Log(L"Rolled back an unfinished setup transaction");
        } else if (state.uninstall) {
            if (state.removeData) VerifyDataPlan(transaction, options);
            if (current) RemoveRegistration(current);
            if (state.removeData) CompleteUninstallData(options);
            RemoveFile(Owned(root, UninstallerName));
            if (postAction) {
                if (fs::exists(Owned(transaction, L"post-action-selected"))) *postAction = true;
                else if (fs::exists(Owned(transaction, L"post-action-skipped"))) *postAction = false;
            }
            uninstalled = true;
            Log(L"Finished cleanup of a committed uninstall");
        }
    }
    Discard(root, transaction);
    return uninstalled;
}
}

void RemoveSetupTree(const fs::path& root, const fs::path& directory) {
    Owned(root, directory.lexically_relative(root).wstring());
    if (!fs::exists(directory)) return;
    for (const auto& entry : fs::recursive_directory_iterator(directory))
        Owned(root, entry.path().lexically_relative(root).wstring());
    fs::remove_all(directory);
}
bool HasPendingTransaction(const Options& options) {
    auto root = fs::path(options.root);
    return SamePath(root, PendingRoot(options.owner)) || fs::exists(Owned(root, TransactionDirectory))
        || fs::exists(Owned(root, InstallBackup)) || fs::exists(Owned(root, UninstallBackup));
}
std::wstring FindInterruptedInstallation(const Options& options) {
    auto pending = PendingRoot(options.owner);
    if (!pending.empty()) return pending;
    auto registered = ReadRegistration(options.owner);
    if (!registered) return {};
    try {
        auto recovery = options;
        recovery.root = ValidateRoot(registered.root);
        if (HasPendingTransaction(recovery)) return recovery.root;
    } catch (const std::exception&) { Log(L"Ignored invalid recovery directory in install registration"); }
    return {};
}
void CloseApplicationForRecovery(const Options& options) {
    const auto pending = PendingRoot(options.owner);
    const auto registered = ReadRegistration(options.owner);
    const bool owned = SamePath(options.root, pending) || (registered && SamePath(options.root, registered.root));
    if (!options.onLocks && !options.worker && (options.inUse == InUsePolicy::Force || options.inUse == InUsePolicy::Close))
        CloseApplication(options, owned && options.inUse == InUsePolicy::Force);
    if (owned) UnlockFiles(options, {}, true);
}
bool RecoverPendingTransaction(const Options& options) {
    if (!HasPendingTransaction(options)) return false;
    auto transaction = Owned(options.root, TransactionDirectory);
    bool needsDataAccess = false, needsStartupAccess = false;
    if (SamePath(options.root, PendingRoot(options.owner)) && fs::exists(Owned(transaction, L"prepared"))) {
        auto state = ReadState(transaction, options.root, options);
        auto committed = fs::exists(Owned(transaction, L"committed"));
        if (committed && state.uninstall && state.removeData) {
            VerifyDataPlan(transaction, options);
            needsDataAccess = UninstallDataNeedsElevation(options);
        }
        if (state.before.systemStartup != state.operation.systemStartup && !CanWriteSystemStartup()) {
            auto actual = ReadRunStartup(options.owner, StartupRegistryScope::System);
            needsStartupAccess = committed ? state.uninstall && actual == state.before.systemStartup && !actual.empty() :
                actual == state.operation.systemStartup;
        }
    }
    if ((MachineInstall && !IsUserAnAdmin()) || !CanWrite(options.root) || needsDataAccess || needsStartupAccess) {
        RequireElevation(options);
        if (options.stage || IsUserAnAdmin()) throw std::runtime_error(Utf8(Text("Installer_DirectoryNotWritable")));
        auto arguments = L"--quiet --stage --recover --directory " + Quote(options.root) + L" --owner-sid " + Quote(options.owner);
        if (options.worker) arguments += L" --worker";
        else if (options.expectedSha256) arguments += L" --sha256 " + Quote(*options.expectedSha256);
        if (options.onLocks) arguments += L" --interactive-locks";
        if (options.worker) throw OperationError(ERROR_ELEVATION_REQUIRED, "RUN_INSTALLED_UNINSTALLER_AS_ADMIN");
        auto result = RunTrustedElevation(options, Self(), arguments + OperationArguments(options, false));
        if (result != 0) throw OperationError(result, Utf8(Text("Installer_Failed")));
        return !ReadRegistration(options.owner);
    }
    bool uninstalled = false;
    auto postAction = options.postAction;
    {
        ProductLease owner(options.owner);
        if (fs::is_directory(options.root)) {
            DirectoryLease directory(options.root);
            CloseApplicationForRecovery(options);
            uninstalled = RecoverTransactions(options, &postAction);
        } else if (SamePath(options.root, PendingRoot(options.owner))) {
            SetPendingRoot(options.owner, L"");
        }
        if (uninstalled && fs::is_directory(options.root) && fs::is_empty(options.root)) fs::remove(options.root);
    }
    if (uninstalled && options.afterUninstall) options.afterUninstall(options.root, postAction);
    return uninstalled;
}
bool RecoverTransactions(const Options& options, std::optional<bool>* postAction) {
    auto root = fs::path(options.root);
    auto pending = PendingRoot(options.owner);
    if (!pending.empty() && !SamePath(root, pending)) throw std::runtime_error("SETUP_RECOVERY_DIRECTORY_MISMATCH");
    RemoveSetupTree(root, Owned(root, CleanupDirectory));
    bool uninstalled = Resolve(root, Owned(root, TransactionDirectory), options, !pending.empty(), postAction);
    RecoverLegacyInstall(root, Owned(root, InstallBackup), options);
    uninstalled = RecoverLegacyUninstall(root, Owned(root, UninstallBackup), options) || uninstalled;
    RemoveSetupTree(root, Owned(root, L"._install_staging"));
    if (!pending.empty()) SetPendingRoot(options.owner, L"");
    return uninstalled;
}
void ApplyTransaction(const Options& options, const Record& before, const Record& operation,
    const std::vector<std::wstring>& files, const std::vector<std::wstring>& shortcuts,
    bool uninstall, const std::function<void()>& apply) {
    auto root = fs::path(options.root);
    auto transaction = Owned(root, TransactionDirectory);
    if (fs::exists(transaction) || !PendingRoot(options.owner).empty()) throw std::runtime_error("SETUP_RECOVERY_REQUIRED");
    SetPendingRoot(options.owner, root.wstring());
    try {
        fs::create_directory(transaction);
        SaveState(transaction, {before, operation, uninstall, uninstall && !options.keepData});
        WriteLines(transaction / L"files.list", files);
        for (const auto& name : files) {
            CheckCancelled(options);
            auto source = TransactionFile(root, name);
            if (!fs::exists(source)) continue;
            if (!fs::is_regular_file(source)) throw std::runtime_error("TRANSACTION_TARGET_IS_DIRECTORY");
            auto backup = Owned(transaction / L"files", name);
            fs::create_directories(backup.parent_path());
            CopyDurably(source, backup, before ? &options : nullptr);
        }
        auto locations = InstallShortcuts(options);
        std::vector<std::wstring> links;
        for (const auto& shortcut : shortcuts) {
            if (shortcut.empty()) continue;
            bool desktop = SamePath(shortcut, locations.desktop);
            if (!desktop && !SamePath(shortcut, locations.menu)) throw std::runtime_error("INVALID_TRANSACTION_SHORTCUT");
            links.push_back((desktop ? L"D=" : L"M=") + shortcut);
            if (fs::exists(shortcut)) CopyDurably(shortcut, transaction / (desktop ? L"desktop.lnk" : L"menu.lnk"));
        }
        WriteLines(transaction / L"links", links);
        if (uninstall && !options.keepData) WriteLines(transaction / L"data.list", UninstallDataPlan(options));
        if (uninstall && options.postAction.has_value())
            Mark(transaction, *options.postAction ? L"post-action-selected" : L"post-action-skipped");
        Mark(transaction, L"prepared");
        apply();
        Mark(transaction, L"committed");
    } catch (...) {
        auto failure = std::current_exception();
        auto recovery = options;
        recovery.cancellation.reset();
        recovery.cancelFile.clear();
        RecoverTransactions(recovery);
        std::rethrow_exception(failure);
    }
    if (options.checkpoint) options.checkpoint(uninstall ? "uninstall-committed" : "install-committed");
    RecoverTransactions(options);
}
}
