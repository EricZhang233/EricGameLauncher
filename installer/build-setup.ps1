[CmdletBinding(DefaultParameterSetName = 'Setup')]
param(
    [string]$Config = 'installer.yaml',
    [Parameter(Mandatory, ParameterSetName = 'Setup')]
    [Parameter(ParameterSetName = 'Demo')]
    [string]$PayloadPath,
    [string]$DestinationPath,
    [ValidatePattern('\A[0-9a-fA-F]{40}\z')][string]$SignCertificateThumbprint,
    [string]$TimestampUrl = 'http://timestamp.digicert.com',
    [Parameter(ParameterSetName = 'Setup')][switch]$VerifyRecovery,
    [Parameter(Mandatory, ParameterSetName = 'Demo')][switch]$DemoMode
)
$ErrorActionPreference = 'Stop'
Import-Module "$PSScriptRoot/Configuration.psm1" -Force
$configuration = Read-InstallerConfig $Config
$settings = $configuration.Settings
if ($VerifyRecovery -and $configuration.MachineInstall) { throw 'Recovery fixtures use an isolated per-user registry.' }
if ($SignCertificateThumbprint) {
    $certificate = Get-Item -LiteralPath "Cert:\CurrentUser\My\$SignCertificateThumbprint"
    $publisher = $certificate.GetCertHashString([Security.Cryptography.HashAlgorithmName]::SHA256)
    $settings.trustedPublisherSha256 = @($settings.trustedPublisherSha256) + $publisher
}
$Version = $settings.version
$repo = Join-Path $PSScriptRoot 'native'
$intermediate = Join-Path ([IO.Path]::GetTempPath()) ('EricSoftInstaller-' + [guid]::NewGuid().ToString('N'))
$payload = if ($PayloadPath) { Get-Item -LiteralPath (Expand-InstallerPath $PayloadPath $settings) }
if (-not $DemoMode -and -not $payload) { throw 'A Setup build requires -PayloadPath.' }
if ($DestinationPath) {
    $DestinationPath = Expand-InstallerPath $DestinationPath $settings
} else {
    $parent = if (-not $payload) { (Get-Location).Path }
        elseif ($payload.PSIsContainer) { $payload.Parent.FullName }
        else { $payload.DirectoryName }
    $name = [IO.Path]::GetFileNameWithoutExtension($settings.mainExecutable)
    $suffix = if ($Version) { "_$Version" } else { '' }
    $kind = if ($DemoMode) { 'Demo' } else { 'Setup' }
    $DestinationPath = Join-Path $parent "${name}_$kind$suffix.exe"
}
$destination = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath($DestinationPath)
if ($payload -and ($destination -ieq $payload.FullName -or ($payload.PSIsContainer -and
        $destination.StartsWith($payload.FullName.TrimEnd('\') + '\', [StringComparison]::OrdinalIgnoreCase)))) {
    throw 'The installer destination must be outside the payload.'
}
function Compile([string]$Source, [string]$Name, [string[]]$Extra = @()) {
    $object = Join-Path $intermediate "$Name.obj"
    $sourcePath = if ([IO.Path]::IsPathFullyQualified($Source)) { $Source } else { Join-Path $repo $Source }
    & cl.exe @common @Extra /c $sourcePath "/Fo$object" | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "Native compilation failed: $Source" }
    return $object
}
function Get-DefaultInstallerIcon {
    $path = Join-Path $intermediate 'DefaultInstaller.ico'
    if ([IO.File]::Exists($path)) { return $path }
    if (-not ('InstallerSystemIcon' -as [type])) {
        Add-Type -TypeDefinition @'
using System;
using System.IO;
using System.Runtime.InteropServices;

public static class InstallerSystemIcon {
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr LoadLibraryEx(string path, IntPtr file, uint flags);
    [DllImport("kernel32.dll", CharSet = CharSet.Unicode)]
    private static extern IntPtr FindResource(IntPtr module, IntPtr name, IntPtr type);
    [DllImport("kernel32.dll")] private static extern IntPtr LoadResource(IntPtr module, IntPtr resource);
    [DllImport("kernel32.dll")] private static extern IntPtr LockResource(IntPtr resource);
    [DllImport("kernel32.dll")] private static extern uint SizeofResource(IntPtr module, IntPtr resource);
    [DllImport("kernel32.dll")] private static extern bool FreeLibrary(IntPtr module);

    private static byte[] ReadResource(IntPtr module, int id, int type) {
        IntPtr resource = FindResource(module, (IntPtr)id, (IntPtr)type);
        if (resource == IntPtr.Zero) return Array.Empty<byte>();
        IntPtr data = LockResource(LoadResource(module, resource));
        int size = checked((int)SizeofResource(module, resource));
        if (data == IntPtr.Zero || size == 0) return Array.Empty<byte>();
        byte[] bytes = new byte[size];
        Marshal.Copy(data, bytes, 0, size);
        return bytes;
    }

    public static bool Export(string file, string destination) {
        const uint LoadAsDataFile = 2;
        const int Icon = 3, GroupIcon = 14, MainIconGroup = 1;
        const int HeaderSize = 6, GroupEntrySize = 14, FileEntrySize = 16;
        IntPtr module = LoadLibraryEx(file, IntPtr.Zero, LoadAsDataFile);
        if (module == IntPtr.Zero) return false;
        try {
            byte[] group = ReadResource(module, MainIconGroup, GroupIcon);
            if (group.Length < HeaderSize) return false;
            int count = BitConverter.ToUInt16(group, 4);
            if (count == 0 || group.Length < HeaderSize + count * GroupEntrySize) return false;
            byte[][] frames = new byte[count][];
            for (int index = 0; index < count; index++) {
                int entry = HeaderSize + index * GroupEntrySize;
                int id = BitConverter.ToUInt16(group, entry + 12);
                frames[index] = ReadResource(module, id, Icon);
                if (frames[index].Length == 0) return false;
            }

            using (var writer = new BinaryWriter(File.Create(destination))) {
                writer.Write(group, 0, HeaderSize);
                int offset = HeaderSize + count * FileEntrySize;
                for (int index = 0; index < count; index++) {
                    int entry = HeaderSize + index * GroupEntrySize;
                    // The ICO directory stores a file offset in place of the resource ID.
                    writer.Write(group, entry, 8);
                    writer.Write(frames[index].Length);
                    writer.Write(offset);
                    offset += frames[index].Length;
                }
                foreach (byte[] frame in frames) writer.Write(frame);
            }
            return true;
        } finally { FreeLibrary(module); }
    }
}
'@
    }
    $windowsInstaller = Join-Path $env:SystemRoot 'System32\msiexec.exe'
    if (-not [InstallerSystemIcon]::Export($windowsInstaller, $path)) {
        Add-Type -AssemblyName System.Drawing.Common
        $stream = [IO.File]::Create($path)
        try { [Drawing.SystemIcons]::Application.Save($stream) }
        finally { $stream.Dispose() }
    }
    return $path
}
function Build-Resource([string]$Name, [string]$Uninstaller) {
    $resource = Join-Path $intermediate "$Name.rc"
    $fileVersion = if (-not $Version) { '0.0.0.0' } elseif ($Version.Split('.').Count -eq 3) { $Version + '.0' } else { $Version }
    $lines = @(
        '#include <windows.h>',
        ('104 RCDATA "' + (Join-Path $PSScriptRoot 'LICENSE').Replace('\', '\\') + '"'),
        ('1 24 "' + (Join-Path $repo 'setup/setup.manifest').Replace('\', '\\') + '"'),
        '1 VERSIONINFO', ('FILEVERSION ' + $fileVersion.Replace('.', ',')), ('PRODUCTVERSION ' + $fileVersion.Replace('.', ',')),
        'FILEOS VOS_NT_WINDOWS32', 'FILETYPE VFT_APP', 'BEGIN', 'BLOCK "StringFileInfo"', 'BEGIN', 'BLOCK "040904B0"', 'BEGIN',
        ('VALUE "FileDescription", "' + $settings.productName + ' ' + $Name + '\0"'),
        ('VALUE "ProductName", "' + $settings.productName + '\0"'),
        ('VALUE "ESIVersion", "' + $configuration.EngineVersion + '\0"')
    )
    if ($settings.publisher) { $lines += 'VALUE "CompanyName", "' + $settings.publisher + '\0"' }
    if ($Version) { $lines += ('VALUE "FileVersion", "' + $fileVersion + '\0"'), ('VALUE "ProductVersion", "' + $Version + '\0"') }
    $lines += 'END', 'END', 'BLOCK "VarFileInfo"', 'BEGIN', 'VALUE "Translation", 0x409, 1200', 'END', 'END'
    if ($Uninstaller) { $lines += '102 RCDATA "' + $Uninstaller.Replace('\', '\\') + '"' }
    $baseLines = $lines
    $iconPath = if ($configuration.Icon) { $configuration.Icon } else { Get-DefaultInstallerIcon }
    $lines += '100 ICON "' + $iconPath.Replace('\', '\\') + '"'
    [IO.File]::WriteAllLines($resource, $lines, [Text.UTF8Encoding]::new($false))
    $compiled = Join-Path $intermediate "$Name.res"
    $PSNativeCommandUseErrorActionPreference = $false
    $diagnostics = & rc.exe /nologo /c65001 "/fo$compiled" $resource 2>&1
    if ($LASTEXITCODE -ne 0 -and $configuration.Icon) {
        $lines = $baseLines + ('100 ICON "' + (Get-DefaultInstallerIcon).Replace('\', '\\') + '"')
        [IO.File]::WriteAllLines($resource, $lines, [Text.UTF8Encoding]::new($false))
        $diagnostics = & rc.exe /nologo /c65001 "/fo$compiled" $resource 2>&1
        if ($LASTEXITCODE -eq 0) { $configuration.Icon = $null }
    }
    $diagnostics | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "Native resource compilation failed: $Name" }
    return $compiled
}
function Link([string]$Name, [string[]]$Objects, [string]$Resource, [string]$Subsystem = 'WINDOWS', [string[]]$Libraries = @()) {
    $destination = Join-Path $intermediate "$Name.exe"
    & link.exe /NOLOGO /LTCG /OPT:REF /OPT:ICF /DYNAMICBASE /NXCOMPAT /GUARD:CF "/MACHINE:$($settings.architecture)" "/SUBSYSTEM:$Subsystem" /MANIFEST:NO "/OUT:$destination" @Objects $Resource kernel32.lib user32.lib gdi32.lib gdiplus.lib shell32.lib ole32.lib oleaut32.lib advapi32.lib propsys.lib uuid.lib bcrypt.lib comctl32.lib dwmapi.lib uxtheme.lib version.lib rstrtmgr.lib wintrust.lib crypt32.lib @Libraries | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "Native link failed: $Name" }
    return $destination
}
function Sign-InstallerFile([string]$Path) {
    if (-not $SignCertificateThumbprint) { return }
    & signtool.exe sign /sha1 $SignCertificateThumbprint /fd SHA256 /tr $TimestampUrl /td SHA256 $Path | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "Code signing failed: $Path" }
    & signtool.exe verify /pa /v $Path | Out-Host
    if ($LASTEXITCODE -ne 0) { throw "Signature verification failed: $Path" }
}

New-Item -ItemType Directory -Path $intermediate | Out-Null
try {
    if (-not $DemoMode) {
        $sourceZip = $payload.FullName
        if ($payload.PSIsContainer) {
            if ($payload.Attributes -band [IO.FileAttributes]::ReparsePoint -or
                (Get-ChildItem -LiteralPath $payload.FullName -Recurse -Force | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint })) {
                throw 'The payload directory contains a reparse point.'
            }
            $sourceZip = Join-Path $intermediate 'payload.zip'
            [IO.Compression.ZipFile]::CreateFromDirectory($payload.FullName, $sourceZip)
        }
        $source = [IO.Compression.ZipFile]::OpenRead($sourceZip)
        try { Assert-PayloadEntries $source.Entries $settings } finally { $source.Dispose() }
    }
    $vswhere = Join-Path ${env:ProgramFiles(x86)} 'Microsoft Visual Studio/Installer/vswhere.exe'
    $vcComponent = if ($settings.architecture -eq 'arm64') { 'Microsoft.VisualStudio.Component.VC.Tools.ARM64' } else { 'Microsoft.VisualStudio.Component.VC.Tools.x86.x64' }
    $visualStudio = & $vswhere -latest -products '*' -requires $vcComponent -property installationPath
    if ($LASTEXITCODE -ne 0 -or -not $visualStudio) { throw "Visual C++ $($settings.architecture) build tools are required." }
    Import-Module (Join-Path $visualStudio 'Common7/Tools/Microsoft.VisualStudio.DevShell.dll')
    Enter-VsDevShell -VsInstallPath $visualStudio -SkipAutomaticLocation -DevCmdArguments "-arch=$($settings.architecture) -host_arch=x64" | Out-Null
    $versionHeader = Join-Path $intermediate 'InstallerProfile.h'
    Write-NativeProfile $configuration $versionHeader
    $common = @('/nologo', '/std:c++20', '/O1', '/GL', '/Gy', '/Gw', '/MT', '/EHsc', '/utf-8', '/W4', '/WX', '/DUNICODE', '/D_UNICODE', '/D_WIN32_WINNT=0x0A00', '/DWINVER=0x0A00', '/D_CRT_SECURE_NO_WARNINGS', "/FI$versionHeader")
    $demoDefines = @()
    if ($DemoMode) { $demoDefines += '/DSETUP_DEMO' }
    $shared = Compile 'setup.core/Installation.cpp' 'Installation'
    $window = Compile 'setup/Window.cpp' 'Window' $demoDefines
    $setupDefines = $demoDefines
    $pageObjects = @{}
    foreach ($page in @(
        @{ File = $configuration.HomeFile; Name = 'HomePage'; Define = '/DSETUP_HOME_PAGE' },
        @{ File = $configuration.EulaFile; Name = 'EulaPage'; Define = '/DSETUP_EULA_PAGE' },
        @{ File = $configuration.CustomFile; Name = 'CustomPage'; Define = '/DSETUP_CUSTOM_PAGE' }
    )) {
        if (-not $page.File) { continue }
        $setupDefines += $page.Define
        if (-not $pageObjects.ContainsKey($page.File)) {
            $pageObjects[$page.File] = Compile $page.File $page.Name (@('/I' + (Join-Path $repo 'setup')) + $demoDefines)
        }
    }
    $entry = Compile 'setup/Entry.cpp' 'SetupEntry' $setupDefines
    if ($DemoMode) {
        $resource = Build-Resource 'Demo' ''
        $demoPath = Link 'Demo' (@($shared, $window, $entry) + @($pageObjects.Values)) $resource
        Sign-InstallerFile $demoPath
        $null = [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($destination))
        [IO.File]::Move($demoPath, $destination, $true)
        return Get-Item -LiteralPath $destination
    }
    $transaction = Compile 'setup.core/Transaction.cpp' 'Transaction'
    $uninstall = Compile 'setup.core/Uninstaller.cpp' 'Uninstaller'
    $uninstallEntry = Compile 'setup/Entry.cpp' 'UninstallEntry' @('/DSETUP_UNINSTALL')
    $uninstallResource = Build-Resource 'Uninstall' ''
    $uninstallPath = Link 'Uninstall' @($shared, $transaction, $window, $uninstall, $uninstallEntry) $uninstallResource
    Sign-InstallerFile $uninstallPath
    $install = Compile 'setup.core/Installer.cpp' 'Installer'
    $resource = Build-Resource 'Setup' $uninstallPath
    $installerPath = Link 'Setup' (@($shared, $transaction, $window, $install, $uninstall, $entry) + @($pageObjects.Values)) $resource -Libraries cabinet.lib
    Add-SetupPayload $installerPath $sourceZip $settings
    Sign-InstallerFile $installerPath
    if ($VerifyRecovery) {
        $tests = Compile 'Test/RecoveryTests.cpp' 'RecoveryTests'
        $testShared = Compile 'setup.core/Installation.cpp' 'TestInstallation' @('/DSETUP_RECOVERY_TEST')
        $testPath = Link 'RecoveryTests' @($testShared, $transaction, $install, $uninstall, $tests) $resource 'CONSOLE' -Libraries cabinet.lib
        & $testPath $installerPath
        if ($LASTEXITCODE -ne 0) { throw 'Native transaction recovery tests failed.' }
    }
    $null = [IO.Directory]::CreateDirectory([IO.Path]::GetDirectoryName($destination))
    [IO.File]::Move($installerPath, $destination, $true)
    Get-Item -LiteralPath $destination
} finally {
    Remove-BuildWorkspace $intermediate
}
