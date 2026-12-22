[CmdletBinding()]
param(
    [Parameter(Mandatory)][string]$Builder,
    [Parameter(Mandatory)][string]$Config,
    [Parameter(Mandatory)][string]$PayloadPath,
    [Parameter(Mandatory)][string]$DestinationPath,
    [string]$SignCertificateThumbprint,
    [switch]$VerifyRecovery
)
$ErrorActionPreference = 'Stop'
$Builder = (Get-Item -LiteralPath $Builder).FullName
$Config = (Get-Item -LiteralPath $Config).FullName
$PayloadPath = (Get-Item -LiteralPath $PayloadPath).FullName
Import-Module (Join-Path (Split-Path -Parent $Builder) 'Configuration.psm1') -Force
$profile = Read-InstallerConfig $Config
$DestinationPath = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath(
    (Expand-InstallerPath $DestinationPath $profile.Settings))
$scratchRoot = if ($env:RUNNER_TEMP) { $env:RUNNER_TEMP } else {
    Join-Path (Split-Path -Parent (Split-Path -Parent $PSScriptRoot)) ('.temp/' + $profile.Settings.productName)
}
$scratchRoot = [IO.Path]::GetFullPath($scratchRoot)
$stage = [IO.Directory]::CreateDirectory((Join-Path $scratchRoot ('ess-setup-' + [guid]::NewGuid().ToString('N'))))
$previousTemp = $env:TEMP
$previousTmp = $env:TMP
try {
    $env:TEMP = $env:TMP = $stage.FullName
    $setup = Join-Path $stage.FullName 'EricSoftServices_Setup.exe'
    $expectedHash = $env:ERICSOFT_SERVICES_SETUP_SHA256
    if ($expectedHash -notmatch '\A[0-9a-fA-F]{64}\z') { throw 'Set ERICSOFT_SERVICES_SETUP_SHA256 to the SHA-256 of the approved ESS Setup.' }
    $source = $env:ERICSOFT_SERVICES_SETUP
    if ([IO.File]::Exists($source)) {
        Copy-Item -LiteralPath $source -Destination $setup
    } elseif ($source -cmatch '\Ahttps://github\.com/EricZhang233/EricSoftServices/releases/download/v[0-9.]+/EricSoftServices_Setup_[0-9.]+\.exe\z') {
        Invoke-WebRequest -Uri $source -OutFile $setup -TimeoutSec 90
    } else {
        throw 'Set ERICSOFT_SERVICES_SETUP to a local Setup file or an EricSoftServices GitHub Release asset URL.'
    }
    if ((Get-FileHash -LiteralPath $setup -Algorithm SHA256).Hash -ine $expectedHash) {
        throw 'The approved EricSoftServices Setup SHA-256 does not match.'
    }
    if ((Get-Item -LiteralPath $setup).VersionInfo.ProductName -cne 'EricSoftServices') {
        throw 'The prerequisite Setup must be EricSoftServices.'
    }
    $zip = Join-Path $stage.FullName 'payload.zip'
    if ([IO.Directory]::Exists($PayloadPath)) {
        if ((Get-Item -LiteralPath $PayloadPath).Attributes -band [IO.FileAttributes]::ReparsePoint -or
            (Get-ChildItem -LiteralPath $PayloadPath -Recurse -Force | Where-Object { $_.Attributes -band [IO.FileAttributes]::ReparsePoint })) {
            throw 'The payload directory contains a reparse point.'
        }
        [IO.Compression.ZipFile]::CreateFromDirectory($PayloadPath, $zip)
    } else {
        Copy-Item -LiteralPath $PayloadPath -Destination $zip
    }
    $archive = [IO.Compression.ZipFile]::Open($zip, 'Update')
    try {
        if ($archive.GetEntry('EricSoftServices_Setup.exe')) { throw 'Payload already contains an ESS setup.' }
        $null = [IO.Compression.ZipFileExtensions]::CreateEntryFromFile($archive, $setup, 'EricSoftServices_Setup.exe')
    } finally { $archive.Dispose() }

    $yaml = [IO.File]::ReadAllText($Config)
    $yaml = [regex]::Replace($yaml, '(?m)^version:[^\r\n]*(?:\r?\n[ \t]+[^\r\n]*)*', "version: '$($profile.Settings.version)'")
    foreach ($key in @('icon', 'homeFile', 'eulaFile', 'customFile')) {
        $value = $profile.Settings[$key]
        if (!$value) { continue }
        $asset = Join-Path (Split-Path -Parent $Config) $value
        if (![IO.File]::Exists($asset)) { continue }
        $suffix = [IO.Path]::GetExtension($asset)
        $file = $key + $suffix
        Copy-Item -LiteralPath $asset -Destination (Join-Path $stage.FullName $file)
        $yaml = [regex]::Replace($yaml, "(?m)^${key}:[^\r\n]*", "${key}: '$file'")
    }
    if ($yaml -match '(?m)^prerequisites:') { throw 'The app profile already defines prerequisites.' }
    $yaml += @"

prerequisites:
  - name: EricSoftServices
    registryKey: 'HKLM\Software\Microsoft\Windows\CurrentVersion\Uninstall\EricSoftServices'
    registryValue: InstallLocation
    package: EricSoftServices_Setup.exe
    arguments: '--quiet --no-desktop --no-start-menu'
    sha256: '$expectedHash'

"@
    $stagedConfig = Join-Path $stage.FullName 'installer.yaml'
    [IO.File]::WriteAllText($stagedConfig, $yaml)
    $arguments = @{
        Config = $stagedConfig
        PayloadPath = $zip
        DestinationPath = $DestinationPath
        VerifyRecovery = $VerifyRecovery
    }
    if ($SignCertificateThumbprint) { $arguments.SignCertificateThumbprint = $SignCertificateThumbprint }
    & $Builder @arguments
} finally {
    $env:TEMP = $previousTemp
    $env:TMP = $previousTmp
    $stage.Refresh()
    if ($stage.Exists -and $stage.Parent.FullName -eq $scratchRoot -and
        !($stage.Attributes -band [IO.FileAttributes]::ReparsePoint)) {
        Remove-Item -LiteralPath $stage.FullName -Recurse -Force
    }
}
