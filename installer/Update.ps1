param(
    [Parameter(Mandatory)][ValidatePattern('\A[A-Za-z0-9][A-Za-z0-9_.-]{0,127}\z')][string]$ProductId,
    [Parameter(Mandatory, ParameterSetName = 'Publish')][string]$InstallerPath,
    [Parameter(ParameterSetName = 'Publish')][string]$Config,
    [Parameter(Mandatory, ParameterSetName = 'Publish')][uri]$InstallerUrl,
    [Parameter(Mandatory, ParameterSetName = 'Publish')][string]$ManifestPath,
    [Parameter(Mandatory, ParameterSetName = 'Publish')][ValidatePattern('\A[0-9a-fA-F]{40}\z')][string]$SignCertificateThumbprint,
    [Parameter(Mandatory, ParameterSetName = 'Consume')][uri]$ManifestUrl,
    [Parameter(Mandatory, ParameterSetName = 'Consume')][uri]$ManifestSignatureUrl,
    [Parameter(Mandatory, ParameterSetName = 'Consume')][string[]]$TrustedPublisherSha256,
    [Parameter(ParameterSetName = 'Consume')][ValidateSet('user', 'machine')][string]$Scope = 'user',
    [Parameter(ParameterSetName = 'Consume')][switch]$Apply
)
$ErrorActionPreference = 'Stop'

function Assert-Https([uri]$Url) {
    if (-not $Url.IsAbsoluteUri -or $Url.Scheme -ne 'https' -or $Url.UserInfo) { throw 'An HTTPS URL is required.' }
}
function ConvertTo-InstallerVersion([string]$Value) {
    if ($Value -notmatch '\A[0-9]{1,5}\.[0-9]{1,5}\.[0-9]{1,5}(\.[0-9]{1,5})?\z') { throw "Invalid version: $Value" }
    if ($Value.Split('.').Count -eq 3) { $Value += '.0' }
    return [version]$Value
}
function Get-Publisher($Certificate) {
    if (-not $Certificate) { throw 'The signer certificate is missing.' }
    return $Certificate.GetCertHashString([Security.Cryptography.HashAlgorithmName]::SHA256)
}

if ($PSCmdlet.ParameterSetName -eq 'Publish') {
    Assert-Https $InstallerUrl
    Import-Module "$PSScriptRoot/Configuration.psm1" -Force
    $pathSettings = if ($Config) { (Read-InstallerConfig $Config).Settings } else { @{} }
    $pathSettings['productId'] = $ProductId
    $installer = Get-Item -LiteralPath (Expand-InstallerPath $InstallerPath $pathSettings)
    $null = ConvertTo-InstallerVersion $installer.VersionInfo.ProductVersion
    $pathSettings['version'] = $installer.VersionInfo.ProductVersion
    $certificate = Get-Item -LiteralPath "Cert:\CurrentUser\My\$SignCertificateThumbprint"
    $signature = Get-AuthenticodeSignature -LiteralPath $installer.FullName
    if ($signature.Status -ne 'Valid' -or (Get-Publisher $signature.SignerCertificate) -ne (Get-Publisher $certificate)) {
        throw 'The installer must have a valid signature from the manifest signing certificate.'
    }
    $manifest = [ordered]@{
        productId = $ProductId
        version = $installer.VersionInfo.ProductVersion
        installerUrl = $InstallerUrl.AbsoluteUri
        sha256 = (Get-FileHash -LiteralPath $installer.FullName -Algorithm SHA256).Hash
    }
    $bytes = [Text.Encoding]::UTF8.GetBytes(($manifest | ConvertTo-Json -Compress))
    $cms = [Security.Cryptography.Pkcs.SignedCms]::new([Security.Cryptography.Pkcs.ContentInfo]::new($bytes), $true)
    $signer = [Security.Cryptography.Pkcs.CmsSigner]::new($certificate)
    $signer.DigestAlgorithm = [Security.Cryptography.Oid]::new('2.16.840.1.101.3.4.2.1')
    $cms.ComputeSignature($signer, $true)
    $path = $ExecutionContext.SessionState.Path.GetUnresolvedProviderPathFromPSPath((Expand-InstallerPath $ManifestPath $pathSettings))
    [IO.File]::WriteAllBytes($path, $bytes)
    [IO.File]::WriteAllBytes("$path.p7s", $cms.Encode())
    return
}

