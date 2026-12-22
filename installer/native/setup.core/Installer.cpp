#include "Installation.h"
#include <compressapi.h>
#include <shlobj.h>
#include <set>
#include <algorithm>
#include <limits>
#include <cstddef>
#include <cstdint>
#include <bit>

namespace setup {
struct CaseLess { bool operator()(const std::wstring& a, const std::wstring& b) const { return _wcsicmp(a.c_str(), b.c_str()) < 0; } };
struct RootCleanup {
    fs::path root;
    bool created;
    ~RootCleanup() {
        try {
            if (!created || !fs::exists(root)) return;
            std::vector<fs::path> directories;
            for (const auto& entry : fs::recursive_directory_iterator(root)) if (entry.is_directory()) { Owned(root, fs::relative(entry.path(), root).wstring()); directories.push_back(entry.path()); }
            std::sort(directories.begin(), directories.end(), [](const auto& a, const auto& b) { return a.wstring().size() > b.wstring().size(); });
            for (const auto& directory : directories) if (fs::is_empty(directory)) fs::remove(directory);
            if (fs::is_empty(root)) fs::remove(root);
        } catch (...) {}
    }
};
static fs::path PayloadPath(const fs::path& root, const std::wstring& relative) {
    auto path = Owned(root, relative);
    auto top = fs::path(relative).begin()->wstring();
    if (top.rfind(L"._", 0) == 0 || top.rfind(L".migration-", 0) == 0 || _wcsicmp(top.c_str(), UninstallerName) == 0) throw std::runtime_error("RESERVED_INSTALL_PATH");
    return path;
}
// Keep the little-endian layout and chunk size in sync with PayloadArchive.cs.
static constexpr DWORD PayloadChunkSize = 1024 * 1024;
static constexpr std::array<char, 8> PayloadMagic{'E', 'S', 'I', 'P', 'K', 'G', '0', '1'};

struct PayloadReader {
    Handle file;
    std::uint64_t cursor = 0;
    std::uint64_t end = 0;

    bool ReadAt(std::uint64_t offset, void* buffer, DWORD count) {
        LARGE_INTEGER position{};
        position.QuadPart = static_cast<LONGLONG>(offset);
        DWORD read = 0;
        return SetFilePointerEx(file.value, position, nullptr, FILE_BEGIN) &&
            ReadFile(file.value, buffer, count, &read, nullptr) && read == count;
    }

    std::uint64_t PackageEnd(std::uint64_t size) {
        IMAGE_DOS_HEADER dos{};
        if (!ReadAt(0, &dos, sizeof(dos)) || dos.e_magic != IMAGE_DOS_SIGNATURE || dos.e_lfanew < 0)
            return size;
        auto peOffset = static_cast<std::uint64_t>(dos.e_lfanew);
        DWORD signature = 0;
        if (!ReadAt(peOffset, &signature, sizeof(signature)) || signature != IMAGE_NT_SIGNATURE)
            return size;
        auto optional = peOffset + sizeof(signature) + sizeof(IMAGE_FILE_HEADER);
        WORD magic = 0;
        if (!ReadAt(optional, &magic, sizeof(magic))) return size;
        size_t directoryOffset = magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC ? offsetof(IMAGE_OPTIONAL_HEADER64, DataDirectory) :
            magic == IMAGE_NT_OPTIONAL_HDR32_MAGIC ? offsetof(IMAGE_OPTIONAL_HEADER32, DataDirectory) : 0;
        if (!directoryOffset) return size;
        IMAGE_DATA_DIRECTORY certificate{};
        auto address = optional + directoryOffset + IMAGE_DIRECTORY_ENTRY_SECURITY * sizeof(certificate);
        if (!ReadAt(address, &certificate, sizeof(certificate)) || !certificate.VirtualAddress || !certificate.Size) return size;
        if (certificate.VirtualAddress <= address || static_cast<std::uint64_t>(certificate.VirtualAddress) + certificate.Size != size)
            throw OperationError(ERROR_INVALID_DATA, "INVALID_SETUP_CERTIFICATE_TABLE");
        return certificate.VirtualAddress;
    }

