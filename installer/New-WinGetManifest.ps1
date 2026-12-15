param(
    [Parameter(Mandatory)][ValidatePattern('\A[A-Za-z0-9][A-Za-z0-9.-]*\.[A-Za-z0-9][A-Za-z0-9.-]*\z')][string]$PackageIdentifier,
    [Parameter(Mandatory)][string]$Config,
    [Parameter(Mandatory)][string]$InstallerPath,
    [Parameter(Mandatory)][uri]$InstallerUrl,
    [Parameter(Mandatory)][ValidateNotNullOrEmpty()][string]$License,
    [Parameter(Mandatory)][ValidateNotNullOrEmpty()][string]$ShortDescription,
    [ValidateNotNullOrEmpty()][string]$SilentSwitches = '--unattended --in-use close',
    [Parameter(Mandatory)][string]$DestinationPath
)
$ErrorActionPreference = 'Stop'
if (-not $InstallerUrl.IsAbsoluteUri -or $InstallerUrl.Scheme -ne 'https' -or $InstallerUrl.UserInfo) {
    throw 'InstallerUrl must be HTTPS.'
}
Import-Module "$PSScriptRoot/Configuration.psm1" -Force
$profile = Read-InstallerConfig $Config
$settings = $profile.Settings
$installer = Get-Item -LiteralPath (Expand-InstallerPath $InstallerPath $settings)
$version = $installer.VersionInfo.ProductVersion
if (-not $version -or ($settings.version -and $settings.version -ne $version) -or -not $settings.publisher) {
    throw 'Set a publisher and use an installer built with the configured version.'
}
$settings['version'] = $version
function Quote-Yaml([string]$Value) { ConvertTo-Json -InputObject $Value -Compress }
$scope = if ($profile.MachineInstall) { 'machine' } else { 'user' }
$lines = @(
    '# yaml-language-server: $schema=https://aka.ms/winget-manifest.singleton.1.6.0.schema.json'
    "PackageIdentifier: $(Quote-Yaml $PackageIdentifier)"
    "PackageVersion: $(Quote-Yaml $version)"
    'PackageLocale: en-US'
    "Publisher: $(Quote-Yaml $settings.publisher)"
    "PackageName: $(Quote-Yaml $settings.productName)"
    "License: $(Quote-Yaml $License)"
    "ShortDescription: $(Quote-Yaml $ShortDescription)"
    'Installers:'
    "- Architecture: $($settings.architecture)"
    '  InstallerType: exe'
    "  Scope: $scope"
    "  InstallerUrl: $(Quote-Yaml $InstallerUrl.AbsoluteUri)"
    "  InstallerSha256: $((Get-FileHash -LiteralPath $installer.FullName -Algorithm SHA256).Hash)"
    '  InstallerSwitches:'
    "    Silent: $(Quote-Yaml $SilentSwitches)"
    "    SilentWithProgress: $(Quote-Yaml $SilentSwitches)"
    '    InstallLocation: --directory "<INSTALLPATH>"'
    '  AppsAndFeaturesEntries:'
    "  - DisplayName: $(Quote-Yaml $settings.productName)"
    "    Publisher: $(Quote-Yaml $settings.publisher)"
    "    DisplayVersion: $(Quote-Yaml $version)"
    "    ProductCode: $(Quote-Yaml $settings.productId)"
    'ManifestType: singleton'
    'ManifestVersion: 1.6.0'
)
Set-Content -LiteralPath (Expand-InstallerPath $DestinationPath $settings) -Value $lines -Encoding utf8