Assert-Https $ManifestUrl
Assert-Https $ManifestSignatureUrl
if ($TrustedPublisherSha256 | Where-Object { $_ -notmatch '\A[0-9a-fA-F]{64}\z' }) {
    throw 'TrustedPublisherSha256 must contain certificate SHA-256 fingerprints.'
}
$cache = [IO.Directory]::CreateTempSubdirectory('ESI-Update-').FullName
$manifestFile = Join-Path $cache 'update.json'
$signatureFile = Join-Path $cache 'update.p7s'
$installerPath = Join-Path $cache 'Setup.exe'
try {
    Invoke-WebRequest -Uri $ManifestUrl -OutFile $manifestFile -TimeoutSec 60
    Invoke-WebRequest -Uri $ManifestSignatureUrl -OutFile $signatureFile -TimeoutSec 60
    $bytes = [IO.File]::ReadAllBytes($manifestFile)
    $cms = [Security.Cryptography.Pkcs.SignedCms]::new([Security.Cryptography.Pkcs.ContentInfo]::new($bytes), $true)
    $cms.Decode([IO.File]::ReadAllBytes($signatureFile))
    $cms.CheckSignature($false)
    if ($cms.SignerInfos.Count -ne 1 -or (Get-Publisher $cms.SignerInfos[0].Certificate) -notin $TrustedPublisherSha256) {
        throw 'The update manifest signer is not trusted for this product.'
    }
    $manifest = [Text.Encoding]::UTF8.GetString($bytes) | ConvertFrom-Json
    if ($manifest.productId -cne $ProductId -or $manifest.sha256 -notmatch '\A[0-9a-fA-F]{64}\z') {
        throw 'The signed manifest does not identify this product and package.'
    }
    $packageUrl = [uri]$manifest.installerUrl
    Assert-Https $packageUrl
    $target = ConvertTo-InstallerVersion $manifest.version
    $hive = if ($Scope -eq 'machine') { [Microsoft.Win32.RegistryHive]::LocalMachine } else { [Microsoft.Win32.RegistryHive]::CurrentUser }
    $view = if ($Scope -eq 'machine') { [Microsoft.Win32.RegistryView]::Registry64 } else { [Microsoft.Win32.RegistryView]::Default }
    $registry = [Microsoft.Win32.RegistryKey]::OpenBaseKey($hive, $view)
    try {
        $entry = $registry.OpenSubKey("Software\Microsoft\Windows\CurrentVersion\Uninstall\$ProductId")
        if (-not $entry) { throw 'The product is not registered in the selected scope.' }
        try { $installedVersion = [string]$entry.GetValue('DisplayVersion') } finally { $entry.Dispose() }
    } finally { $registry.Dispose() }
    $available = $target -gt (ConvertTo-InstallerVersion $installedVersion)
    if (-not $Apply -or -not $available) {
        return [pscustomobject]@{ Available = $available; InstalledVersion = $installedVersion; Version = $manifest.version }
    }
    Invoke-WebRequest -Uri $packageUrl -OutFile $installerPath -TimeoutSec 300
    $guard = [IO.File]::Open($installerPath, 'Open', 'Read', 'Read')
    try {
        if ((Get-FileHash -InputStream $guard -Algorithm SHA256).Hash -ne $manifest.sha256) {
            throw 'The installer hash does not match the signed update manifest.'
        }
        $signature = Get-AuthenticodeSignature -LiteralPath $installerPath
        if ($signature.Status -ne 'Valid' -or (Get-Publisher $signature.SignerCertificate) -notin $TrustedPublisherSha256 -or
            (ConvertTo-InstallerVersion (Get-Item -LiteralPath $installerPath).VersionInfo.ProductVersion) -ne $target) {
            throw 'The update installer signature or version is invalid.'
        }
        $arguments = '--unattended --update --in-use close --sha256 ' + $manifest.sha256
        $process = Start-Process -FilePath $installerPath -ArgumentList $arguments -PassThru -WindowStyle Hidden
        $process.WaitForExit()
        if ($process.ExitCode -ne 0) { throw "Setup returned exit code $($process.ExitCode)." }
    } finally { $guard.Dispose() }
} finally {
    foreach ($file in @($manifestFile, $signatureFile, $installerPath)) { if ([IO.File]::Exists($file)) { [IO.File]::Delete($file) } }
    [IO.Directory]::Delete($cache)
}
