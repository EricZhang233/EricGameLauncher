#include "Installation.h"
#include <shlobj.h>
#include <shellapi.h>
#include <shobjidl.h>
#include <propkey.h>
#include <propvarutil.h>
#include <sddl.h>
#include <aclapi.h>
#include <tlhelp32.h>
#include <restartmanager.h>
#include <wintrust.h>
#include <softpub.h>
#include <wincrypt.h>
#include <bcrypt.h>
#include <fstream>
#include <sstream>
#include <set>
#include <algorithm>
#include <memory>

namespace setup {
std::wstring Wide(const std::string& value) {
    if (value.empty()) return {};
    int length = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0);
    Check(length > 0, "UTF8");
    std::wstring result(length, 0);
    Check(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), result.data(), length) != 0, "UTF8");
    return result;
}
std::string Utf8(const std::wstring& value) {
    if (value.empty()) return {};
    int length = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), nullptr, 0, nullptr, nullptr);
    Check(length > 0, "UTF16");
    std::string result(length, 0);
    Check(WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, value.data(), static_cast<int>(value.size()), result.data(), length, nullptr, nullptr) != 0, "UTF16");
    return result;
}
void Check(bool result, const char* operation) {
    if (!result) throw std::runtime_error(std::string(operation) + " (" + std::to_string(GetLastError()) + ")");
}
std::array<unsigned char, 32> Sha256(HANDLE file) {
    BCRYPT_ALG_HANDLE algorithm = nullptr;
    Check(BCryptOpenAlgorithmProvider(&algorithm, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0, "SHA256Provider");
    BCRYPT_HASH_HANDLE hash = nullptr;
    try {
        Check(BCryptCreateHash(algorithm, &hash, nullptr, 0, nullptr, 0, 0) == 0, "SHA256Create");
        unsigned char buffer[65536]{};
        DWORD read = 0;
        do {
            Check(ReadFile(file, buffer, sizeof(buffer), &read, nullptr) != 0, "ReadSHA256Input");
            if (read) Check(BCryptHashData(hash, buffer, read, 0) == 0, "SHA256Data");
        } while (read);
        std::array<unsigned char, 32> result{};
        Check(BCryptFinishHash(hash, result.data(), static_cast<ULONG>(result.size()), 0) == 0, "SHA256Finish");
        BCryptDestroyHash(hash);
        BCryptCloseAlgorithmProvider(algorithm, 0);
        return result;
    } catch (...) {
        if (hash) BCryptDestroyHash(hash);
        BCryptCloseAlgorithmProvider(algorithm, 0);
        throw;
    }
}
bool VerifySha256(HANDLE file, std::wstring_view digest) {
    constexpr std::wstring_view prefix = L"sha256:";
    if (digest.size() >= prefix.size() && _wcsnicmp(digest.data(), prefix.data(), prefix.size()) == 0)
        digest.remove_prefix(prefix.size());
    std::array<unsigned char, 32> expected{};
    if (digest.size() != expected.size() * 2) return false;
    auto hex = [](wchar_t digit) {
        if (digit >= L'0' && digit <= L'9') return digit - L'0';
        if (digit >= L'a' && digit <= L'f') return digit - L'a' + 10;
        if (digit >= L'A' && digit <= L'F') return digit - L'A' + 10;
        return -1;
    };
    for (size_t i = 0; i < expected.size(); ++i) {
        int high = hex(digest[2 * i]), low = hex(digest[2 * i + 1]);
        if (high < 0 || low < 0) return false;
        expected[i] = static_cast<unsigned char>((high << 4) | low);
    }
    return Sha256(file) == expected;
}
DirectoryLease::DirectoryLease(const fs::path& root) {
    installation.value = CreateFileW((root / L"._install_lock").c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    Check(installation.value != INVALID_HANDLE_VALUE, "InstallationInProgress");
    update.value = CreateFileW((root / L"._update_lock").c_str(), GENERIC_READ | GENERIC_WRITE | DELETE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr);
    Check(update.value != INVALID_HANDLE_VALUE, "UpdateInProgress");
}
ProductLease::ProductLease(const std::wstring& owner) {
    std::wstring product = WindowClass;
    CharUpperBuffW(product.data(), static_cast<DWORD>(product.size()));
    auto name = L"Global\\EricSoftInstaller." + product + (MachineInstall ? L".Machine" : L".User." + owner);
    mutex.value = CreateMutexW(nullptr, FALSE, name.c_str());
    DWORD error = GetLastError();
    if (!mutex.value || error == ERROR_ALREADY_EXISTS) throw std::runtime_error("INSTALLATION_IN_PROGRESS");
}
std::vector<unsigned char> Resource(int id) {
    HRSRC entry = FindResourceW(nullptr, MAKEINTRESOURCEW(id), RT_RCDATA);
    Check(entry != nullptr, "FindResource");
    DWORD size = SizeofResource(nullptr, entry);
    auto data = static_cast<const unsigned char*>(LockResource(LoadResource(nullptr, entry)));
    Check(data != nullptr && size > 0, "LoadResource");
    return { data, data + size };
}
template<size_t Size>
static const wchar_t* FindText(const std::array<TextEntry, Size>& entries, const std::string& key, const wchar_t* locale) {
    const std::wstring_view requested(locale);
    const auto primary = requested.substr(0, requested.find(L'-'));
    const wchar_t* related = nullptr;
    for (const auto& entry : entries) {
        if (key != entry.key) continue;
        if (_wcsicmp(locale, entry.language) == 0) return entry.value;
        const std::wstring_view supported(entry.language);
        const auto language = supported.substr(0, supported.find(L'-'));
        if (!related && !primary.empty() && primary.size() == language.size() &&
            _wcsnicmp(primary.data(), language.data(), primary.size()) == 0) related = entry.value;
    }
    return related;
}
static std::wstring ResolveText(const std::string& key, bool allowOverrides) {
    static const auto locale = [] {
        wchar_t name[LOCALE_NAME_MAX_LENGTH]{};
        LCIDToLocaleName(MAKELCID(GetUserDefaultUILanguage(), SORT_DEFAULT), name, LOCALE_NAME_MAX_LENGTH, 0);
        return std::wstring(name);
    }();
    for (auto language : {locale.c_str(), L"en"}) {
        if (allowOverrides) {
            if (auto value = FindText(ConfiguredTranslations, key, language)) return value;
        }
        if (auto value = FindText(BuiltInTranslations, key, language)) return value;
    }
    return {};
}
std::wstring Text(const std::string& key) { return ResolveText(key, true); }
std::wstring BuiltInText(const std::string& key) { return ResolveText(key, false); }
std::wstring LabeledText(const std::string& key, const std::wstring& value) {
    auto label = Text(key);
    if (label.empty() || value.empty()) return {};
    return label + (value.find(L'\n') == std::wstring::npos ? L": " : L":\r\n") + value;
}
fs::path TemporaryDirectory() {
    wchar_t path[32768]{};
    DWORD length = GetTempPathW(static_cast<DWORD>(std::size(path)), path);
    Check(length > 0 && length < std::size(path), "GetTempPath");
    return fs::path(path) / TempSubdirectory;
}
std::wstring Self() {
    std::wstring path(32768, 0);
    DWORD length = GetModuleFileNameW(nullptr, path.data(), static_cast<DWORD>(path.size()));
    Check(length > 0 && length < path.size(), "GetModuleFileName");
    path.resize(length);
    return path;
}
std::wstring Sid() {
    Handle token;
    Check(OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token.value) != 0, "OpenProcessToken");
    DWORD length = 0;
    GetTokenInformation(token.value, TokenUser, nullptr, 0, &length);
    std::vector<unsigned char> data(length);
    Check(GetTokenInformation(token.value, TokenUser, data.data(), length, &length) != 0, "GetTokenInformation");
    LPWSTR sid = nullptr;
    Check(ConvertSidToStringSidW(reinterpret_cast<TOKEN_USER*>(data.data())->User.Sid, &sid) != 0, "ConvertSidToStringSid");
    std::wstring result(sid);
    LocalFree(sid);
    return result;
}
std::wstring Guid() {
    GUID guid{};
    Check(SUCCEEDED(CoCreateGuid(&guid)), "CoCreateGuid");
    wchar_t buffer[40]{};
    Check(StringFromGUID2(guid, buffer, 40) > 0, "StringFromGUID2");
    std::wstring result;
    for (wchar_t c : std::wstring(buffer)) if (c != L'{' && c != L'}' && c != L'-') result += c;
    return result;
}
std::wstring Folder(REFKNOWNFOLDERID id, DWORD flags) {
    PWSTR path = nullptr;
    Check(SUCCEEDED(SHGetKnownFolderPath(id, flags, nullptr, &path)), "SHGetKnownFolderPath");
    std::wstring result(path);
    CoTaskMemFree(path);
    return result;
}
std::wstring DefaultInstallDirectory() {
    auto base = Folder(MachineInstall ? FOLDERID_ProgramFiles : FOLDERID_LocalAppData);
    return (fs::path(base) / DefaultInstallSubdirectory).wstring();
}
static bool Same(const fs::path& first, const fs::path& second) { return _wcsicmp(first.c_str(), second.c_str()) == 0; }
fs::path Owned(const fs::path& root, const std::wstring& relative) {
    if (relative.empty() || relative.find_first_of(L":\r\n\t") != std::wstring::npos) throw std::runtime_error("INVALID_OWNED_PATH");
    fs::path path(relative);
    if (path.is_absolute() || path.has_root_path()) throw std::runtime_error("INVALID_OWNED_PATH");
    for (const auto& part : path) {
        std::wstring name = part.wstring();
        if (name == L".." || name == L"." || name.empty() || name.back() == L'.' || name.back() == L' ' || name.find_first_of(L"<>\"|?*") != std::wstring::npos) throw std::runtime_error("INVALID_OWNED_PATH");
    }
    std::wstring top = path.begin()->wstring();
    if (std::ranges::any_of(ProtectedPaths, [&](const auto* name) { return _wcsicmp(top.c_str(), name) == 0; })) throw std::runtime_error("USER_DATA_PATH");
    fs::path full = (root / path).lexically_normal();
    for (auto current = full; current.wstring().size() >= root.wstring().size(); current = current.parent_path()) {
        DWORD attributes = GetFileAttributesW(current.c_str());
        if (attributes != INVALID_FILE_ATTRIBUTES && (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) throw std::runtime_error("REPARSE_POINT");
        if (current == root || current == current.parent_path()) break;
    }
    return full;
}
static fs::path ExpandedPath(const std::wstring& value) {
    std::wstring expanded(32768, 0);
    DWORD length = ExpandEnvironmentStringsW(value.c_str(), expanded.data(), static_cast<DWORD>(expanded.size()));
    Check(length > 1 && length <= expanded.size(), "ExpandEnvironmentStrings");
    expanded.resize(length - 1);
    fs::path root = fs::absolute(expanded).lexically_normal();
    while (root != root.root_path() && root.filename().empty()) root = root.parent_path();
    return root;
}
std::wstring Destination(const std::wstring& value) {
    auto root = ExpandedPath(value);
    if (AppendInstallDirectoryName && !Same(root.filename(), InstallDirectoryName) && !Same(root, ExpandedPath(DefaultInstallDirectory())))
        root /= InstallDirectoryName;
    return ValidateRoot(root.wstring());
}
std::wstring ValidateRoot(const std::wstring& value) {
    auto root = ExpandedPath(value);
    if (root == root.root_path()) throw std::runtime_error(Utf8(Text("Installer_InvalidDirectory")));
    for (const auto& id : { FOLDERID_Profile, FOLDERID_LocalAppData, FOLDERID_RoamingAppData, FOLDERID_ProgramData, FOLDERID_Desktop, FOLDERID_Programs, FOLDERID_ProgramFiles, FOLDERID_ProgramFilesX86 })
        if (Same(root, Folder(id))) throw std::runtime_error(Utf8(Text("Installer_InvalidDirectory")));
    if (MachineInstall && (Same(root, Folder(FOLDERID_PublicDesktop, KF_FLAG_DONT_VERIFY)) ||
        Same(root, Folder(FOLDERID_CommonPrograms, KF_FLAG_DONT_VERIFY))))
        throw std::runtime_error(Utf8(Text("Installer_InvalidDirectory")));
    auto windows = Folder(FOLDERID_Windows);
    if (Same(root, windows) || _wcsnicmp(root.c_str(), (windows + L"\\").c_str(), windows.size() + 1) == 0) throw std::runtime_error(Utf8(Text("Installer_InvalidDirectory")));
    Owned(root, MainExecutable);
    return root.wstring();
}
std::vector<std::wstring> ReadLines(const fs::path& path) {
    std::ifstream input(path, std::ios::binary);
    if (!input) throw std::runtime_error("READ_MANIFEST_FAILED");
    std::vector<std::wstring> result;
    for (std::string line; std::getline(input, line);) { if (!line.empty() && line.back() == '\r') line.pop_back(); if (!line.empty()) result.push_back(Wide(line)); }
    if (input.bad()) throw std::runtime_error("READ_MANIFEST_FAILED");
    return result;
}
void WriteLines(const fs::path& path, const std::vector<std::wstring>& lines) {
    Handle output(CreateFileW(path.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr));
    Check(output.value != INVALID_HANDLE_VALUE, "CreateFile");
    for (const auto& line : lines) {
        auto bytes = Utf8(line) + "\n";
        DWORD written = 0;
        Check(WriteFile(output.value, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr) != 0 && written == bytes.size(), "WriteFile");
    }
    Check(FlushFileBuffers(output.value) != 0, "FlushFileBuffers");
}
static thread_local std::wstring explicitLog;
void ConfigureLog(const Options& options) {
    explicitLog = options.logFile;
    if (explicitLog.empty()) return;
    Handle log(CreateFileW(explicitLog.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr,
        OPEN_ALWAYS, FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
    BY_HANDLE_FILE_INFORMATION info{};
    if (log.value == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(log.value, &info) ||
        (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT))
        throw OperationError(ERROR_OPEN_FAILED, "OPEN_SETUP_LOG_FAILED");
}
void Log(const std::wstring& message) noexcept {
    try {
        auto folder = IsUserAnAdmin() ? fs::path(Folder(FOLDERID_ProgramFiles)) / L"EricSoftInstaller-Logs" / ProductId :
            TemporaryDirectory() / L"setup";
        auto path = explicitLog.empty() ? folder / (std::to_wstring(GetCurrentProcessId()) + L".log") : fs::path(explicitLog);
        if (explicitLog.empty()) fs::create_directories(folder);
        Handle output(CreateFileW(path.c_str(), FILE_APPEND_DATA, FILE_SHARE_READ | FILE_SHARE_WRITE, nullptr, OPEN_ALWAYS,
            FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
        BY_HANDLE_FILE_INFORMATION info{};
        if (output.value == INVALID_HANDLE_VALUE || !GetFileInformationByHandle(output.value, &info) ||
            (info.dwFileAttributes & FILE_ATTRIBUTE_REPARSE_POINT)) return;
        SYSTEMTIME time{};
        GetSystemTime(&time);
        std::ostringstream line;
        line << time.wYear << '-' << time.wMonth << '-' << time.wDay << ' ' << time.wHour << ':' << time.wMinute << ':' << time.wSecond << "Z " << Utf8(message) << '\n';
        auto bytes = line.str();
        DWORD written = 0;
        if (bytes.size() <= MAXDWORD) WriteFile(output.value, bytes.data(), static_cast<DWORD>(bytes.size()), &written, nullptr);
    } catch (...) {}
}
std::wstring Quote(const std::wstring& value) {
    std::wstring result = L"\"";
    size_t slashes = 0;
    for (wchar_t c : value) {
        if (c == L'\\') { ++slashes; continue; }
        result.append(slashes * (c == L'"' ? 2 : 1), L'\\');
        slashes = 0;
        if (c == L'"') result += L'\\';
        result += c;
    }
    result.append(slashes * 2, L'\\');
    return result + L'"';
}
Options Parse(bool setupMode, bool& quiet) {
    int count = 0;
    LPWSTR* values = CommandLineToArgvW(GetCommandLineW(), &count);
    Check(values != nullptr, "CommandLineToArgv");
    std::unique_ptr<LPWSTR, decltype(&LocalFree)> arguments(values, LocalFree);
    for (int i = 1; i < count; ++i) {
        std::wstring_view key(values[i]);
        if (key == L"--quiet" || key == L"--unattended" || key == L"--stage" ||
            (setupMode && (key == L"--update" || key == L"--repair" || key == L"--uninstall"))) quiet = true;
    }
    Options result;
    result.owner = Sid();
    std::set<std::wstring> seen;
    for (int i = 1; i < count; ++i) {
        std::wstring key(values[i]);
        if (!seen.insert(key).second) throw OperationError(ERROR_INVALID_PARAMETER, Utf8(Text("Installer_InvalidArguments")));
        if (setupMode && key == L"--sha256") {
            result.expectedSha256 = i + 1 < count && !std::wstring_view(values[i + 1]).starts_with(L"--") ? values[++i] : L"";
            continue;
        }
        if (key == L"--in-use") {
            if (++i >= count) throw OperationError(ERROR_INVALID_PARAMETER, "INVALID_IN_USE_POLICY");
            const std::wstring_view value(values[i]);
            if (value == L"force") result.inUse = InUsePolicy::Force;
            else if (value == L"close") result.inUse = InUsePolicy::Close;
            else if (value == L"fail") result.inUse = InUsePolicy::Fail;
            else if (value == L"restart") result.inUse = InUsePolicy::Restart;
            else throw OperationError(ERROR_INVALID_PARAMETER, "INVALID_IN_USE_POLICY");
        } else if (key == L"--directory" || key == L"--owner-sid" || key == L"--parent" || key == L"--cancel-file" || key == L"--log" ||
            (setupMode && key == L"--components")) {
            if (++i >= count) throw OperationError(ERROR_INVALID_PARAMETER, Utf8(Text("Installer_InvalidArguments")));
            if (key == L"--directory") result.root = values[i];
            else if (key == L"--owner-sid") result.owner = values[i];
            else if (key == L"--cancel-file") result.cancelFile = values[i];
            else if (key == L"--log") result.logFile = fs::absolute(values[i]).lexically_normal().wstring();
            else if (key == L"--components") result.components = values[i];
            else result.parent = std::stoul(values[i]);
        } else if (key == L"--quiet") result.quiet = true;
        else if (key == L"--unattended") result.unattended = result.quiet = true;
        else if (setupMode && key == L"--repair") result.repair = true;
        else if (setupMode && key == L"--uninstall") result.uninstall = result.quiet = true;
        else if (key == L"--keep-data" || key == L"--remove-data") {
            if (result.dataChoice) throw OperationError(ERROR_INVALID_PARAMETER, Utf8(Text("Installer_InvalidArguments")));
            result.keepData = key == L"--keep-data";
            result.dataChoice = true;
        }
        else if (setupMode && key == L"--update") result.update = true;
        else if (setupMode && key == L"--restart-after-install") result.restartAfterInstall = true;
        else if (key == L"--stage" && (setupMode || quiet)) result.stage = true;
        else if (key == L"--recover") result.recover = true;
        else if (!setupMode && key == L"--worker") result.worker = true;
        else if (key == L"--interactive-locks") result.interactiveLocks = true;
        else if (setupMode && key == L"--no-desktop") result.desktop = false;
        else if (setupMode && key == L"--desktop") result.desktop = true;
        else if (setupMode && key == L"--no-start-menu") result.menu = false;
        else if (setupMode && key == L"--start-menu") result.menu = true;
        else if (setupMode && (key == L"--startup" || key == L"--no-startup")) {
            bool enable = key == L"--startup";
            if (result.startup.has_value() || (enable && StartupMode == StartupPolicy::Disabled) ||
                (!enable && StartupMode == StartupPolicy::Required))
                throw OperationError(ERROR_INVALID_PARAMETER, Utf8(Text("Installer_InvalidArguments")));
            result.startup = enable;
        }
        else if (setupMode && key == L"--extract") result.extract = true;
        else if (key == L"--help") result.help = true;
        else throw OperationError(ERROR_INVALID_PARAMETER, Utf8(Text("Installer_InvalidArguments")));
    }
    if ((result.extract && (result.update || result.repair || result.startup.has_value() || result.components)) ||
        (result.repair && (result.update || result.components)))
        throw OperationError(ERROR_INVALID_PARAMETER, Utf8(Text("Installer_InvalidArguments")));
    if (result.repair) result.update = true;
    quiet = result.quiet || result.update || result.stage;
    if ((setupMode && result.dataChoice != result.uninstall) ||
        (result.uninstall && (result.extract || result.update || result.stage || result.recover)) ||
        (result.restartAfterInstall && (!quiet || result.extract || result.repair || result.uninstall || result.stage || result.recover)) ||
        (!quiet && seen.contains(L"--in-use")) || (result.unattended && result.interactiveLocks))
        throw OperationError(ERROR_INVALID_PARAMETER, Utf8(Text("Installer_InvalidArguments")));
    if (result.interactiveLocks && (!quiet || !(result.stage || result.worker) || !IsUserAnAdmin()))
        throw OperationError(ERROR_INVALID_PARAMETER, Utf8(Text("Installer_InvalidArguments")));
    if (result.recover && (!result.quiet || !result.stage || !IsUserAnAdmin() || result.root.empty()
        || result.extract || result.update || result.parent))
        throw OperationError(ERROR_INVALID_PARAMETER, Utf8(Text("Installer_InvalidArguments")));
    PSID parsed = nullptr;
    Check(ConvertStringSidToSidW(result.owner.c_str(), &parsed) != 0, "OwnerSid");
    LocalFree(parsed);
    return result;
}
std::wstring OperationArguments(const Options& options, bool sameUser) {
    std::wstring arguments;
    if (options.unattended) arguments += L" --unattended";
    if (options.inUse == InUsePolicy::Close) arguments += L" --in-use close";
    if (options.inUse == InUsePolicy::Fail) arguments += L" --in-use fail";
    if (options.inUse == InUsePolicy::Restart) arguments += L" --in-use restart";
    if (sameUser && !options.logFile.empty()) arguments += L" --log " + Quote(options.logFile);
    return arguments;
}
void RequireElevation(const Options& options) {
    if (options.unattended) throw OperationError(ERROR_ELEVATION_REQUIRED, "SETUP_ELEVATION_REQUIRED");
}
void CheckCancelled(const Options& options) {
    if ((options.cancellation && options.cancellation->load()) || (!options.cancelFile.empty() && fs::exists(options.cancelFile))) throw std::runtime_error("INSTALL_CANCELLED");
}
std::wstring UserPath(const std::wstring& owner, const wchar_t* path, HKEY& hive) {
    if (owner == Sid()) { hive = HKEY_CURRENT_USER; return path; }
    hive = HKEY_USERS;
    return owner + L"\\" + path;
}
static constexpr REGSAM RegistrationView = MachineInstall ? KEY_WOW64_64KEY : 0;
static std::wstring RegistrationPath(const std::wstring& owner, const wchar_t* path, HKEY& hive) {
    if (!MachineInstall) return UserPath(owner, path, hive);
    hive = HKEY_LOCAL_MACHINE;
    return path;
}
static void DeleteRegistrationTree(HKEY hive, const std::wstring& path) {
    if (!MachineInstall) {
        auto status = RegDeleteTreeW(hive, path.c_str());
        Check(status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND, "RegDeleteTree");
        return;
    }
    auto separator = path.find_last_of(L'\\');
    Key parent;
    auto opened = RegOpenKeyExW(hive, path.substr(0, separator).c_str(), 0,
        KEY_READ | KEY_WRITE | DELETE | RegistrationView, &parent.value);
    if (opened == ERROR_FILE_NOT_FOUND || opened == ERROR_PATH_NOT_FOUND) return;
    Check(opened == ERROR_SUCCESS, "OpenRegistrationParent");
    auto status = RegDeleteTreeW(parent.value, path.c_str() + separator + 1);
    Check(status == ERROR_SUCCESS || status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND, "RegDeleteTree");
}
static std::wstring Get(HKEY key, const wchar_t* name) {
    DWORD type = 0, bytes = 0;
    if (RegQueryValueExW(key, name, nullptr, &type, nullptr, &bytes) != ERROR_SUCCESS || type != REG_SZ || bytes < 2 || bytes > 65536) return {};
    std::wstring value(bytes / 2, 0);
    if (RegQueryValueExW(key, name, nullptr, &type, reinterpret_cast<BYTE*>(value.data()), &bytes) != ERROR_SUCCESS) return {};
    while (!value.empty() && value.back() == 0) value.pop_back();
    return value;
}
static std::optional<std::array<int, 4>> ParseDisplayVersion(std::wstring_view version) {
    std::array<int, 4> parts{};
    size_t part = 0, digits = 0;
    for (wchar_t character : version) {
        if (character == L'.') {
            if (!digits || part + 1 == parts.size()) return {};
            ++part;
            digits = 0;
            continue;
        }
        if (character < L'0' || character > L'9' || ++digits > 5) return {};
        auto& value = parts[part];
        value = value * 10 + character - L'0';
        if (value > 65535) return {};
    }
    if (!digits || part < 2) return {};
    return parts;
}
bool EqualDisplayVersions(std::wstring_view installed, std::wstring_view target) {
    auto version = ParseDisplayVersion(installed);
    return version && version == ParseDisplayVersion(target);
}
bool ComponentSelected(std::wstring_view selected, std::wstring_view id) {
    for (size_t start = 0; start < selected.size();) {
        auto end = selected.find(L',', start);
        auto item = selected.substr(start, end == std::wstring_view::npos ? end : end - start);
        if (item == id) return true;
        if (end == std::wstring_view::npos) break;
        start = end + 1;
    }
    return false;
}
std::wstring SelectComponents(const std::optional<std::wstring>& requested, std::wstring_view previous) {
    std::wstring result;
    auto add = [&](const wchar_t* id) { if (!result.empty()) result += L","; result += id; };
    auto input = requested ? std::wstring_view(*requested) : previous;
    if (input.empty() && !requested) {
        for (const auto& component : Components) if (component.selected) add(component.id);
    } else if (input != L"none") {
        for (size_t start = 0; start <= input.size();) {
            auto end = input.find(L',', start);
            std::wstring name(input.substr(start, end == std::wstring_view::npos ? end : end - start));
            auto match = std::ranges::find_if(Components, [&](const auto& component) { return _wcsicmp(name.c_str(), component.id) == 0; });
            if (match == Components.end()) {
                if (requested) throw OperationError(ERROR_INVALID_PARAMETER, "UNKNOWN_INSTALL_COMPONENT");
            } else if (!ComponentSelected(result, match->id)) add(match->id);
            if (end == std::wstring_view::npos) break;
            start = end + 1;
        }
    }
    return result.empty() ? L"none" : result;
}
const char* InstallVersionRestriction(std::wstring_view installed, std::wstring_view target) {
    auto installedVersion = ParseDisplayVersion(installed);
    auto targetVersion = ParseDisplayVersion(target);
    if (!installedVersion || !targetVersion) return nullptr;
    if (!AllowSameVersion && *targetVersion == *installedVersion) return "Installer_SameVersionBlocked";
    if (!AllowDowngrade && *targetVersion < *installedVersion) return "Installer_DowngradeBlocked";
    return nullptr;
}
Record ReadRegistration(const std::wstring& owner) {
    HKEY hive;
    auto path = RegistrationPath(owner, UninstallKey, hive);
    Key key;
    LSTATUS opened = RegOpenKeyExW(hive, path.c_str(), 0, KEY_READ | RegistrationView, &key.value);
    if (opened == ERROR_FILE_NOT_FOUND || opened == ERROR_PATH_NOT_FOUND) return {};
    Check(opened == ERROR_SUCCESS, "RegOpenKeyEx");
    Record record;
    record.owner = owner;
    record.root = Get(key.value, L"InstallLocation");
    record.id = Get(key.value, L"InstallId");
    if (record.id.size() != 32 || record.id.find_first_not_of(L"0123456789abcdefABCDEF") != std::wstring::npos ||
        (!MachineInstall && Get(key.value, L"OwnerSid") != owner) || record.root.empty()) return {};
    record.desktop = Get(key.value, L"DesktopShortcut");
    record.menu = Get(key.value, L"StartMenuShortcut");
    record.version = Get(key.value, L"DisplayVersion");
    if (!ParseDisplayVersion(record.version)) record.version.clear();
    record.date = Get(key.value, L"InstallDate");
    DWORD bytes = sizeof(record.size);
    RegGetValueW(key.value, nullptr, L"EstimatedSize", RRF_RT_REG_DWORD, nullptr, &record.size, &bytes);
    record.startupTarget = Get(key.value, L"StartupTarget");
    record.startupScope = ParseStartupScope(Get(key.value, L"StartupScope"));
    record.components = Get(key.value, L"SelectedComponents");
    record.managed = Get(key.value, L"ManagedIntegrations");
    ReadOwnedStartup(record);
    return record;
}
Record Find(const std::wstring& root, const std::wstring& owner) {
    auto record = ReadRegistration(owner);
    if (!record || !Same(fs::absolute(record.root).lexically_normal(), fs::absolute(root).lexically_normal()) || !fs::is_regular_file(fs::path(root) / UninstallerName) || !fs::is_regular_file(fs::path(root) / MainExecutable)) return {};
    return record;
}
Record RegisteredInstallation(const std::wstring& owner) {
    auto record = ReadRegistration(owner);
    if (!record) return {};
    try { return Find(record.root, owner); }
    catch (const fs::filesystem_error&) { Log(L"Ignored invalid installation path in registry"); return {}; }
}
static std::wstring OwnerFolder(const Options& options, REFKNOWNFOLDERID folder, const wchar_t* name) {
    if (options.owner == Sid()) return Folder(folder, KF_FLAG_DONT_VERIFY);
    HKEY hive;
    auto path = UserPath(options.owner, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Shell Folders", hive);
    Key key;
    Check(RegOpenKeyExW(hive, path.c_str(), 0, KEY_READ, &key.value) == ERROR_SUCCESS, "OpenUserShellFolders");
    auto directory = Get(key.value, name);
    if (!fs::path(directory).is_absolute()) throw std::runtime_error("USER_SHELL_FOLDER_MISSING");
    return directory;
}
ShortcutLocations InstallShortcuts(const Options& options) {
    if (options.shortcuts) return *options.shortcuts;
    auto shortcut = [](const std::wstring& folder) {
        return folder.empty() ? std::wstring{} : (fs::path(folder) / ShortcutFile).wstring();
    };
    if (MachineInstall) return {
        shortcut(Folder(FOLDERID_PublicDesktop, KF_FLAG_DONT_VERIFY)),
        shortcut(Folder(FOLDERID_CommonPrograms, KF_FLAG_DONT_VERIFY))
    };
    return {
        shortcut(OwnerFolder(options, FOLDERID_Desktop, L"Desktop")),
        shortcut(OwnerFolder(options, FOLDERID_Programs, L"Programs"))
    };
}
std::vector<DataTarget> UninstallDataTargets(const Options& options) {
    if (options.dataTargets) return *options.dataTargets;
    std::vector<DataTarget> targets;
    for (const auto& setting : ConfiguredDataLocations) {
        std::wstring_view type = setting.type, root = setting.root;
        if (type == L"registry") {
            DataTarget target{ DataKind::Registry, setting.path };
            target.hive = root == L"HKCU" ? HKEY_CURRENT_USER : HKEY_LOCAL_MACHINE;
            if (setting.value) target.value = setting.value;
            if (setting.view == 32) target.view = KEY_WOW64_32KEY;
            if (setting.view == 64) target.view = KEY_WOW64_64KEY;
            targets.push_back(std::move(target));
        } else {
            std::wstring folder;
            if (root == L"PROGRAMDATA") folder = Folder(FOLDERID_ProgramData, KF_FLAG_DONT_VERIFY);
            else if (root == L"LOCALAPPDATA") folder = OwnerFolder(options, FOLDERID_LocalAppData, L"Local AppData");
            else folder = OwnerFolder(options, FOLDERID_RoamingAppData, L"AppData");
            auto path = (fs::path(folder) / setting.path).lexically_normal().make_preferred();
            targets.push_back({ type == L"file" ? DataKind::File : DataKind::Directory, path.wstring() });
        }
    }
    return targets;
}
static std::wstring DataDisplayPath(const DataTarget& target) {
    if (target.kind != DataKind::Registry) return target.path;
    return std::wstring(target.hive == HKEY_CURRENT_USER ? L"HKCU\\" : L"HKLM\\") + target.path;
}
std::vector<std::wstring> UninstallDataPlan(const Options& options) {
    std::vector<std::wstring> plan;
    for (const auto& target : UninstallDataTargets(options)) {
        std::wstring kind = target.kind == DataKind::Directory ? L"D" : target.kind == DataKind::File ? L"F" : L"R";
        plan.push_back(kind + L"\t" + DataDisplayPath(target) + L"\t" + std::to_wstring(target.view) +
            (target.value ? L"\t" + *target.value : L""));
    }
    return plan;
}
std::wstring UninstallDataSummary(const Options& options) {
    std::wstring summary;
    for (const auto& target : UninstallDataTargets(options)) {
        if (!summary.empty()) summary += L"\r\n";
        summary += DataDisplayPath(target);
        if (target.value) summary += L" [" + *target.value + L"]";
    }
    return summary;
}
Record SelectInstallation(Options& options) {
    auto installed = RegisteredInstallation(options.owner);
    options.extract = false;
    options.update = static_cast<bool>(installed);
    if (installed) {
        options.root = installed.root;
        options.desktop = fs::is_regular_file(InstallShortcuts(options).desktop);
        options.menu = !installed.menu.empty();
    }
    return installed;
}
static void Set(HKEY key, const wchar_t* name, const std::wstring& value) {
    Check(RegSetValueExW(key, name, 0, REG_SZ, reinterpret_cast<const BYTE*>(value.c_str()), static_cast<DWORD>((value.size() + 1) * sizeof(wchar_t))) == ERROR_SUCCESS, "RegSetValueEx");
}
static void Number(HKEY key, const wchar_t* name, DWORD value) {
    Check(RegSetValueExW(key, name, 0, REG_DWORD, reinterpret_cast<const BYTE*>(&value), sizeof(value)) == ERROR_SUCCESS, "RegSetValueEx");
}
std::wstring PendingRoot(const std::wstring& owner) {
    HKEY hive;
    auto recoveryKey = std::wstring(L"Software\\EricSoftInstaller\\Recovery\\") + WindowClass;
    auto path = RegistrationPath(owner, recoveryKey.c_str(), hive);
    Key key;
    auto result = RegOpenKeyExW(hive, path.c_str(), 0, KEY_QUERY_VALUE | RegistrationView, &key.value);
    if (result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND) return {};
    Check(result == ERROR_SUCCESS, "OpenSetupRecovery");
    return Get(key.value, L"PendingRoot");
}
void SetPendingRoot(const std::wstring& owner, const std::wstring& root) {
    HKEY hive;
    auto recoveryKey = std::wstring(L"Software\\EricSoftInstaller\\Recovery\\") + WindowClass;
    auto path = RegistrationPath(owner, recoveryKey.c_str(), hive);
    Key key;
    Check(RegCreateKeyExW(hive, path.c_str(), 0, nullptr, 0, KEY_SET_VALUE | RegistrationView, nullptr, &key.value, nullptr) == ERROR_SUCCESS, "OpenSetupRecovery");
    if (root.empty()) {
        auto result = RegDeleteValueW(key.value, L"PendingRoot");
        Check(result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND, "ClearSetupRecovery");
    } else Set(key.value, L"PendingRoot", root);
    Check(RegFlushKey(key.value) == ERROR_SUCCESS, "FlushSetupRecovery");
}
void WriteRegistration(const Record& record) {
    HKEY hive;
    auto path = RegistrationPath(record.owner, UninstallKey, hive);
    Key key;
    Check(RegCreateKeyExW(hive, path.c_str(), 0, nullptr, 0, KEY_WRITE | RegistrationView, nullptr, &key.value, nullptr) == ERROR_SUCCESS, "RegCreateKeyEx");
    auto executable = (fs::path(record.root) / MainExecutable).wstring();
    auto uninstall = Quote((fs::path(record.root) / UninstallerName).wstring());
    if (!MachineInstall) uninstall += L" --owner-sid " + Quote(record.owner);
    Set(key.value, L"InstallId", record.id);
    if (!MachineInstall) Set(key.value, L"OwnerSid", record.owner);
    Set(key.value, L"InstallLocation", record.root);
    Set(key.value, L"DisplayName", Product);
    Set(key.value, L"DisplayVersion", record.version);
    Set(key.value, L"Publisher", Publisher);
    Set(key.value, L"DisplayIcon", Quote(executable) + L",0");
    Set(key.value, L"UninstallString", uninstall);
    Set(key.value, L"QuietUninstallString", uninstall + (DefaultKeepData ? L" --quiet --keep-data" : L" --quiet --remove-data"));
    Set(key.value, L"InstallDate", record.date);
    Number(key.value, L"EstimatedSize", record.size);
    Number(key.value, L"NoModify", 1);
    Number(key.value, L"NoRepair", 1);
    Set(key.value, L"DesktopShortcut", record.desktop);
    Set(key.value, L"StartMenuShortcut", record.menu);
    Set(key.value, L"StartupTarget", record.startupTarget);
    Set(key.value, L"StartupScope", StartupScopeName(record.startupScope));
    Set(key.value, L"SelectedComponents", record.components);
    Set(key.value, L"ManagedIntegrations", record.managed);
    Key app;
    path = RegistrationPath(record.owner, AppPathKey, hive);
    Check(RegCreateKeyExW(hive, path.c_str(), 0, nullptr, 0, KEY_WRITE | RegistrationView, nullptr, &app.value, nullptr) == ERROR_SUCCESS, "RegCreateKeyEx");
    Set(app.value, nullptr, executable);
    Check(RegFlushKey(app.value) == ERROR_SUCCESS, "FlushInstallRegistration");
}
static constexpr auto RunKey = L"Software\\Microsoft\\Windows\\CurrentVersion\\Run";
#ifdef SETUP_RECOVERY_TEST
HKEY SystemStartupHive = nullptr;
#else
static const HKEY SystemStartupHive = HKEY_LOCAL_MACHINE;
#endif
const wchar_t* StartupScopeName(StartupRegistryScope scope) {
    if (scope == StartupRegistryScope::System) return L"system";
    if (scope == StartupRegistryScope::Off) return L"off";
    return L"user";
}
StartupRegistryScope ParseStartupScope(std::wstring_view scope) {
    if (scope == L"system") return StartupRegistryScope::System;
    if (scope == L"off") return StartupRegistryScope::Off;
    if (scope.empty() || scope == L"user") return StartupRegistryScope::User;
    throw std::runtime_error("INVALID_STARTUP_SCOPE");
}
static std::wstring StartupRegistryPath(const std::wstring& owner, StartupRegistryScope scope, HKEY& hive, REGSAM& view) {
    if (scope == StartupRegistryScope::System) {
        hive = SystemStartupHive;
        view = KEY_WOW64_64KEY;
        return RunKey;
    }
    view = 0;
    return UserPath(owner, RunKey, hive);
}
bool CanWriteSystemStartup() {
    Key startup;
    auto status = RegOpenKeyExW(SystemStartupHive, RunKey, 0, KEY_SET_VALUE | KEY_WOW64_64KEY, &startup.value);
    if (status == ERROR_FILE_NOT_FOUND || status == ERROR_PATH_NOT_FOUND) {
        constexpr auto parent = L"Software\\Microsoft\\Windows\\CurrentVersion";
        status = RegOpenKeyExW(SystemStartupHive, parent, 0, KEY_CREATE_SUB_KEY | KEY_WOW64_64KEY, &startup.value);
    }
    return status == ERROR_SUCCESS;
}
std::wstring ReadRunStartup(const std::wstring& owner, StartupRegistryScope scope) {
    if (scope == StartupRegistryScope::Off) return {};
    HKEY hive;
    REGSAM view;
    auto path = StartupRegistryPath(owner, scope, hive, view);
    Key startup;
    auto opened = RegOpenKeyExW(hive, path.c_str(), 0, KEY_QUERY_VALUE | view, &startup.value);
    if (opened == ERROR_FILE_NOT_FOUND || opened == ERROR_PATH_NOT_FOUND) return {};
    Check(opened == ERROR_SUCCESS, "OpenRunStartup");
    return Get(startup.value, StartupValueName);
}
void ReadOwnedStartup(Record& record) {
    record.startup.clear();
    record.systemStartup.clear();
    for (auto scope : {StartupRegistryScope::User, StartupRegistryScope::System}) {
        if (scope != record.startupScope && scope != ConfiguredStartupScope) continue;
        auto actual = ReadRunStartup(record.owner, scope);
        if ((scope == record.startupScope && RunStartupTargets(actual, record.startupTarget)) ||
            RunStartupTargets(actual, ConfiguredStartupTarget(record.root, false)) ||
            RunStartupTargets(actual, (fs::path(record.root) / MainExecutable).wstring())) {
            auto& command = scope == StartupRegistryScope::System ? record.systemStartup : record.startup;
            command = std::move(actual);
        }
    }
}
bool RunStartupTargets(const std::wstring& command, const std::wstring& executable) {
    if (command.empty() || executable.empty()) return false;
    int count = 0;
    auto* values = CommandLineToArgvW(command.c_str(), &count);
    if (!values) return false;
    std::unique_ptr<LPWSTR, decltype(&LocalFree)> arguments(values, LocalFree);
    auto path = count == 0 ? fs::path{} : fs::path(values[0]).lexically_normal().make_preferred();
    return path.is_absolute() && Same(path, fs::path(executable).lexically_normal().make_preferred());
}
void UpdateRunStartup(const std::wstring& owner, const std::wstring& before, const std::wstring& after, StartupRegistryScope scope) {
    if (before == after || scope == StartupRegistryScope::Off) return;
    HKEY hive;
    REGSAM view;
    auto path = StartupRegistryPath(owner, scope, hive, view);
    Key startup;
    REGSAM access = KEY_QUERY_VALUE | KEY_SET_VALUE | view;
    auto opened = RegOpenKeyExW(hive, path.c_str(), 0, access, &startup.value);
    if (opened == ERROR_FILE_NOT_FOUND || opened == ERROR_PATH_NOT_FOUND) {
        if (after.empty()) return;
        Check(before.empty(), "StartupRegistrationChanged");
        opened = RegCreateKeyExW(hive, path.c_str(), 0, nullptr, 0, access, nullptr, &startup.value, nullptr);
    }
    Check(opened == ERROR_SUCCESS, "OpenRunStartup");
    auto current = Get(startup.value, StartupValueName);
    if (current == after) return;
    if (current.empty() && !after.empty() &&
        RegQueryValueExW(startup.value, StartupValueName, nullptr, nullptr, nullptr, nullptr) != ERROR_FILE_NOT_FOUND)
        throw std::runtime_error(Utf8(Text("Installer_StartupConflict")));
    Check(current == before, "StartupRegistrationChanged");
    if (after.empty()) {
        auto deleted = RegDeleteValueW(startup.value, StartupValueName);
        Check(deleted == ERROR_SUCCESS || deleted == ERROR_FILE_NOT_FOUND, "DeleteRunStartup");
    } else Set(startup.value, StartupValueName, after);
    Check(RegFlushKey(startup.value) == ERROR_SUCCESS, "FlushRunStartup");
    Log(after.empty() ? L"Removed login startup registration" : L"Registered login startup");
}
void UpdateStartupRegistration(const Record& before, const Record& after) {
    auto& owner = after.owner.empty() ? before.owner : after.owner;
    if (before.systemStartup != after.systemStartup) {
        const auto& root = after.root.empty() ? before.root : after.root;
        CheckSystemExecutable(Owned(root, L"._setup_transaction\\registration"), "SYSTEM_STARTUP_TRANSACTION_NOT_PROTECTED");
        UpdateRunStartup(owner, before.systemStartup, after.systemStartup, StartupRegistryScope::System);
    }
    UpdateRunStartup(owner, before.startup, after.startup);
}
void RestoreRegistration(const Record& record) {
    WriteRegistration(record);
    if (!record.startup.empty()) {
        auto current = ReadRunStartup(record.owner);
        UpdateRunStartup(record.owner, current.empty() ? current : record.startup, record.startup);
    }
}
static std::vector<std::wstring> SplitManaged(std::wstring_view input, wchar_t separator) {
    std::vector<std::wstring> fields;
    for (;;) {
        auto split = input.find(separator);
        fields.emplace_back(input.substr(0, split));
        if (split == std::wstring_view::npos) return fields;
        input.remove_prefix(split + 1);
    }
}
struct ManagedRegistryValue {
    std::wstring key, name;
    bool operator<(const ManagedRegistryValue& other) const {
        int match = _wcsicmp(key.c_str(), other.key.c_str());
        return match ? match < 0 : _wcsicmp(name.c_str(), other.name.c_str()) < 0;
    }
};
struct ManagedService { fs::path executable; std::wstring command; DWORD start; };
struct ManagedResources {
    std::map<ManagedRegistryValue, std::wstring> registry;
    std::map<std::wstring, ManagedService> services;
    std::vector<std::wstring> protocols;
};
static bool ManagedName(std::wstring_view name, std::wstring_view punctuation) {
    return !name.empty() && std::ranges::all_of(name, [&](wchar_t character) {
        return (character >= L'a' && character <= L'z') || (character >= L'A' && character <= L'Z') ||
            (character >= L'0' && character <= L'9') || punctuation.find(character) != std::wstring_view::npos;
    });
}
static ManagedResources ReadManagedResources(const Record& record) {
    ManagedResources result;
    if (record.managed.empty()) return result;
    auto command = Quote((fs::path(record.root) / MainExecutable).wstring()) + L" \"%1\"";
    for (const auto& row : SplitManaged(record.managed, L'\036')) {
        auto fields = SplitManaged(row, L'\037');
        auto code = fields[0];
        if (code == L"F" && fields.size() == 2 && fields[1].starts_with(L".") && ManagedName(fields[1], L"._-")) {
            auto id = ProductId + fields[1];
            auto key = L"Software\\Classes\\" + id;
            result.registry[{key, L""}] = Product;
            result.registry[{key + L"\\shell\\open\\command", L""}] = command;
            result.registry[{L"Software\\Classes\\" + fields[1] + L"\\OpenWithProgids", id}] = L"";
        } else if (code == L"P" && fields.size() == 2 && ManagedName(fields[1], L"+.-")) {
            auto key = L"Software\\Classes\\" + fields[1];
            result.protocols.push_back(key);
            result.registry[{key, L"ESI.Owner"}] = ProductId;
            result.registry[{key, L""}] = L"URL:" + std::wstring(Product);
            result.registry[{key, L"URL Protocol"}] = L"";
            result.registry[{key + L"\\shell\\open\\command", L""}] = command;
        } else if (code == L"R" && fields.size() == 4 && !fields[1].empty() &&
            !fields[1].starts_with(L"\\") && fields[1].find(L':') == std::wstring::npos) {
            result.registry[{L"Software\\" + std::wstring(ProductId) + L"\\" + fields[1], fields[2]}] = fields[3];
        } else if (code == L"S" && fields.size() == 5 && MachineInstall && ManagedName(fields[1], L"_-") &&
            (fields[4] == L"manual" || fields[4] == L"automatic")) {
            auto executable = Owned(record.root, fields[2]);
            auto commandLine = Quote(executable.wstring());
            if (!fields[3].empty()) commandLine += L" " + fields[3];
            result.services[std::wstring(ProductId) + L"." + fields[1]] = {
                std::move(executable), std::move(commandLine),
                static_cast<DWORD>(fields[4] == L"automatic" ? SERVICE_AUTO_START : SERVICE_DEMAND_START)};
        } else throw std::runtime_error("INVALID_MANAGED_INTEGRATION");
    }
    return result;
}
static std::optional<std::wstring> ReadManagedValue(HKEY hive, const std::wstring& path, const std::wstring& name) {
    Key key;
    auto opened = RegOpenKeyExW(hive, path.c_str(), 0, KEY_QUERY_VALUE | RegistrationView, &key.value);
    if (opened == ERROR_FILE_NOT_FOUND || opened == ERROR_PATH_NOT_FOUND) return std::nullopt;
    Check(opened == ERROR_SUCCESS, "OpenManagedRegistry");
    DWORD type = 0;
    auto result = RegQueryValueExW(key.value, name.c_str(), nullptr, &type, nullptr, nullptr);
    if (result == ERROR_FILE_NOT_FOUND) return std::nullopt;
    Check(result == ERROR_SUCCESS, "ReadManagedRegistry");
    if (type != REG_SZ) throw OperationError(ERROR_ALREADY_EXISTS, "MANAGED_REGISTRY_VALUE_CONFLICT");
    return Get(key.value, name.c_str());
}
using ServiceHandle = std::unique_ptr<std::remove_pointer_t<SC_HANDLE>, decltype(&CloseServiceHandle)>;
static ServiceHandle ServiceManager(DWORD access) {
    ServiceHandle manager(OpenSCManagerW(nullptr, nullptr, access), CloseServiceHandle);
    Check(manager != nullptr, "OpenSetupServiceManager");
    return manager;
}
static std::wstring ServiceCommand(SC_HANDLE service) {
    DWORD bytes = 0;
    QueryServiceConfigW(service, nullptr, 0, &bytes);
    Check(bytes != 0, "ReadSetupServiceSize");
    std::vector<unsigned char> buffer(bytes);
    auto config = reinterpret_cast<QUERY_SERVICE_CONFIGW*>(buffer.data());
    Check(QueryServiceConfigW(service, config, bytes, &bytes) != 0, "ReadSetupService");
    if (config->dwServiceType != SERVICE_WIN32_OWN_PROCESS ||
        _wcsicmp(config->lpServiceStartName, L"NT AUTHORITY\\LocalService") != 0)
        return {};
    return config->lpBinaryPathName;
}
static void StopService(SC_HANDLE service) {
    SERVICE_STATUS state{};
    if (!ControlService(service, SERVICE_CONTROL_STOP, &state) && GetLastError() != ERROR_SERVICE_NOT_ACTIVE &&
        GetLastError() != ERROR_SERVICE_CANNOT_ACCEPT_CTRL) Check(false, "StopSetupService");
    const auto timeout = GetTickCount64() + 20000;
    for (;;) {
        Check(QueryServiceStatus(service, &state) != 0, "QuerySetupService");
        if (state.dwCurrentState == SERVICE_STOPPED) return;
        if (GetTickCount64() >= timeout) throw OperationError(ERROR_SERVICE_REQUEST_TIMEOUT, "SETUP_SERVICE_STOP_TIMEOUT");
        Sleep(200);
    }
}
static bool TrustedServicePathAccount(PSID account) {
    if (!account || !IsValidSid(account)) return false;
    if (IsWellKnownSid(account, WinLocalSystemSid) || IsWellKnownSid(account, WinBuiltinAdministratorsSid)) return true;
    wchar_t* sid = nullptr;
    if (!ConvertSidToStringSidW(account, &sid)) return false;
    std::unique_ptr<wchar_t, decltype(&LocalFree)> text(sid, LocalFree);
    return std::wstring_view(text.get()) == L"S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464";
}
static bool ProtectedServicePath(const fs::path& path, DWORD prohibited) {
    DWORD attributes = GetFileAttributesW(path.c_str());
    if (attributes == INVALID_FILE_ATTRIBUTES || (attributes & FILE_ATTRIBUTE_REPARSE_POINT)) return false;
    PSID owner = nullptr;
    PACL acl = nullptr;
    PSECURITY_DESCRIPTOR descriptor = nullptr;
    auto status = GetNamedSecurityInfoW(path.c_str(), SE_FILE_OBJECT,
        OWNER_SECURITY_INFORMATION | DACL_SECURITY_INFORMATION, &owner, nullptr, &acl, nullptr, &descriptor);
    std::unique_ptr<void, decltype(&LocalFree)> security(descriptor, LocalFree);
    if (status != ERROR_SUCCESS || !acl || !TrustedServicePathAccount(owner)) return false;
    GENERIC_MAPPING mapping{FILE_GENERIC_READ, FILE_GENERIC_WRITE, FILE_GENERIC_EXECUTE, FILE_ALL_ACCESS};
    for (DWORD i = 0; i < acl->AceCount; ++i) {
        void* entry = nullptr;
        if (!GetAce(acl, i, &entry)) return false;
        auto header = static_cast<const ACE_HEADER*>(entry);
        if (header->AceFlags & INHERIT_ONLY_ACE) continue;
        switch (header->AceType) {
            case ACCESS_DENIED_ACE_TYPE: case ACCESS_DENIED_OBJECT_ACE_TYPE:
            case ACCESS_DENIED_CALLBACK_ACE_TYPE: case ACCESS_DENIED_CALLBACK_OBJECT_ACE_TYPE:
                continue;
            case ACCESS_ALLOWED_ACE_TYPE: {
                auto access = static_cast<ACCESS_ALLOWED_ACE*>(entry);
                auto mask = access->Mask;
                MapGenericMask(&mask, &mapping);
                if ((mask & prohibited) && !TrustedServicePathAccount(&access->SidStart)) return false;
                break;
            }
            default: return false;
        }
    }
    return true;
}
void CheckSystemExecutable(const fs::path& executable, const char* error) {
    constexpr DWORD replace = WRITE_DAC | WRITE_OWNER | DELETE | FILE_WRITE_ATTRIBUTES | FILE_WRITE_EA;
    bool protectedPath = ProtectedServicePath(executable, replace | FILE_WRITE_DATA | FILE_APPEND_DATA);
    auto directory = executable.parent_path();
    protectedPath = protectedPath && ProtectedServicePath(directory,
        replace | FILE_DELETE_CHILD | FILE_ADD_FILE | FILE_ADD_SUBDIRECTORY);
    for (auto parent = directory.parent_path(); protectedPath && !parent.empty(); parent = parent.parent_path()) {
        protectedPath = ProtectedServicePath(parent, replace | FILE_DELETE_CHILD);
        if (parent == parent.root_path()) break;
    }
    if (!protectedPath)
        throw OperationError(ERROR_ACCESS_DENIED, std::string(error) + " " + Utf8(executable.wstring()));
}
void StopManagedServices(const Record& record) {
    auto resources = ReadManagedResources(record);
    if (resources.services.empty()) return;
    auto manager = ServiceManager(SC_MANAGER_CONNECT);
    for (const auto& [name, wanted] : resources.services) {
        ServiceHandle service(OpenServiceW(manager.get(), name.c_str(), SERVICE_QUERY_CONFIG | SERVICE_QUERY_STATUS | SERVICE_STOP),
            CloseServiceHandle);
        if (!service && GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST) continue;
        Check(service != nullptr, "OpenSetupService");
        if (ServiceCommand(service.get()) == wanted.command) StopService(service.get());
    }
}
void UpdateManagedRegistration(const Record& before, const Record& after) {
    auto old = ReadManagedResources(before);
    auto next = ReadManagedResources(after);
    for (const auto& [name, service] : next.services) CheckSystemExecutable(service.executable, "SETUP_SERVICE_PATH_NOT_PROTECTED");
    const auto& owner = after.owner.empty() ? before.owner : after.owner;
    for (const auto& root : next.protocols) {
        HKEY hive;
        auto path = RegistrationPath(owner, root.c_str(), hive);
        auto marker = ReadManagedValue(hive, path, L"ESI.Owner");
        auto commandKey = root + L"\\shell\\open\\command";
        auto command = ReadManagedValue(hive, path + L"\\shell\\open\\command", L"");
        if ((marker && *marker != ProductId) ||
            (!marker && command && *command != next.registry.at({commandKey, L""})))
            throw OperationError(ERROR_ALREADY_EXISTS, "SETUP_PROTOCOL_CONFLICT");
    }
    for (const auto& [entry, value] : old.registry) {
        if (next.registry.contains(entry)) continue;
        HKEY hive;
        auto path = RegistrationPath(owner, entry.key.c_str(), hive);
        try {
            if (ReadManagedValue(hive, path, entry.name) != std::optional(value)) continue;
        } catch (const OperationError& error) {
            if (error.code == ERROR_ALREADY_EXISTS) continue;
            throw;
        }
        Key key;
        Check(RegOpenKeyExW(hive, path.c_str(), 0, KEY_SET_VALUE | RegistrationView, &key.value) == ERROR_SUCCESS, "OpenManagedRegistry");
        auto result = RegDeleteValueW(key.value, entry.name.c_str());
        Check(result == ERROR_SUCCESS || result == ERROR_FILE_NOT_FOUND, "DeleteManagedRegistryValue");
        Check(RegFlushKey(key.value) == ERROR_SUCCESS, "FlushManagedRegistry");
    }
    for (const auto& [entry, value] : next.registry) {
        HKEY hive;
        auto path = RegistrationPath(owner, entry.key.c_str(), hive);
        auto current = ReadManagedValue(hive, path, entry.name);
        if (current == std::optional(value)) continue;
        auto baseline = old.registry.find(entry);
        if (current && (baseline == old.registry.end() || *current != baseline->second))
            throw OperationError(ERROR_ALREADY_EXISTS, "MANAGED_REGISTRY_VALUE_CONFLICT");
        Key key;
        Check(RegCreateKeyExW(hive, path.c_str(), 0, nullptr, 0, KEY_SET_VALUE | RegistrationView, nullptr, &key.value, nullptr) ==
            ERROR_SUCCESS, "CreateManagedRegistry");
        Set(key.value, entry.name.c_str(), value);
        Check(RegFlushKey(key.value) == ERROR_SUCCESS, "FlushManagedRegistry");
    }
    if (!old.registry.empty() || !next.registry.empty()) SHChangeNotify(SHCNE_ASSOCCHANGED, SHCNF_IDLIST, nullptr, nullptr);
    if (old.services.empty() && next.services.empty()) return;
    auto manager = ServiceManager(SC_MANAGER_CONNECT | SC_MANAGER_CREATE_SERVICE);
    constexpr DWORD access = SERVICE_QUERY_CONFIG | SERVICE_CHANGE_CONFIG | SERVICE_QUERY_STATUS | SERVICE_STOP | SERVICE_START | DELETE;
    for (const auto& [name, wanted] : old.services) {
        if (next.services.contains(name)) continue;
        ServiceHandle service(OpenServiceW(manager.get(), name.c_str(), access), CloseServiceHandle);
        if (!service && GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST) continue;
        Check(service != nullptr, "OpenSetupService");
        if (ServiceCommand(service.get()) != wanted.command) continue;
        StopService(service.get());
        Check(DeleteService(service.get()) != 0 || GetLastError() == ERROR_SERVICE_MARKED_FOR_DELETE, "RemoveSetupService");
    }
    for (const auto& [name, wanted] : next.services) {
        ServiceHandle service(OpenServiceW(manager.get(), name.c_str(), access), CloseServiceHandle);
        if (!service && GetLastError() == ERROR_SERVICE_DOES_NOT_EXIST) {
            service.reset(CreateServiceW(manager.get(), name.c_str(), name.c_str(), access, SERVICE_WIN32_OWN_PROCESS,
                wanted.start, SERVICE_ERROR_NORMAL, wanted.command.c_str(), nullptr, nullptr, nullptr, L"NT AUTHORITY\\LocalService", nullptr));
            Check(service != nullptr, "CreateSetupService");
        } else {
            Check(service != nullptr, "OpenSetupService");
            auto current = ServiceCommand(service.get());
            auto baseline = old.services.find(name);
            if (current != wanted.command && (baseline == old.services.end() || current != baseline->second.command))
                throw OperationError(ERROR_ALREADY_EXISTS, "SETUP_SERVICE_CONFLICT");
            Check(ChangeServiceConfigW(service.get(), SERVICE_NO_CHANGE, wanted.start, SERVICE_NO_CHANGE, wanted.command.c_str(),
                nullptr, nullptr, nullptr, nullptr, nullptr, nullptr) != 0, "UpdateSetupService");
        }
        if (wanted.start == SERVICE_AUTO_START)
            Check(StartServiceW(service.get(), 0, nullptr) != 0 || GetLastError() == ERROR_SERVICE_ALREADY_RUNNING, "StartSetupService");
    }
}
static void DeleteRegistration(const Record& record) {
    HKEY hive;
    auto path = RegistrationPath(record.owner, UninstallKey, hive);
    DeleteRegistrationTree(hive, path);
    path = RegistrationPath(record.owner, AppPathKey, hive);
    Key app;
    if (RegOpenKeyExW(hive, path.c_str(), 0, KEY_READ | RegistrationView, &app.value) == ERROR_SUCCESS && Same(Get(app.value, nullptr), fs::path(record.root) / MainExecutable)) {
        RegCloseKey(app.value); app.value = nullptr;
        DeleteRegistrationTree(hive, path);
    }
    Check(RegFlushKey(hive) == ERROR_SUCCESS, "FlushInstallRegistration");
}
void RemoveRegistration(const Record& record) {
    auto existing = ReadRegistration(record.owner);
    if (!existing || existing.id != record.id || !Same(existing.root, record.root)) throw std::runtime_error("INSTALL_ID_MISMATCH");
    UpdateStartupRegistration(existing, {});
    UpdateManagedRegistration(existing, {});
    DeleteRegistration(record);
}
void RestoreTransactionRegistration(const Record& before, const Record& operation) {
    const auto valid = [&](const std::wstring& command) {
        return command.empty() || RunStartupTargets(command, before.startupTarget) ||
            RunStartupTargets(command, ConfiguredStartupTarget(operation.root, false)) ||
            RunStartupTargets(command, (fs::path(operation.root) / MainExecutable).wstring());
    };
    if (!valid(before.startup) || !valid(before.systemStartup))
        throw std::runtime_error("INVALID_STARTUP_REGISTRATION");
    HKEY hive;
    auto path = RegistrationPath(operation.owner, UninstallKey, hive);
    {
        Key key;
        auto result = RegOpenKeyExW(hive, path.c_str(), 0, KEY_QUERY_VALUE | RegistrationView, &key.value);
        if (result == ERROR_SUCCESS) {
            auto id = Get(key.value, L"InstallId"), owner = Get(key.value, L"OwnerSid"), root = Get(key.value, L"InstallLocation");
            if ((!id.empty() && id != operation.id) || (!MachineInstall && !owner.empty() && owner != operation.owner)
                || (!root.empty() && !Same(root, operation.root))) throw std::runtime_error("INSTALL_ID_MISMATCH");
        } else Check(result == ERROR_FILE_NOT_FOUND || result == ERROR_PATH_NOT_FOUND, "ReadInstallRegistration");
    }
    UpdateManagedRegistration(operation, before);
    if (before) WriteRegistration(before);
    else DeleteRegistration(operation);
    if (before.startup != operation.startup && ReadRunStartup(operation.owner) == operation.startup)
        UpdateRunStartup(operation.owner, operation.startup, before.startup);
    if (before.systemStartup != operation.systemStartup &&
        ReadRunStartup(operation.owner, StartupRegistryScope::System) == operation.systemStartup) {
        CheckSystemExecutable(Owned(operation.root, L"._setup_transaction\\registration"), "SYSTEM_STARTUP_TRANSACTION_NOT_PROTECTED");
        UpdateRunStartup(operation.owner, operation.systemStartup, before.systemStartup, StartupRegistryScope::System);
    }
}
std::wstring ExpandInstallDirectory(std::wstring value, const fs::path& root) {
    constexpr std::wstring_view token = L"{installDir}";
    auto directory = root.wstring();
    for (size_t position = 0; (position = value.find(token, position)) != std::wstring::npos; position += directory.size())
        value.replace(position, token.size(), directory);
    return value;
}
std::wstring StartupTarget(const fs::path& root, const std::wstring& executable) {
    if (executable.empty()) return {};
    auto path = fs::path(executable).make_preferred();
    if (!Same(path.extension(), L".exe")) return {};
    if (path.is_absolute()) return path.lexically_normal().wstring();
    return Owned(root, path.wstring()).wstring();
}
std::wstring ConfiguredStartupTarget(const fs::path& root, bool checkExternal) {
    try {
        auto target = StartupTarget(root, ExpandInstallDirectory(StartupExecutable, root));
        if (target.empty() || !checkExternal) return target;
        auto arguments = ConfiguredStartupArguments(root);
        if (Quote(target).size() + (arguments.empty() ? 0 : arguments.size() + 1) > 260) return {};
        auto directory = root.lexically_normal().make_preferred().wstring() + L'\\';
        bool installedPath = _wcsnicmp(target.c_str(), directory.c_str(), directory.size()) == 0;
        return installedPath || fs::is_regular_file(target) ? target : std::wstring{};
    } catch (const std::exception&) { return {}; }
}
std::wstring ConfiguredStartupArguments(const fs::path& root) {
    std::wstring arguments;
    for (const auto* value : StartupArguments) {
        if (!arguments.empty()) arguments += L' ';
        arguments += Quote(ExpandInstallDirectory(value, root));
    }
    return arguments;
}
void Shortcut(const std::wstring& executable, const std::wstring& destination) {
    IShellLinkW* raw = nullptr;
    Check(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&raw))), "CoCreateInstance");
    std::unique_ptr<IShellLinkW, void(*)(IShellLinkW*)> link(raw, [](auto p) { p->Release(); });
    Check(SUCCEEDED(link->SetPath(executable.c_str())), "SetPath");
    Check(SUCCEEDED(link->SetWorkingDirectory(fs::path(executable).parent_path().c_str())), "SetWorkingDirectory");
    Check(SUCCEEDED(link->SetDescription(Product)), "SetDescription");
    IPropertyStore* properties = nullptr;
    Check(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&properties))), "IPropertyStore");
    std::unique_ptr<IPropertyStore, void(*)(IPropertyStore*)> store(properties, [](auto p) { p->Release(); });
    PROPVARIANT identifier{};
    Check(SUCCEEDED(InitPropVariantFromString(AppUserModelId, &identifier)), "InitPropVariant");
    HRESULT result = store->SetValue(PKEY_AppUserModel_ID, identifier);
    PropVariantClear(&identifier);
    Check(SUCCEEDED(result) && SUCCEEDED(store->Commit()), "SetAppId");
    IPersistFile* persisted = nullptr;
    Check(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persisted))), "IPersistFile");
    std::unique_ptr<IPersistFile, void(*)(IPersistFile*)> file(persisted, [](auto p) { p->Release(); });
    fs::create_directories(fs::path(destination).parent_path());
    auto temporary = destination + L"." + Guid() + L".lnk";
    try {
        Check(SUCCEEDED(file->Save(temporary.c_str(), TRUE)), "SaveShortcut");
        Check(MoveFileExW(temporary.c_str(), destination.c_str(), MOVEFILE_REPLACE_EXISTING | MOVEFILE_WRITE_THROUGH) != 0, "MoveShortcut");
    } catch (...) { DeleteFileW(temporary.c_str()); throw; }
}
bool ShortcutTargets(const std::wstring& destination, const std::wstring& executable) {
    try {
        IShellLinkW* raw = nullptr;
        Check(SUCCEEDED(CoCreateInstance(CLSID_ShellLink, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&raw))), "CoCreateInstance");
        std::unique_ptr<IShellLinkW, void(*)(IShellLinkW*)> link(raw, [](auto p) { p->Release(); });
        IPersistFile* persisted = nullptr;
        Check(SUCCEEDED(link->QueryInterface(IID_PPV_ARGS(&persisted))), "IPersistFile");
        std::unique_ptr<IPersistFile, void(*)(IPersistFile*)> file(persisted, [](auto p) { p->Release(); });
        Check(SUCCEEDED(file->Load(destination.c_str(), STGM_READ)), "LoadShortcut");
        wchar_t target[32768]{};
        Check(link->GetPath(target, 32768, nullptr, 0) == S_OK, "GetShortcutPath");
        return Same(target, executable);
    } catch (...) { return false; }
}
bool CanWrite(const fs::path& root) {
    auto existing = root;
    while (!fs::exists(existing) && existing != existing.parent_path()) existing = existing.parent_path();
    auto path = existing / (L".setup-probe-" + Guid());
    Handle probe(CreateFileW(path.c_str(), GENERIC_WRITE | DELETE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_TEMPORARY | FILE_FLAG_DELETE_ON_CLOSE, nullptr));
    return probe.value != INVALID_HANDLE_VALUE;
}
DWORD Run(const std::wstring& executable, const std::wstring& arguments, bool elevate, bool wait) {
    HANDLE process = nullptr;
    if (elevate) {
        SHELLEXECUTEINFOW start{ sizeof(start) };
        start.fMask = SEE_MASK_NOCLOSEPROCESS | SEE_MASK_NOASYNC;
        start.lpVerb = L"runas";
        start.lpFile = executable.c_str();
        start.lpParameters = arguments.c_str();
        start.nShow = SW_HIDE;
        if (!ShellExecuteExW(&start)) {
            if (GetLastError() == ERROR_CANCELLED) throw OperationError(ERROR_CANCELLED, "INSTALL_CANCELLED");
            Check(false, "ShellExecuteEx");
        }
        process = start.hProcess;
    } else {
        std::wstring command = Quote(executable) + L" " + arguments;
        STARTUPINFOW startup{ sizeof(startup) };
        PROCESS_INFORMATION information{};
        if (!CreateProcessW(executable.c_str(), command.data(), nullptr, nullptr, FALSE, CREATE_NO_WINDOW, nullptr,
            fs::path(executable).parent_path().c_str(), &startup, &information)) {
            if (GetLastError() == ERROR_ELEVATION_REQUIRED)
                throw OperationError(ERROR_ELEVATION_REQUIRED, "SETUP_ELEVATION_REQUIRED");
            Check(false, "CreateProcess");
        }
        CloseHandle(information.hThread);
        process = information.hProcess;
    }
    Handle child(process);
    Check(process != nullptr, "ChildProcess");
    if (!wait) return 0;
    Check(WaitForSingleObject(process, INFINITE) == WAIT_OBJECT_0, "WaitForSingleObject");
    DWORD exitCode = 1;
    Check(GetExitCodeProcess(process, &exitCode) != 0, "GetExitCodeProcess");
    return exitCode;
}
bool PostActionEnabled(const PostActionSetting& action, std::optional<bool> choice) {
    return action.mode == PostActionPolicy::Required ||
        (action.mode != PostActionPolicy::Disabled && choice.value_or(action.mode == PostActionPolicy::Checked));
}
void StartPostAction(const PostActionSetting& action, const std::wstring& root, const wchar_t* name) noexcept {
    try {
        std::wstring expanded(32767, L'\0');
        DWORD length = ExpandEnvironmentStringsW(action.executable, expanded.data(), static_cast<DWORD>(expanded.size()));
        Check(length != 0 && length <= expanded.size(), "ExpandPostActionExecutable");
        expanded.resize(length - 1);
        constexpr std::wstring_view installPrefix = L"{installDir}";
        fs::path executable;
        if (expanded.starts_with(installPrefix) && expanded.size() > installPrefix.size() &&
            (expanded[installPrefix.size()] == L'\\' || expanded[installPrefix.size()] == L'/')) {
            executable = Owned(root, expanded.substr(installPrefix.size() + 1));
        } else {
            executable = fs::path(expanded);
            if (!executable.is_absolute()) {
                if (executable.empty() || executable != executable.filename() || executable == L"." || executable == L"..")
                    throw std::runtime_error("INVALID_POST_ACTION_EXECUTABLE");
                if (!executable.has_extension()) executable += L".exe";
                wchar_t system[MAX_PATH]{};
                UINT size = GetSystemDirectoryW(system, MAX_PATH);
                Check(size != 0 && size < MAX_PATH, "GetSystemDirectory");
                executable = fs::path(system) / executable;
            }
        }
        Run(executable.wstring(), ExpandInstallDirectory(action.arguments, root), false, false);
        Log(std::wstring(L"Started ") + name + L" command");
    } catch (const std::exception& error) {
        Log(std::wstring(name) + L" command could not start: " + Wide(error.what()));
    }
}
bool VerifyPublisher(const std::wstring& path, HANDLE image) {
    if (TrustedPublishers.empty()) return false;
    LARGE_INTEGER start{};
    if (!SetFilePointerEx(image, start, nullptr, FILE_BEGIN)) return false;
    WINTRUST_FILE_INFO file{sizeof(file), path.c_str(), image, nullptr};
    WINTRUST_DATA trust{};
    trust.cbStruct = sizeof(trust);
    trust.dwUIChoice = WTD_UI_NONE;
    trust.fdwRevocationChecks = WTD_REVOKE_WHOLECHAIN;
    trust.dwUnionChoice = WTD_CHOICE_FILE;
    trust.pFile = &file;
    trust.dwStateAction = WTD_STATEACTION_VERIFY;
    trust.dwProvFlags = WTD_REVOCATION_CHECK_CHAIN_EXCLUDE_ROOT;
    GUID policy = WINTRUST_ACTION_GENERIC_VERIFY_V2;
    bool valid = false;
    if (WinVerifyTrust(nullptr, &policy, &trust) == ERROR_SUCCESS) {
        auto provider = WTHelperProvDataFromStateData(trust.hWVTStateData);
        auto signer = provider ? WTHelperGetProvSignerFromChain(provider, 0, FALSE, 0) : nullptr;
        unsigned char digest[32]{};
        DWORD size = sizeof(digest);
        if (signer && signer->csCertChain &&
            CertGetCertificateContextProperty(signer->pasCertChain[0].pCert, CERT_SHA256_HASH_PROP_ID, digest, &size) &&
            size == sizeof(digest)) {
            wchar_t hex[65]{};
            constexpr wchar_t digits[] = L"0123456789ABCDEF";
            for (size_t i = 0; i < sizeof(digest); ++i) {
                hex[i * 2] = digits[digest[i] >> 4];
                hex[i * 2 + 1] = digits[digest[i] & 15];
            }
            valid = std::ranges::any_of(TrustedPublishers, [&](const auto* pin) { return _wcsicmp(hex, pin) == 0; });
        }
    }
    trust.dwStateAction = WTD_STATEACTION_CLOSE;
    WinVerifyTrust(nullptr, &policy, &trust);
    return valid;
}
DWORD RunTrustedElevation(const Options& options, const std::wstring& executable, const std::wstring& arguments, bool wait) {
    RequireElevation(options);
    Handle image(CreateFileW(executable.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
        FILE_ATTRIBUTE_NORMAL, nullptr));
    if (image.value == INVALID_HANDLE_VALUE)
        throw OperationError(ERROR_INVALID_IMAGE_HASH, "SETUP_ELEVATION_REQUIRES_TRUSTED_SIGNATURE");
    std::wstring canonical(32768, L'\0');
    auto size = GetFinalPathNameByHandleW(image.value, canonical.data(), static_cast<DWORD>(canonical.size()), FILE_NAME_NORMALIZED);
    if (!size || size >= canonical.size())
        throw OperationError(ERROR_INVALID_NAME, "SETUP_ELEVATION_PATH_UNAVAILABLE");
    canonical.resize(size);
    if (canonical.starts_with(L"\\\\?\\UNC\\"))
        throw OperationError(ERROR_INVALID_NAME, "SETUP_ELEVATION_REQUIRES_LOCAL_FILE");
    if (canonical.starts_with(L"\\\\?\\")) canonical.erase(0, 4);
    if (!VerifyPublisher(canonical, image.value))
        throw OperationError(ERROR_INVALID_IMAGE_HASH, "SETUP_ELEVATION_REQUIRES_TRUSTED_SIGNATURE");
    return Run(canonical, arguments, true, wait);
}
bool SharingConflict(DWORD error) {
    return error == ERROR_SHARING_VIOLATION || error == ERROR_LOCK_VIOLATION;
}
static void ForceStopProcess(const Options& options, DWORD pid, HANDLE process) {
    BOOL critical = FALSE;
    if (pid == GetCurrentProcessId() || WaitForSingleObject(process, 0) != WAIT_TIMEOUT ||
        !IsProcessCritical(process, &critical) || critical) return;
    WCHAR system[MAX_PATH]{};
    UINT length = GetSystemDirectoryW(system, MAX_PATH);
    Check(length != 0 && length < MAX_PATH, "GetSystemDirectory");
    auto taskkill = fs::path(system) / L"taskkill.exe";
    // The caller keeps a handle to the verified process while UAC is pending, so its PID cannot be reused.
    Handle terminate(OpenProcess(PROCESS_TERMINATE, FALSE, pid));
    const bool elevate = !terminate.value && GetLastError() == ERROR_ACCESS_DENIED && !IsUserAnAdmin();
    Log(L"Setup terminating process PID " + std::to_wstring(pid));
    if (elevate) {
        RequireElevation(options);
        Log(L"Administrator approval required to terminate process PID " + std::to_wstring(pid));
    }
    Run(taskkill.wstring(), L"/F /PID " + std::to_wstring(pid), elevate);
    if (WaitForSingleObject(process, 10000) != WAIT_OBJECT_0)
        throw std::runtime_error(Utf8(Text("Installer_CloseApplication")));
}
struct LockOwner {
    std::wstring program;
    std::unique_ptr<Handle> process;
    bool canTerminate;
};
using LockOwners = std::map<DWORD, LockOwner>;
static std::wstring ProcessImage(HANDLE process) {
    std::wstring image(32768, L'\0');
    DWORD size = static_cast<DWORD>(image.size());
    if (!QueryFullProcessImageNameW(process, 0, image.data(), &size)) return {};
    image.resize(size);
    return image;
}
static bool CanForceStop(HANDLE process) {
    BOOL critical = FALSE;
    return IsProcessCritical(process, &critical) && !critical;
}
static void FindInstalledProcesses(const std::wstring& root, LockOwners& owners) {
    auto directory = fs::path(root).lexically_normal().make_preferred().wstring();
    if (directory.empty()) return;
    if (directory.back() != L'\\') directory += L'\\';
    auto setupImage = Self();
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    Check(snapshot.value != INVALID_HANDLE_VALUE, "InstalledProcessSnapshot");
    PROCESSENTRY32W entry{sizeof(entry)};
    for (BOOL more = Process32FirstW(snapshot.value, &entry); more; more = Process32NextW(snapshot.value, &entry)) {
        if (entry.th32ProcessID == GetCurrentProcessId()) continue;
        auto process = std::make_unique<Handle>(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, entry.th32ProcessID));
        if (!process->value) continue;
        auto image = ProcessImage(process->value);
        if (_wcsnicmp(image.c_str(), directory.c_str(), directory.size()) != 0 || Same(image, setupImage)) continue;
        const bool canTerminate = CanForceStop(process->value);
        owners.try_emplace(entry.th32ProcessID, LockOwner{std::move(image), std::move(process), canTerminate});
    }
}
struct RestartManagerSession {
    DWORD id = 0;
    RestartManagerSession() {
        WCHAR key[CCH_RM_SESSION_KEY + 1]{};
        auto status = RmStartSession(&id, 0, key);
        SetLastError(status);
        Check(status == ERROR_SUCCESS, "StartFileLockSession");
    }
    ~RestartManagerSession() { RmEndSession(id); }
};
static void FindFileOwners(const std::vector<fs::path>& files, LockOwners& processes) {
    if (files.empty()) return;
    RestartManagerSession session;
    std::vector<LPCWSTR> paths;
    for (const auto& file : files)
        if ((GetFileAttributesW(file.c_str()) & FILE_ATTRIBUTE_DIRECTORY) == 0) paths.push_back(file.c_str());
    if (paths.empty()) return;
    auto status = RmRegisterResources(session.id, static_cast<UINT>(paths.size()), paths.data(), 0, nullptr, 0, nullptr);
    SetLastError(status);
    Check(status == ERROR_SUCCESS, "RegisterLockedFiles");
    std::vector<RM_PROCESS_INFO> owners;
    for (int attempt = 0; attempt < 4; ++attempt) {
        UINT count = static_cast<UINT>(owners.size()), needed = 0;
        DWORD reboot = 0;
        status = RmGetList(session.id, &needed, &count, owners.empty() ? nullptr : owners.data(), &reboot);
        if (status == ERROR_SUCCESS) {
            owners.resize(count);
            break;
        }
        SetLastError(status);
        Check(status == ERROR_MORE_DATA, "ListFileOwners");
        owners.resize(needed);
    }
    SetLastError(status);
    Check(status == ERROR_SUCCESS, "ResolveFileOwners");
    for (const auto& owner : owners) {
        auto pid = owner.Process.dwProcessId;
        if (pid == GetCurrentProcessId() || processes.contains(pid)) continue;
        auto process = std::make_unique<Handle>(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, pid));
        FILETIME created{}, exit{}, kernel{}, user{};
        bool verified = process->value && GetProcessTimes(process->value, &created, &exit, &kernel, &user) &&
            CompareFileTime(&created, &owner.Process.ProcessStartTime) == 0;
        auto image = verified ? ProcessImage(process->value) : std::wstring{};
        if (image.empty()) image = owner.strAppName;
        bool canTerminate = verified && owner.ApplicationType != RmCritical && owner.ApplicationType != RmService &&
            CanForceStop(process->value);
        processes.try_emplace(pid, LockOwner{std::move(image), std::move(process), canTerminate});
    }
}
static void RequestClose(DWORD pid) {
    EnumWindows([](HWND window, LPARAM id) -> BOOL {
        DWORD owner = 0;
        GetWindowThreadProcessId(window, &owner);
        if (owner == static_cast<DWORD>(id)) PostMessageW(window, WM_CLOSE, 0, 0);
        return TRUE;
    }, static_cast<LPARAM>(pid));
}
void UnlockFiles(const Options& options, const std::vector<fs::path>& files, bool scanInstallDirectory, DWORD access) {
    bool attempted = false;
    for (;;) {
        CheckCancelled(options);
        LockReport report;
        for (const auto& file : files) {
            Handle probe(CreateFileW(file.c_str(), access, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                nullptr, OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OPEN_REPARSE_POINT, nullptr));
            if (probe.value == INVALID_HANDLE_VALUE && SharingConflict(GetLastError())) report.files.push_back(file);
        }
        LockOwners owners;
        if (scanInstallDirectory) FindInstalledProcesses(options.root, owners);
        try { FindFileOwners(report.files, owners); }
        catch (const std::exception& error) {
            if (!options.onLocks) throw;
            Log(Wide(error.what()));
        }
        if (owners.empty() && report.files.empty()) return;
        for (const auto& [pid, owner] : owners) {
            report.programs.push_back(owner.program + L" (PID " + std::to_wstring(pid) + L")");
            report.canTerminate = report.canTerminate || owner.canTerminate;
        }
        if (!options.onLocks) {
            if (options.inUse == InUsePolicy::Restart)
                throw OperationError(ERROR_INSTALL_SUSPEND, "SETUP_RETRY_AFTER_RESTART");
            if (options.inUse == InUsePolicy::Fail || attempted || !report.canTerminate)
                throw OperationError(ERROR_SHARING_VIOLATION, Utf8(Text("Installer_CloseApplication")));
            if (options.inUse == InUsePolicy::Close) {
                attempted = true;
                for (const auto& [pid, owner] : owners) if (owner.canTerminate) RequestClose(pid);
                for (const auto& [pid, owner] : owners)
                    if (owner.canTerminate) WaitForSingleObject(owner.process->value, 5000);
                continue;
            }
        }
        auto choice = options.onLocks ? options.onLocks(report) : LockDecision::Terminate;
        if (choice == LockDecision::Cancel) throw std::runtime_error("INSTALL_CANCELLED");
        if (choice == LockDecision::Retry) continue;
        CheckCancelled(options);
        attempted = true;
        for (const auto& [pid, owner] : owners) {
            if (!owner.canTerminate) continue;
            try { ForceStopProcess(options, pid, owner.process->value); }
            catch (const std::exception& error) {
                if (!options.onLocks) throw;
                Log(Wide(error.what()));
            }
        }
    }
}
void RemoveInstalledFile(const Options& options, const fs::path& file) {
    std::error_code error;
    fs::remove(file, error);
    if (error && SharingConflict(static_cast<DWORD>(error.value()))) {
        UnlockFiles(options, {file});
        fs::remove(file, error);
    }
    if (error) throw fs::filesystem_error("DeleteInstalledFile", file, error);
}
void CloseApplication(const Options& options, bool force) {
    Handle snapshot(CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0));
    Check(snapshot.value != INVALID_HANDLE_VALUE, "ProcessSnapshot");
    PROCESSENTRY32W entry{ sizeof(entry) };
    for (BOOL more = Process32FirstW(snapshot.value, &entry); more; more = Process32NextW(snapshot.value, &entry)) {
        if (entry.th32ProcessID == GetCurrentProcessId()) continue;
        bool companion = std::ranges::any_of(CompanionExecutables, [&](const auto* name) { return _wcsicmp(entry.szExeFile, name) == 0; });
        if (!companion && _wcsicmp(entry.szExeFile, MainExecutable) != 0) continue;
        Handle process(OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION | SYNCHRONIZE, FALSE, entry.th32ProcessID));
        if (process.value == nullptr) continue;
        wchar_t executable[32768]{};
        DWORD size = 32768;
        if (!QueryFullProcessImageNameW(process.value, 0, executable, &size) || !Same(executable, fs::path(options.root) / entry.szExeFile)) continue;
        if (!companion && *ShutdownPipeName) {
            auto pipePath = std::wstring(L"\\\\.\\pipe\\") + ShutdownPipeName;
            WaitNamedPipeW(pipePath.c_str(), 500);
            Handle pipe(CreateFileW(pipePath.c_str(), GENERIC_WRITE, 0, nullptr, OPEN_EXISTING, 0, nullptr));
            ULONG owner = 0;
            if (pipe.value != INVALID_HANDLE_VALUE && GetNamedPipeServerProcessId(pipe.value, &owner) && owner == entry.th32ProcessID) {
                DWORD written = 0;
                WriteFile(pipe.value, ShutdownPipeCommand, static_cast<DWORD>(std::char_traits<char>::length(ShutdownPipeCommand)), &written, nullptr);
            }
        }
        if (!companion) RequestClose(entry.th32ProcessID);
        if (WaitForSingleObject(process.value, companion ? 15000 : 10000) == WAIT_OBJECT_0) continue;
        if (force) ForceStopProcess(options, entry.th32ProcessID, process.value);
        if (WaitForSingleObject(process.value, 0) != WAIT_OBJECT_0)
            throw OperationError(ERROR_SHARING_VIOLATION, Utf8(Text("Installer_CloseApplication")));
    }
}
}
