#include "Installation.h"
#include <sddl.h>
#include <bcrypt.h>
#include <set>
#include <algorithm>

namespace setup {
static void ValidateDataPath(const fs::path& directory, const fs::path& installation, DataKind kind) {
    auto data = directory.wstring();
    auto root = fs::absolute(installation).lexically_normal().make_preferred().wstring();
    if (!directory.is_absolute() || directory == directory.root_path() || _wcsicmp(data.c_str(), root.c_str()) == 0
        || (root.size() > data.size() && _wcsnicmp(root.c_str(), data.c_str(), data.size()) == 0 && root[data.size()] == L'\\'))
        throw std::runtime_error(Utf8(Text("Installer_UninstallDataUnsafe")));
    for (auto path = directory; path != path.root_path(); path = path.parent_path()) {
        DWORD attributes = GetFileAttributesW(path.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT))
            throw std::runtime_error(Utf8(Text("Installer_UninstallDataUnsafe")));
    }
    DWORD attributes = GetFileAttributesW(directory.c_str());
    if (attributes != INVALID_FILE_ATTRIBUTES && ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) != (kind == DataKind::Directory))
        throw std::runtime_error(Utf8(Text("Installer_UninstallDataUnsafe")));
}
static std::wstring DataMutexName(const fs::path& directory) {
    auto value = directory.wstring();
    int length = LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, value.c_str(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr, 0);
    Check(length > 0, "DataDirectoryCase");
    std::wstring upper(length, L'\0');
    Check(LCMapStringEx(LOCALE_NAME_INVARIANT, LCMAP_UPPERCASE, value.c_str(), static_cast<int>(value.size()), upper.data(), length, nullptr, nullptr, 0) == length, "DataDirectoryCase");
    auto input = Utf8(upper);
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    Check(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0, "DataHashProvider");
    unsigned char digest[32]{};
    auto result = BCryptHash(algorithm, nullptr, 0, reinterpret_cast<PUCHAR>(input.data()), static_cast<ULONG>(input.size()), digest, sizeof(digest));
    BCryptCloseAlgorithmProvider(algorithm, 0);
    Check(result == 0, "DataDirectoryHash");
    std::wstring name = DataMutexPrefix;
    constexpr wchar_t digits[] = L"0123456789ABCDEF";
    for (unsigned char byte : digest) { name += digits[byte >> 4]; name += digits[byte & 15]; }
    return name;
}
struct DataLease {
    Handle mutex;
    explicit DataLease(const fs::path& directory) : mutex(CreateMutexW(nullptr, FALSE, DataMutexName(directory).c_str())) {
        Check(mutex.value != nullptr, "DataDirectoryMutex");
        DWORD result = WaitForSingleObject(mutex.value, 20000);
        Check(result == WAIT_OBJECT_0 || result == WAIT_ABANDONED, "DataDirectoryBusy");
    }
    ~DataLease() { ReleaseMutex(mutex.value); }
};
static bool FileDataNeedsElevation(const fs::path& directory) {
    DWORD attributes = GetFileAttributesW(directory.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) return GetLastError() == ERROR_ACCESS_DENIED;
    if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) != 0) return !CanWrite(directory.parent_path());
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) == 0) return !CanWrite(directory.parent_path());
    return !CanWrite(directory);
}
static void DeleteDataTree(const fs::path& directory, bool recursive = true) {
    DWORD attributes = GetFileAttributesW(directory.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        DWORD error = GetLastError();
        Check(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND, "ReadApplicationData");
        return;
    }
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0) {
        Check(recursive, "ApplicationDataFileExpected");
        if ((attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0)
            for (const auto& entry : fs::directory_iterator(directory)) DeleteDataTree(entry.path());
    }
    if ((attributes & FILE_ATTRIBUTE_READONLY) != 0 && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0)
        Check(SetFileAttributesW(directory.c_str(), attributes & ~FILE_ATTRIBUTE_READONLY) != 0, "WritableApplicationData");
    Check(((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 ? RemoveDirectoryW(directory.c_str()) : DeleteFileW(directory.c_str())) != 0, "DeleteApplicationData");
}
static void CheckDataDeletion(const Options& options, const fs::path& directory,
    std::vector<std::unique_ptr<Handle>>& handles, bool committed) {
    DWORD attributes = GetFileAttributesW(directory.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) {
        DWORD error = GetLastError();
        Check(error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND, "ReadApplicationData");
        return;
    }
    DWORD access = DELETE | FILE_READ_ATTRIBUTES;
    if ((attributes & FILE_ATTRIBUTE_READONLY) != 0 && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0) access |= FILE_WRITE_ATTRIBUTES;
    auto handle = std::make_unique<Handle>(CreateFileW(directory.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
        nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    if (handle->value == INVALID_HANDLE_VALUE && SharingConflict(GetLastError()) && (!committed || !options.onLocks)) {
        UnlockFiles(options, {directory}, false, access);
        handle->value = CreateFileW(directory.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
            nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    }
    Check(handle->value != INVALID_HANDLE_VALUE, "ApplicationDataInUse");
    handles.push_back(std::move(handle));
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0)
        for (const auto& entry : fs::directory_iterator(directory)) CheckDataDeletion(options, entry.path(), handles, committed);
}
static bool MissingData(LSTATUS status) {
    return status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND;
}
static LSTATUS OpenRegistryData(const Options& options, const DataTarget& target, Key& key, HKEY& hive, std::wstring& path) {
    hive = target.hive;
    path = hive == HKEY_CURRENT_USER ? UserPath(options.owner, target.path.c_str(), hive) : target.path;
    for (size_t end = 0; end != std::wstring::npos;) {
        end = path.find(L'\\', end + 1);
        Key component;
        auto status = RegOpenKeyExW(hive, path.substr(0, end).c_str(), REG_OPTION_OPEN_LINK,
            KEY_QUERY_VALUE | target.view, &component.value);
        if (status != ERROR_SUCCESS) return status;
        DWORD type = 0;
        status = RegQueryValueExW(component.value, L"SymbolicLinkValue", nullptr, &type, nullptr, nullptr);
        if (status == ERROR_SUCCESS && type == REG_LINK) return ERROR_INVALID_DATA;
        if (status != ERROR_SUCCESS && !MissingData(status)) return status;
    }
    REGSAM access = KEY_SET_VALUE;
    if (!target.value) access |= DELETE | KEY_ENUMERATE_SUB_KEYS | KEY_QUERY_VALUE;
    return RegOpenKeyExW(hive, path.c_str(), REG_OPTION_OPEN_LINK, access | target.view, &key.value);
}
static bool RegistryDataNeedsElevation(const Options& options, const DataTarget& target) {
    Key key;
    HKEY hive;
    std::wstring path;
    auto status = OpenRegistryData(options, target, key, hive, path);
    if (status == ERROR_ACCESS_DENIED) return true;
    Check(status == ERROR_SUCCESS || MissingData(status), "OpenApplicationRegistryData");
    return false;
}
static void DeleteRegistryData(const Options& options, const DataTarget& target) {
    HKEY hive;
    std::wstring path;
    {
        Key key;
        auto opened = OpenRegistryData(options, target, key, hive, path);
        if (MissingData(opened)) return;
        Check(opened == ERROR_SUCCESS, "OpenApplicationRegistryData");
        auto deleted = target.value ? RegDeleteValueW(key.value, target.value->c_str()) : RegDeleteTreeW(key.value, nullptr);
        Check(deleted == ERROR_SUCCESS || MissingData(deleted), "DeleteApplicationRegistryData");
        if (target.value) return;
    }
    auto deleted = RegDeleteKeyExW(hive, path.c_str(), target.view, 0);
    Check(deleted == ERROR_SUCCESS || MissingData(deleted), "DeleteApplicationRegistryKey");
}
bool UninstallDataNeedsElevation(const Options& options) {
    bool needsElevation = false;
    for (const auto& target : UninstallDataTargets(options)) {
        if (target.kind == DataKind::Registry) {
            if (RegistryDataNeedsElevation(options, target)) needsElevation = true;
        } else {
            ValidateDataPath(target.path, options.root, target.kind);
            if (FileDataNeedsElevation(target.path)) needsElevation = true;
        }
    }
    return needsElevation;
}
static std::vector<std::unique_ptr<DataLease>> LockData(const Options& options, const std::vector<DataTarget>& targets) {
    auto less = [](const std::wstring& a, const std::wstring& b) { return _wcsicmp(a.c_str(), b.c_str()) < 0; };
    std::set<std::wstring, decltype(less)> paths;
    for (const auto& target : targets) {
        if (target.kind == DataKind::Registry) continue;
        ValidateDataPath(target.path, options.root, target.kind);
        paths.insert(target.path);
    }
    std::vector<std::unique_ptr<DataLease>> leases;
    for (const auto& path : paths) leases.push_back(std::make_unique<DataLease>(path));
    return leases;
}
static void AddDataPaths(const fs::path& path, std::vector<fs::path>& paths) {
    DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES) return;
    paths.push_back(path);
    if ((attributes & FILE_ATTRIBUTE_DIRECTORY) != 0 && (attributes & FILE_ATTRIBUTE_REPARSE_POINT) == 0)
        for (const auto& entry : fs::directory_iterator(path)) AddDataPaths(entry.path(), paths);
}
static void CheckUninstallData(const Options& options, const std::vector<DataTarget>& targets, bool committed = false) {
    std::vector<std::unique_ptr<Handle>> handles;
    for (const auto& target : targets) {
        if (target.kind == DataKind::Registry) Check(!RegistryDataNeedsElevation(options, target), "ApplicationRegistryDataAccess");
        else {
            ValidateDataPath(target.path, options.root, target.kind);
            CheckDataDeletion(options, target.path, handles, committed);
        }
    }
}
void CompleteUninstallData(const Options& options) {
    auto targets = UninstallDataTargets(options);
    auto leases = LockData(options, targets);
    CheckUninstallData(options, targets, true);
    for (const auto& target : targets) {
        if (target.kind == DataKind::Registry) DeleteRegistryData(options, target);
        else {
            ValidateDataPath(target.path, options.root, target.kind);
            DeleteDataTree(target.path, target.kind == DataKind::Directory);
        }
    }
}
static std::array<unsigned char, 32> Hash(const fs::path& path) {
    Handle input(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_SEQUENTIAL_SCAN, nullptr));
    Check(input.value != INVALID_HANDLE_VALUE, "OpenUninstaller");
    return Sha256(input.value);
}
static constexpr auto WorkerPrefix = L"EricSoftInstaller-Worker-";
static fs::path UninstallWorkerDirectory() {
    if (!IsUserAnAdmin()) {
        auto folder = TemporaryDirectory() / L"uninstall" / Guid();
        fs::create_directories(folder);
        return folder;
    }
    auto programFiles = fs::path(Folder(FOLDERID_ProgramFiles));
    auto folder = Owned(programFiles, WorkerPrefix + Guid());
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    Check(ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)",
        SDDL_REVISION_1, &descriptor, nullptr) != 0, "UninstallWorkerSecurity");
    std::unique_ptr<void, decltype(&LocalFree)> security(descriptor, LocalFree);
    SECURITY_ATTRIBUTES attributes{sizeof(attributes), descriptor, FALSE};
    Check(CreateDirectoryW(folder.c_str(), &attributes) != 0, "CreateProtectedUninstallWorker");
    return folder;
}
static bool ProtectedWorker(const fs::path& worker) {
    auto folder = worker.parent_path();
    auto programFiles = fs::path(Folder(FOLDERID_ProgramFiles));
    const auto name = folder.filename().wstring();
    if (_wcsicmp(folder.parent_path().c_str(), programFiles.c_str()) != 0 ||
        !name.starts_with(WorkerPrefix) || name.size() != std::wstring_view(WorkerPrefix).size() + 32 ||
        name.find_first_not_of(L"0123456789abcdefABCDEF", std::wstring_view(WorkerPrefix).size()) != std::wstring::npos)
        return false;
    return Owned(programFiles, (folder.filename() / worker.filename()).wstring()) == worker;
}
static std::wstring UninstallArguments(const Options& options) {
    return L" --directory " + Quote(options.root) + L" --owner-sid " + Quote(options.owner)
        + (options.keepData ? L" --keep-data" : L" --remove-data") + (options.quiet ? L" --quiet" : L"");
}
static bool MatchesEmbeddedUninstaller(HANDLE image) {
    auto expected = Resource(102);
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(image, &size) || size.QuadPart != static_cast<LONGLONG>(expected.size())) return false;
    std::vector<unsigned char> actual(expected.size());
    DWORD read = 0;
    return expected.size() <= MAXDWORD && ReadFile(image, actual.data(), static_cast<DWORD>(actual.size()), &read, nullptr) &&
        read == expected.size() && actual == expected;
}
static DWORD StartUninstallWorker(const Options& options, const fs::path& installed, bool wait) {
    UnlockFiles(options, {installed}, false, GENERIC_READ);
    auto folder = UninstallWorkerDirectory();
    auto worker = folder / UninstallerName;
    {
        Handle image(CreateFileW(installed.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
            FILE_ATTRIBUTE_NORMAL, nullptr));
        Check(image.value != INVALID_HANDLE_VALUE, "OpenInstalledUninstaller");
        if (wait && IsUserAnAdmin() && !MatchesEmbeddedUninstaller(image.value) && !VerifyPublisher(installed.wstring(), image.value))
            throw OperationError(ERROR_INVALID_IMAGE_HASH, "UNINSTALLER_PUBLISHER_MISMATCH");
        Check(CopyFileW(installed.c_str(), worker.c_str(), TRUE) != 0, "CopyUninstallWorker");
    }
    auto parameters = L"--worker" + UninstallArguments(options);
    if (!wait) parameters += L" --parent " + std::to_wstring(GetCurrentProcessId());
    auto result = Run(worker.wstring(), parameters + OperationArguments(options, true), false, wait);
    if (wait) {
        std::error_code ignored;
        fs::remove(worker, ignored);
        fs::remove(folder, ignored);
    }
    return result;
}
DWORD RunRegisteredUninstall(const Options& requested) {
    auto options = requested;
    auto record = ReadRegistration(options.owner);
    if (!record) throw OperationError(ERROR_UNKNOWN_PRODUCT, "INSTALL_REGISTRATION_MISMATCH");
    if (options.root.empty()) options.root = record.root;
    options.root = ValidateRoot(options.root);
    auto installed = Find(options.root, options.owner);
    if (!installed) throw OperationError(ERROR_UNKNOWN_PRODUCT, "INSTALL_REGISTRATION_MISMATCH");
    if (!IsUserAnAdmin() && (MachineInstall || !CanWrite(options.root) ||
        (!installed.systemStartup.empty() && !CanWriteSystemStartup()) || (!options.keepData && UninstallDataNeedsElevation(options))))
        return RunTrustedElevation(options, Self(), L"--uninstall" + UninstallArguments(options) + OperationArguments(options, false));
    return StartUninstallWorker(options, Owned(options.root, UninstallerName), true);
}
bool PrepareUninstallWorker(const Options& options) {
    auto record = Find(options.root, options.owner);
    if (!record && !HasPendingTransaction(options)) throw std::runtime_error("INSTALL_REGISTRATION_MISMATCH");
    auto installed = Owned(options.root, UninstallerName);
    bool atInstalledPath = _wcsicmp(Self().c_str(), installed.c_str()) == 0;
    if (options.worker) {
        if (atInstalledPath) throw std::runtime_error("UNINSTALL_WORKER_MUST_BE_TEMPORARY");
        if (IsUserAnAdmin()) {
            auto worker = fs::path(Self());
            if (!ProtectedWorker(worker)) throw OperationError(ERROR_ACCESS_DENIED, "UNINSTALL_WORKER_MUST_BE_PROTECTED");
            MoveFileExW(worker.c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
            MoveFileExW(worker.parent_path().c_str(), nullptr, MOVEFILE_DELAY_UNTIL_REBOOT);
        }
        if (options.parent) {
            Handle parent(OpenProcess(SYNCHRONIZE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, options.parent));
            if (parent.value != nullptr) {
                if (WaitForSingleObject(parent.value, 0) == WAIT_TIMEOUT) {
                    wchar_t path[32768]{};
                    DWORD count = 32768;
                    if (QueryFullProcessImageNameW(parent.value, 0, path, &count))
                        Check(_wcsicmp(path, installed.c_str()) == 0, "UninstallParentIdentity");
                    else
                        Check(WaitForSingleObject(parent.value, 0) == WAIT_OBJECT_0, "UninstallParentIdentity");
                }
                Check(WaitForSingleObject(parent.value, 15000) == WAIT_OBJECT_0, "UninstallParentExit");
            }
        }
        UnlockFiles(options, {installed}, false, GENERIC_READ);
        if (Hash(installed) != Hash(Self())) throw std::runtime_error("UNINSTALLER_IDENTITY_MISMATCH");
        return true;
    }
    if (!atInstalledPath) throw std::runtime_error("UNINSTALLER_LOCATION_MISMATCH");
    if (!IsUserAnAdmin() && (MachineInstall || !CanWrite(options.root) ||
        (!record.systemStartup.empty() && !CanWriteSystemStartup()) ||
        (options.quiet && !options.keepData && UninstallDataNeedsElevation(options)))) {
        RunTrustedElevation(options, installed.wstring(), UninstallArguments(options) + OperationArguments(options, false), false);
        return false;
    }
    StartUninstallWorker(options, installed, false);
    Log(L"Uninstall handed off to temporary worker");
    return false;
}
static std::set<fs::path> UninstallRegisteredFiles(Options& options, const fs::path& root) {
    std::set<fs::path> directories;
    DirectoryLease lease(root);
    if (RecoverTransactions(options, &options.postAction)) return directories;
    if (fs::exists(Owned(root, L"._update_backup"))) throw std::runtime_error("INSTALL_RECOVERY_REQUIRED");
    auto record = Find(options.root, options.owner);
    if (!record) throw std::runtime_error("INSTALL_REGISTRATION_MISMATCH");
    auto installed = Owned(root, UninstallerName);
    UnlockFiles(options, {installed}, false, GENERIC_READ);
    if (Hash(installed) != Hash(Self())) throw std::runtime_error("UNINSTALLER_IDENTITY_MISMATCH");
    auto manifest = Owned(root, Manifest);
    UnlockFiles(options, {manifest}, false, GENERIC_READ);
    auto files = ReadLines(manifest);
    std::vector<fs::path> installedPaths{manifest, Owned(root, UninstallerName)};
    for (const auto& name : files) {
        auto path = Owned(root, name);
        auto top = fs::path(name).begin()->wstring();
        if (top.starts_with(L"._") || _wcsicmp(top.c_str(), UninstallerName) == 0)
            throw std::runtime_error("UNINSTALL_INVALID_MANIFEST");
        installedPaths.push_back(path);
        for (auto directory = path.parent_path(); directory != root; directory = directory.parent_path()) directories.insert(directory);
    }
    files.push_back(Manifest);
    auto executable = (root / MainExecutable).wstring();
    auto locations = InstallShortcuts(options);
    auto operation = record;
    operation.startup.clear();
    operation.systemStartup.clear();
    operation.managed.clear();
    std::vector<std::wstring> shortcuts;
    for (const auto& [registered, expected] : {std::pair{record.desktop, locations.desktop}, std::pair{record.menu, locations.menu}}) {
        if (!registered.empty() && _wcsicmp(registered.c_str(), expected.c_str()) == 0 && ShortcutTargets(registered, executable))
            shortcuts.push_back(registered);
    }
    Log(L"Uninstall start root=" + options.root + L" id=" + record.id);
    std::vector<std::unique_ptr<DataLease>> dataLeases;
    std::vector<DataTarget> dataTargets;
    if (!options.keepData) {
        dataTargets = UninstallDataTargets(options);
        dataLeases = LockData(options, dataTargets);
        for (const auto& target : dataTargets)
            if (target.kind != DataKind::Registry) AddDataPaths(target.path, installedPaths);
    }
    if (!options.onLocks && (options.inUse == InUsePolicy::Force || options.inUse == InUsePolicy::Close))
        StopManagedServices(record);
    UnlockFiles(options, installedPaths, true);
    CheckUninstallData(options, dataTargets);
    ApplyTransaction(options, record, operation, files, shortcuts, true, [&] {
        for (const auto& name : files) {
            CheckCancelled(options);
            auto path = Owned(root, name);
            if (fs::is_regular_file(path)) RemoveInstalledFile(options, path);
        }
        for (const auto& shortcut : shortcuts) {
            CheckCancelled(options);
            if (ShortcutTargets(shortcut, executable))
                Check(DeleteFileW(shortcut.c_str()) != 0, "DeleteShortcut");
        }
        if (options.checkpoint) options.checkpoint("uninstall-files-staged");
        CheckCancelled(options);
        RemoveRegistration(record);
        if (options.checkpoint) options.checkpoint("uninstall-registration-removed");
    });
    return directories;
}
void Uninstall(const Options& requested) {
    Options options = requested;
    options.root = ValidateRoot(options.root);
    auto root = fs::path(options.root);
    CheckCancelled(options);
    auto registration = ReadRegistration(options.owner);
    if ((MachineInstall && !IsUserAnAdmin()) || !CanWrite(root) || (!registration.systemStartup.empty() && !CanWriteSystemStartup()) ||
        (!options.keepData && UninstallDataNeedsElevation(options))) {
        RequireElevation(options);
        throw OperationError(ERROR_ELEVATION_REQUIRED, "RUN_INSTALLED_UNINSTALLER_AS_ADMIN");
    }
    {
        ProductLease owner(options.owner);
        auto directories = UninstallRegisteredFiles(options, root);
        std::vector<fs::path> sorted(directories.begin(), directories.end());
        std::sort(sorted.begin(), sorted.end(), [](const auto& a, const auto& b) { return a.wstring().size() > b.wstring().size(); });
        for (const auto& directory : sorted) if (fs::is_directory(directory) && fs::is_empty(directory)) fs::remove(directory);
        if (fs::is_empty(root)) fs::remove(root);
    }
    Log(options.keepData ? L"Uninstall complete; data retained" : L"Uninstall complete; data removed");
    if (options.afterUninstall) options.afterUninstall(options.root, options.postAction);
}
}
