[CmdletBinding(DefaultParameterSetName = 'Setup')]
param(
    [string]$Config = (Join-Path $PSScriptRoot 'installer.yaml'),
    [Parameter(Mandatory, ParameterSetName = 'Fetch')]
    [string]$FetchDirectory,
    [Parameter(Mandatory, ParameterSetName = 'Setup')]
    [Parameter(ParameterSetName = 'Demo')]
    [string]$PayloadPath,
    [Parameter(Mandatory, ParameterSetName = 'Demo')]
    [switch]$DemoMode,
    [string]$DestinationPath,
    [string]$SignCertificateThumbprint,
    [string]$TimestampUrl,
    [Parameter(ParameterSetName = 'Setup')]
    [string]$ExportUninstallerPath,
    [Parameter(ParameterSetName = 'Setup')]
    [string]$SignedUninstallerPath,
    [Parameter(ParameterSetName = 'Setup')]
    [switch]$VerifyRecovery
)

$ErrorActionPreference = 'Stop'
$Config = (Get-Item -LiteralPath $Config -ErrorAction Stop).FullName
$entries = @(Get-Content -LiteralPath $Config -Encoding utf8 | Where-Object { $_ -cmatch '^esiVersion[ \t]*:' })
if ($entries.Count -ne 1 -or $entries[0] -cnotmatch '^esiVersion[ \t]*:[ \t]*(["'']?)(main|v[0-9]+\.[0-9]+\.[0-9]+)\1[ \t]*(?:#.*)?$') {
    throw "Expected one top-level esiVersion in $Config (for example, esiVersion: 'v1.0.1' or esiVersion: 'main')."
}
$version = $Matches[2]
$ref = if ($version -ceq 'main') { 'refs/heads/main' } else { "refs/tags/$version" }

function Get-EsiSource([string]$Directory) {
    $PSNativeCommandUseErrorActionPreference = $true
    git init --quiet $Directory
    git -C $Directory fetch --quiet --depth=1 --no-tags https://github.com/EricZhang233/EricSoftInstaller.git $ref
    git -C $Directory checkout --quiet --detach FETCH_HEAD
    if (!(Test-Path -LiteralPath (Join-Path $Directory 'build-setup.ps1') -PathType Leaf)) {
        throw "Missing ESI builder at $ref."
    }
}

if ($PSCmdlet.ParameterSetName -eq 'Fetch') {
    if (Test-Path -LiteralPath $FetchDirectory) { throw "Fetch directory already exists: $FetchDirectory" }
    Get-EsiSource $FetchDirectory
    return
}

$app = Split-Path -Parent $PSScriptRoot
$scratch = if ($env:RUNNER_TEMP) { $env:RUNNER_TEMP } else {
    Join-Path (Split-Path -Parent $app) ".temp/$(Split-Path -Leaf $app)"
}
$oldTemp, $oldTmp = $env:TEMP, $env:TMP
$work = $null
try {
    $env:TEMP = $env:TMP = [IO.Directory]::CreateDirectory($scratch).FullName
    $work = [IO.Directory]::CreateTempSubdirectory('esi-')
    $source = Join-Path $work.FullName 'source'
    Get-EsiSource $source
    $PSBoundParameters['Config'] = $Config
    & (Join-Path $source 'build-setup.ps1') @PSBoundParameters
} finally {
    $env:TEMP, $env:TMP = $oldTemp, $oldTmp
    if ($work) { Remove-Item -LiteralPath $work.FullName -Recurse -Force }
}