    explicit PayloadReader(const std::wstring& path) : file(CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr)) {
        Check(file.value != INVALID_HANDLE_VALUE, "OpenPackage");
        LARGE_INTEGER size{};
        Check(GetFileSizeEx(file.value, &size) != 0, "GetPackageSize");
        auto packageEnd = PackageEnd(static_cast<std::uint64_t>(size.QuadPart));
        constexpr auto footerSize = 2 * sizeof(std::uint64_t) + PayloadMagic.size();
        if (packageEnd < footerSize) throw std::runtime_error("PAYLOAD_INVALID_FOOTER");
        auto footer = packageEnd - footerSize;
        std::uint64_t start = 0, length = 0;
        std::array<char, PayloadMagic.size()> magic{};
        if (!ReadAt(footer, &start, sizeof(start)) ||
            !ReadAt(footer + sizeof(start), &length, sizeof(length)) ||
            !ReadAt(footer + sizeof(start) + sizeof(length), magic.data(), static_cast<DWORD>(magic.size())) ||
            magic != PayloadMagic || !start || start > footer || length > footer - start || footer - start - length > 7)
            throw std::runtime_error("PAYLOAD_INVALID_FOOTER");
        cursor = start;
        end = start + length;
    }

    void Skip(std::uint64_t count) {
        if (count > end - cursor) throw std::runtime_error("PAYLOAD_TRUNCATED");
        cursor += count;
    }

    void Read(void* buffer, DWORD count) {
        auto position = cursor;
        Skip(count);
        Check(ReadAt(position, buffer, count), "ReadPayload");
    }

    template<class T> T ReadValue() {
        T value{};
        Read(&value, sizeof(value));
        return value;
    }
};

struct PayloadEntry {
    std::wstring relative;
    std::uint64_t size = 0, start = 0, end = 0;
    std::array<unsigned char, 32> digest{};
};

struct PayloadDecoder {
    DECOMPRESSOR_HANDLE handle = nullptr;
    std::vector<unsigned char> input = std::vector<unsigned char>(PayloadChunkSize);
    std::vector<unsigned char> output = std::vector<unsigned char>(PayloadChunkSize);

    PayloadDecoder() {
        Check(CreateDecompressor(COMPRESS_ALGORITHM_XPRESS_HUFF, nullptr, &handle) != 0, "CreatePayloadDecompressor");
    }

    ~PayloadDecoder() { CloseDecompressor(handle); }

    void Write(const Options& options, PayloadReader& archive, const PayloadEntry& entry, HANDLE file) {
        archive.cursor = entry.start;
        archive.end = entry.end;
        for (auto remaining = entry.size; remaining != 0;) {
            CheckCancelled(options);
            auto expected = static_cast<DWORD>(std::min<std::uint64_t>(remaining, PayloadChunkSize));
            auto stored = archive.ReadValue<DWORD>();
            if (!stored || stored > expected) throw std::runtime_error("PAYLOAD_INVALID_CHUNK");
            archive.Read(input.data(), stored);
            const auto* bytes = input.data();
            if (stored < expected) {
                SIZE_T decoded = 0;
                Check(Decompress(handle, input.data(), stored, output.data(), expected, &decoded) != 0 &&
                    decoded == expected, "DecompressPayload");
                bytes = output.data();
            }
            DWORD written = 0;
            Check(WriteFile(file, bytes, expected, &written, nullptr) && written == expected, "WritePayload");
            remaining -= expected;
        }
        if (archive.cursor != archive.end) throw std::runtime_error("PAYLOAD_INVALID_FILE_LENGTH");
        LARGE_INTEGER start{};
        Check(SetFilePointerEx(file, start, nullptr, FILE_BEGIN) != 0, "RewindPayloadFile");
        if (Sha256(file) != entry.digest) throw std::runtime_error("PAYLOAD_HASH_MISMATCH");
        CheckCancelled(options);
        Check(FlushFileBuffers(file) != 0, "FlushPayload");
    }
};

static void CheckFreeSpace(const fs::path& path, std::uint64_t bytes) {
    ULARGE_INTEGER available{};
    Check(GetDiskFreeSpaceExW(path.c_str(), &available, nullptr, nullptr) != 0, "ReadSetupFreeDiskSpace");
    if (available.QuadPart < bytes)
        throw OperationError(ERROR_DISK_FULL, "SETUP_INSUFFICIENT_DISK_SPACE");
}
static void CheckWindowsBuild() {
    if (!MinimumWindowsBuild) return;
    using GetVersion = LONG (WINAPI*)(OSVERSIONINFOW*);
    auto address = GetProcAddress(GetModuleHandleW(L"ntdll.dll"), "RtlGetVersion");
    OSVERSIONINFOW version{sizeof(version)};
    if (!address || std::bit_cast<GetVersion>(address)(&version) < 0 || version.dwBuildNumber < MinimumWindowsBuild)
        throw OperationError(ERROR_OLD_WIN_VERSION, "SETUP_UNSUPPORTED_WINDOWS_VERSION");
}
static bool HasPrerequisite(const PrerequisiteSetting& requirement) {
    for (auto view : {KEY_WOW64_64KEY, KEY_WOW64_32KEY}) {
        Key key;
        if (RegOpenKeyExW(HKEY_LOCAL_MACHINE, requirement.key, 0, KEY_QUERY_VALUE | view, &key.value) != ERROR_SUCCESS)
            continue;
        if (!*requirement.value || RegQueryValueExW(key.value, requirement.value, nullptr, nullptr, nullptr, nullptr) == ERROR_SUCCESS)
            return true;
    }
    return false;
}
static void CheckPrerequisites(const Options& options, const fs::path& staging) {
    for (const auto& requirement : Prerequisites) {
        CheckCancelled(options);
        if (HasPrerequisite(requirement)) continue;
        if (!*requirement.package) throw OperationError(ERROR_INSTALL_FAILURE,
            "SETUP_MISSING_PREREQUISITE " + Utf8(requirement.name));
        auto binary = Owned(staging, requirement.package);
        Handle image(CreateFileW(binary.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
        if (image.value == INVALID_HANDLE_VALUE || !VerifySha256(image.value, requirement.sha256))
            throw OperationError(ERROR_INVALID_IMAGE_HASH, "SETUP_PREREQUISITE_CHECKSUM_MISMATCH");
        Log(L"Installing prerequisite " + std::wstring(requirement.name));
        auto result = Run(binary.wstring(), requirement.arguments, false);
        if (result == ERROR_SUCCESS_REBOOT_REQUIRED || result == ERROR_SUCCESS_REBOOT_INITIATED)
            throw OperationError(ERROR_INSTALL_SUSPEND, "SETUP_RETRY_AFTER_PREREQUISITE_RESTART");
        if (result || !HasPrerequisite(requirement))
            throw OperationError(ERROR_INSTALL_FAILURE, "SETUP_PREREQUISITE_FAILED " + Utf8(requirement.name));
    }
}
static std::vector<std::wstring> Extract(const Options& options, const std::wstring& package, const fs::path& staging,
    std::uint64_t backupBytes = 0) {
    PayloadReader archive(package);
    auto count = archive.ReadValue<std::uint32_t>();
    if (count > 100000) throw std::runtime_error("PAYLOAD_TOO_MANY_FILES");
    std::vector<PayloadEntry> entries;
    entries.reserve(count);
    std::set<std::wstring, CaseLess> names;
    std::uint64_t total = 0;
    for (std::uint32_t i = 0; i < count; ++i) {
        CheckCancelled(options);
        auto length = archive.ReadValue<DWORD>();
        if (!length || length > 32767) throw std::runtime_error("PAYLOAD_INVALID_FILENAME");
        PayloadEntry entry;
        entry.size = archive.ReadValue<std::uint64_t>();
        auto stored = archive.ReadValue<std::uint64_t>();
        if (entry.size > 4ull * 1024 * 1024 * 1024 || total > 8ull * 1024 * 1024 * 1024 - entry.size)
            throw std::runtime_error("PAYLOAD_TOO_LARGE");
        total += entry.size;
        archive.Read(entry.digest.data(), static_cast<DWORD>(entry.digest.size()));
        std::string name(length, 0);
        archive.Read(name.data(), length);
        if (name.find('\0') != std::string::npos) throw std::runtime_error("PAYLOAD_INVALID_FILENAME");
        auto relative = Wide(name);
        std::replace(relative.begin(), relative.end(), L'/', L'\\');
        auto target = PayloadPath(staging, relative);
        entry.relative = target.lexically_relative(staging).wstring();
        if (!names.insert(entry.relative).second) throw std::runtime_error("PAYLOAD_DUPLICATE_ENTRY");
        entry.start = archive.cursor;
        archive.Skip(stored);
        entry.end = archive.cursor;
        entries.push_back(std::move(entry));
    }
    if (archive.cursor != archive.end) throw std::runtime_error("PAYLOAD_INVALID_LENGTH");
    if (!names.contains(MainExecutable)) throw std::runtime_error("PACKAGE_MISSING_MAIN");
    CheckFreeSpace(staging, total + backupBytes);

    PayloadDecoder decoder;
    std::vector<std::wstring> files;
    for (const auto& entry : entries) {
        CheckCancelled(options);
        const auto& relative = entry.relative;
        if (options.components) {
            auto top = fs::path(relative).begin()->wstring();
            auto component = std::ranges::find_if(Components, [&](const auto& entry) { return _wcsicmp(top.c_str(), entry.directory) == 0; });
            if (component != Components.end() && !ComponentSelected(*options.components, component->id)) continue;
        }
        auto target = PayloadPath(staging, relative);
        fs::create_directories(target.parent_path());
        Handle output(CreateFileW(target.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
        Check(output.value != INVALID_HANDLE_VALUE, "CreatePayloadFile");
        decoder.Write(options, archive, entry, output.value);
        files.push_back(relative);
    }
    return files;
}
static void SafeRemoveTree(const fs::path& root, const fs::path& path) {
    if (!fs::exists(path)) return;
    Owned(root, fs::relative(path, root).wstring());
    for (const auto& entry : fs::recursive_directory_iterator(path)) Owned(root, fs::relative(entry.path(), root).wstring());
    fs::remove_all(path);
}
static void Append(const fs::path& journal, const std::wstring& line) {
    Handle output(CreateFileW(journal.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr));
    Check(output.value != INVALID_HANDLE_VALUE, "OpenJournal");
    std::string bytes = Utf8(line) + "\n";
    DWORD written = 0;
    Check(WriteFile(output.value, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) != 0 && written == bytes.size(), "WriteJournal");
    Check(FlushFileBuffers(output.value) != 0, "FlushJournal");
}
static void Recover(const fs::path& root, const fs::path& backup) {
    auto journal = ReadLines(backup / L"journal");
    if (std::find(journal.begin(), journal.end(), L"COMMIT") != journal.end()) return;
    for (const auto& line : journal) {
        if (line.size() < 3 || line[1] != L'\t' || (line[0] != L'B' && line[0] != L'I')) throw std::runtime_error("INVALID_INSTALL_JOURNAL");
        Owned(root, line.substr(2));
    }
    for (auto i = journal.rbegin(); i != journal.rend(); ++i) {
        auto relative = i->substr(2);
        auto target = Owned(root, relative);
        if ((*i)[0] == L'I') { if (fs::exists(target)) fs::remove(target); }
        else {
            auto original = Owned(backup / L"files", relative);
            if (fs::exists(original)) {
                fs::create_directories(target.parent_path());
                Check(CopyFileW(original.c_str(), target.c_str(), FALSE) != 0, "RestoreBackup");
            }
        }
    }
    Log(L"Recovered incomplete installation");
}
static void Prepare(const fs::path& root, const fs::path& staging, const fs::path& backup) {
    if (fs::exists(backup)) { Recover(root, backup); SafeRemoveTree(root, backup); }
    SafeRemoveTree(root, staging);
    fs::create_directory(staging);
}
static void Apply(const Options& options, const fs::path& root, const fs::path& staging, const fs::path& backup, const std::vector<std::wstring>& incoming, const std::vector<std::wstring>& previous, const std::function<void(const std::function<void()>&)>& finalize = {}) {
    fs::create_directories(backup / L"files");
    WriteLines(backup / L"journal", {});
    std::set<std::wstring, CaseLess> affected(previous.begin(), previous.end());
    affected.insert(incoming.begin(), incoming.end());
    for (const auto& relative : affected) {
        CheckCancelled(options);
        auto source = Owned(root, relative);
        if (!fs::exists(source)) continue;
        if (!fs::is_regular_file(source)) throw std::runtime_error("INSTALL_TARGET_IS_DIRECTORY");
        auto target = Owned(backup / L"files", relative);
        fs::create_directories(target.parent_path());
        Append(backup / L"journal", L"B\t" + relative);
        Check(MoveFileExW(source.c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH) != 0, "BackupInstalledFile");
    }
    for (const auto& relative : incoming) {
        CheckCancelled(options);
        auto target = Owned(root, relative);
        fs::create_directories(target.parent_path());
        Append(backup / L"journal", L"I\t" + relative);
        Check(MoveFileExW((staging / relative).c_str(), target.c_str(), MOVEFILE_WRITE_THROUGH) != 0, "InstallPayloadFile");
    }
    CheckCancelled(options);
    auto commit = [&] { Append(backup / L"journal", L"COMMIT"); };
    if (finalize) finalize(commit);
    else commit();
}
static void Cleanup(const fs::path& root, const fs::path& staging, const fs::path& backup, bool failed) {
    if (failed && fs::exists(backup)) Recover(root, backup);
    SafeRemoveTree(root, staging);
    SafeRemoveTree(root, backup);
}
static Record NewRegistration(const Options& options, const Record& previous, const fs::path& source,
    const std::vector<std::wstring>& files, const std::wstring& version) {
    Record record = previous;
    record.root = options.root;
    record.owner = options.owner;
    if (!record) {
        if (options.owner != Sid() && (!options.stage || IsUserAnAdmin() == FALSE)) throw std::runtime_error("INSTALL_USER_MISMATCH");
        record.id = Guid();
        SYSTEMTIME date{};
        GetLocalTime(&date);
        wchar_t value[9]{};
        swprintf_s(value, L"%04u%02u%02u", date.wYear, date.wMonth, date.wDay);
        record.date = value;
    }
    auto locations = InstallShortcuts(options);
    record.menu = (options.update ? !previous.menu.empty() : options.menu) ? locations.menu : L"";
    bool desktop = options.repair ? !previous.desktop.empty() : options.update ? fs::is_regular_file(locations.desktop) : options.desktop;
    record.desktop = desktop ? locations.desktop : L"";
    record.version = version;
    unsigned long long size = 0;
    for (const auto& file : files) size += fs::file_size(Owned(source, file));
    record.size = static_cast<DWORD>(std::min<unsigned long long>(size / 1024, MAXDWORD));
    return record;
}
static bool RemoveDesktopShortcut(const Options& options, const Record& previous, const Record& next) {
    auto desktop = InstallShortcuts(options).desktop;
    return !options.update && !previous.desktop.empty() && previous.desktop != next.desktop
        && _wcsicmp(previous.desktop.c_str(), desktop.c_str()) == 0
        && ShortcutTargets(previous.desktop, (fs::path(options.root) / MainExecutable).wstring());
}
static bool StartupEnabled(const Options& options, const Record& previous) {
    return options.startupScope != StartupRegistryScope::Off && StartupMode != StartupPolicy::Disabled &&
        (StartupMode == StartupPolicy::Required || options.startup.value_or(previous ?
            !previous.startup.empty() || !previous.systemStartup.empty() : StartupMode == StartupPolicy::Checked));
}
static bool StartupNeedsElevation(const Options& options) {
    auto previous = ReadRegistration(options.owner);
    if (!previous) {
        previous.root = options.root;
        previous.owner = options.owner;
        previous.startupScope = options.startupScope;
        ReadOwnedStartup(previous);
    }
    const bool systemStartup = !previous.systemStartup.empty() ||
        (options.startupScope == StartupRegistryScope::System && StartupEnabled(options, previous) &&
            !ConfiguredStartupTarget(options.root).empty());
    return systemStartup && !CanWriteSystemStartup();
}
static void PrepareStartup(const Options& options, Record& previous, Record& next) {
    auto root = fs::path(options.root);
    if (!previous) {
        previous.root = options.root;
        previous.owner = options.owner;
        previous.startupScope = options.startupScope;
        ReadOwnedStartup(previous);
    }
    next.startupScope = options.startupScope;
    next.startupTarget.clear();
    next.startup.clear();
    next.systemStartup.clear();
    auto target = ConfiguredStartupTarget(root);
    bool enable = !target.empty() && StartupEnabled(options, previous);
    if (options.startup.value_or(false) && !enable) throw std::runtime_error("STARTUP_TARGET_UNAVAILABLE");
    if (!enable) return;
    auto actual = ReadRunStartup(options.owner, options.startupScope);
    auto system = options.startupScope == StartupRegistryScope::System;
    const auto& owned = system ? previous.systemStartup : previous.startup;
    if (!actual.empty() && actual != owned) throw std::runtime_error(Utf8(Text("Installer_StartupConflict")));
    auto& command = system ? next.systemStartup : next.startup;
    if (!system && previous && previous.startupScope == options.startupScope && !owned.empty() && previous.startupTarget.empty() &&
        StartupMode != StartupPolicy::Required && !options.startup.has_value()) {
        command = owned;
        return;
    }
    next.startupTarget = target;
    command = Quote(target);
    auto arguments = ConfiguredStartupArguments(root);
    if (!arguments.empty()) command += L" " + arguments;
}
static std::vector<std::wstring> AffectedShortcuts(const Options& options, const Record& previous, const Record& next) {
    std::vector<std::wstring> shortcuts{next.desktop, next.menu};
    if (RemoveDesktopShortcut(options, previous, next)) shortcuts.push_back(previous.desktop);
    return shortcuts;
}
static void ApplyRegistration(const Options& options, const Record& previous, Record& next, bool removeDesktop) {
    auto executable = (fs::path(options.root) / MainExecutable).wstring();
    for (const auto& shortcut : {next.desktop, next.menu}) if (!shortcut.empty()) Shortcut(executable, shortcut);
    if (removeDesktop) fs::remove(previous.desktop);
    if (!next.startupTarget.empty() && !fs::is_regular_file(next.startupTarget)) {
        if (options.startup.value_or(false)) throw std::runtime_error("STARTUP_TARGET_UNAVAILABLE");
        next.startupTarget = previous.startupTarget;
        next.startup = previous.startup;
        next.systemStartup = previous.systemStartup;
        next.startupScope = previous.startupScope;
        Log(L"Startup target was unavailable after deployment");
    }
    CheckCancelled(options);
    if (!next.systemStartup.empty() && !next.startupTarget.empty())
        CheckSystemExecutable(next.startupTarget, "SYSTEM_STARTUP_EXECUTABLE_NOT_PROTECTED");
    UpdateStartupRegistration(previous, next);
    UpdateManagedRegistration(previous, next);
    WriteRegistration(next);
    if (options.checkpoint) options.checkpoint("install-registration-written");
}
std::wstring Install(const Options& requested, const std::wstring& package, const std::vector<unsigned char>& uninstaller, const std::wstring& version) {
    Options options = requested;
    CheckWindowsBuild();
    options.root = options.update || options.stage ? ValidateRoot(options.root) : Destination(options.root);
    auto root = options.root;
    if ((MachineInstall && !IsUserAnAdmin()) || !CanWrite(root) || StartupNeedsElevation(options)) {
        RequireElevation(options);
        if (options.stage || IsUserAnAdmin() != FALSE) throw std::runtime_error(Utf8(Text("Installer_DirectoryNotWritable")));
        auto parameters = L"--quiet --stage --directory " + Quote(root) + L" --owner-sid " + Quote(options.owner)
            + (options.repair ? L" --repair" : options.update ? L" --update" : L"");
        if (options.expectedSha256) parameters += L" --sha256 " + Quote(*options.expectedSha256);
        parameters += options.desktop ? L" --desktop" : L" --no-desktop";
        parameters += options.menu ? L" --start-menu" : L" --no-start-menu";
        if (options.startup.has_value()) parameters += *options.startup ? L" --startup" : L" --no-startup";
        if (options.components) parameters += L" --components " + Quote(*options.components);
        if (!options.cancelFile.empty()) parameters += L" --cancel-file " + Quote(options.cancelFile);
        if (options.onLocks) parameters += L" --interactive-locks";
        auto result = RunTrustedElevation(options, package, parameters + OperationArguments(options, false));
        if (result != 0) { CheckCancelled(options); throw OperationError(result, Utf8(Text("Installer_Failed"))); }
        return root;
    }
    Log(L"Install start root=" + root + L" owner=" + options.owner);
    RootCleanup cleanup{root, !fs::exists(root)};
    ProductLease product(options.owner);
    fs::create_directories(root);
    DirectoryLease lease(root);
    if (HasPendingTransaction(options)) CloseApplicationForRecovery(options);
    RecoverTransactions(options);
    auto previous = ReadRegistration(options.owner);
    if (options.update && !previous) throw std::runtime_error("INSTALL_REGISTRATION_MISMATCH");
    if (previous && _wcsicmp(previous.root.c_str(), root.c_str()) != 0) throw std::runtime_error(Utf8(Text("Installer_AlreadyInstalled")));
    options.components = SelectComponents(options.components, previous.components);
    if (options.repair && !EqualDisplayVersions(previous.version, version))
        throw OperationError(ERROR_PRODUCT_VERSION, "REPAIR_REQUIRES_INSTALLED_VERSION");
    if (auto restriction = options.repair ? nullptr : InstallVersionRestriction(previous.version, version)) {
        Log(Wide(restriction) + L" installed=" + previous.version + L" target=" + version);
        throw std::runtime_error(Utf8(Text(restriction)));
    }
    auto staging = Owned(root, L"._install_staging");
    RemoveSetupTree(root, staging);
    fs::create_directory(staging);
    try {
        auto manifest = Owned(root, Manifest);
        std::vector<std::wstring> previousFiles;
        if (previous && fs::exists(manifest)) {
            UnlockFiles(options, {manifest}, false, GENERIC_READ);
            previousFiles = ReadLines(manifest);
        }
        std::uint64_t backupBytes = uninstaller.size() + 65536;
        if (previous) {
            for (const auto& name : {Manifest, UninstallerName}) {
                auto path = Owned(root, name);
                if (fs::is_regular_file(path)) backupBytes += fs::file_size(path);
            }
            for (const auto& relative : previousFiles) {
                auto path = PayloadPath(root, relative);
                if (fs::is_regular_file(path)) backupBytes += fs::file_size(path);
            }
        }
        auto incoming = Extract(options, package, staging, backupBytes);
        if (options.checkPrerequisites) CheckPrerequisites(options, staging);
        std::erase_if(incoming, [](const auto& name) {
            return std::ranges::any_of(Prerequisites, [&](const auto& requirement) { return _wcsicmp(name.c_str(), requirement.package) == 0; });
        });
        if (!options.onLocks && (options.inUse == InUsePolicy::Force || options.inUse == InUsePolicy::Close))
            CloseApplication(options, previous && options.inUse == InUsePolicy::Force);
        for (const auto& relative : incoming) PayloadPath(root, relative);
        if (uninstaller.size() < 2 || uninstaller.size() > MAXDWORD || uninstaller[0] != 'M' || uninstaller[1] != 'Z')
            throw std::runtime_error("INVALID_UNINSTALLER_RESOURCE");
        {
            Handle output(CreateFileW((staging / UninstallerName).c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr));
            DWORD bytes = 0;
            Check(output.value != INVALID_HANDLE_VALUE
                && WriteFile(output.value, uninstaller.data(), static_cast<DWORD>(uninstaller.size()), &bytes, nullptr) != 0
                && bytes == uninstaller.size() && FlushFileBuffers(output.value) != 0, "WriteUninstaller");
        }
        WriteLines(staging / Manifest, incoming);
        incoming.push_back(UninstallerName);
        incoming.push_back(Manifest);
        std::set<std::wstring, CaseLess> owned(previousFiles.begin(), previousFiles.end());
        if (previous) { owned.insert(UninstallerName); owned.insert(Manifest); }
        for (const auto& relative : incoming)
            if (!owned.contains(relative) && fs::exists(Owned(root, relative)))
                throw std::runtime_error(Utf8(Text("Installer_DirectoryOccupied")));
        std::set<std::wstring, CaseLess> incomingNames(incoming.begin(), incoming.end());
        std::vector<std::wstring> affected(owned.begin(), owned.end());
        for (const auto& relative : incoming)
            if (!owned.contains(relative)) affected.push_back(relative);
        auto next = NewRegistration(options, previous, staging, incoming, version);
        next.components = *options.components;
        next.managed = ConfiguredManagedPlan;
        auto removeDesktop = RemoveDesktopShortcut(options, previous, next);
        PrepareStartup(options, previous, next);
        std::vector<fs::path> installedPaths;
        for (const auto& relative : owned) installedPaths.push_back(Owned(root, relative));
        if (!options.onLocks && (options.inUse == InUsePolicy::Force || options.inUse == InUsePolicy::Close))
            StopManagedServices(previous);
        UnlockFiles(options, installedPaths, static_cast<bool>(previous));
        ApplyTransaction(options, previous, next, affected, AffectedShortcuts(options, previous, next), false, [&] {
            for (const auto& relative : previousFiles) {
                CheckCancelled(options);
                if (!incomingNames.contains(relative)) RemoveInstalledFile(options, PayloadPath(root, relative));
            }
            for (const auto& relative : incoming) {
                CheckCancelled(options);
                auto target = Owned(root, relative);
                fs::create_directories(target.parent_path());
                auto source = staging / relative;
                constexpr DWORD flags = MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH;
                if (MoveFileExW(source.c_str(), target.c_str(), flags)) continue;
                if (owned.contains(relative) && SharingConflict(GetLastError())) {
                    UnlockFiles(options, {target});
                    if (MoveFileExW(source.c_str(), target.c_str(), flags)) continue;
                }
                Check(false, "InstallPayloadFile");
            }
            if (options.checkpoint) options.checkpoint("install-files-replaced");
            ApplyRegistration(options, previous, next, removeDesktop);
        });
    } catch (...) {
        RemoveSetupTree(root, staging);
        Log(L"Installation stopped");
        throw;
    }
    RemoveSetupTree(root, staging);
    Log(L"Installation complete version=" + version);
    return root;
}
void ExtractOnly(const Options& requested, const std::wstring& package) {
    Options options = requested;
    options.root = options.stage ? ValidateRoot(options.root) : Destination(options.root);
    auto root = options.root;
    if (!CanWrite(root)) {
        RequireElevation(options);
        if (options.stage || IsUserAnAdmin() != FALSE) throw std::runtime_error(Utf8(Text("Installer_DirectoryNotWritable")));
        auto parameters = L"--quiet --stage --extract --directory " + Quote(root) + L" --owner-sid " + Quote(options.owner);
        if (options.expectedSha256) parameters += L" --sha256 " + Quote(*options.expectedSha256);
        if (!options.cancelFile.empty()) parameters += L" --cancel-file " + Quote(options.cancelFile);
        auto result = RunTrustedElevation(options, package, parameters + OperationArguments(options, false));
        CheckCancelled(options);
        if (result != 0) throw std::runtime_error(Utf8(Text("Installer_Failed")));
        return;
    }
    bool existed = fs::exists(root);
    fs::create_directories(root);
    try {
        DirectoryLease lease(root);
        if (fs::exists(Owned(root, Manifest))) throw std::runtime_error(Utf8(Text("Installer_ExtractInstalled")));
        if (HasPendingTransaction(options) || fs::exists(fs::path(root) / L"._update_backup"))
            throw std::runtime_error("INSTALL_RECOVERY_REQUIRED");
        auto staging = fs::path(root) / L"._extract_staging", backup = fs::path(root) / L"._extract_backup";
        Prepare(root, staging, backup);
        try {
            auto incoming = Extract(options, package, staging);
            std::erase_if(incoming, [](const auto& name) {
                return std::ranges::any_of(Prerequisites, [&](const auto& requirement) { return _wcsicmp(name.c_str(), requirement.package) == 0; });
            });
            Apply(options, root, staging, backup, incoming, {});
        } catch (...) { Cleanup(root, staging, backup, true); throw; }
        Cleanup(root, staging, backup, false);
        Log(L"Extracted application payload only to " + root);
    } catch (...) {
        if (!existed && fs::exists(root) && fs::is_empty(root)) fs::remove(root);
        throw;
    }
}
}
