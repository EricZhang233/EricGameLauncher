$ErrorActionPreference = 'Stop'
Import-Module "$PSScriptRoot/../../.github/scripts/ReleaseTools.psm1" -Force
Import-Module "$PSScriptRoot/TestWorkspace.psm1" -Force
$repo = [IO.Path]::GetFullPath((Join-Path $PSScriptRoot '../..'))
$root = New-EglTestDirectory 'EGL.Installer.'
$metadata = Get-EglBuildMetadata
$checks = 0
function Check([bool]$Condition, [string]$Name) { if (-not $Condition) { throw "FAIL $Name" }; $script:checks++; Write-Output "PASS $Name" }
function Invoke-Process([string]$File, [string[]]$Arguments, [int]$ExpectedExit = 0) {
    $start = [Diagnostics.ProcessStartInfo]::new($File)
    $start.UseShellExecute = $false
    $start.CreateNoWindow = $true
    $start.RedirectStandardOutput = $true
    $start.RedirectStandardError = $true
    $start.Environment['DOTNET_ROOT'] = Join-Path $root 'missing-dotnet'
    foreach ($argument in $Arguments) { $start.ArgumentList.Add($argument) }
    $process = [Diagnostics.Process]::Start($start)
    try {
        $output = $process.StandardOutput.ReadToEndAsync()
        $errorOutput = $process.StandardError.ReadToEndAsync()
        if (-not $process.WaitForExit(120000)) { $process.Kill($true); throw 'Native installer test timed out.' }
        $text = $output.GetAwaiter().GetResult() + $errorOutput.GetAwaiter().GetResult()
        Write-Output $text
        if ($process.ExitCode -ne $ExpectedExit) { throw "Native installer exited with $($process.ExitCode); expected $ExpectedExit." }
    } finally { $process.Dispose() }
}
function Package([string]$Name, [string[]]$Entries) {
    $path = Join-Path $root "$Name.zip"
    $archive = [IO.Compression.ZipFile]::Open($path, [IO.Compression.ZipArchiveMode]::Create)
    try {
        foreach ($entry in $Entries) {
            $writer = [IO.StreamWriter]::new($archive.CreateEntry($entry).Open())
            try { $writer.Write("fixture $Name $entry") } finally { $writer.Dispose() }
        }
    } finally { $archive.Dispose() }
    return $path
}
try {
    $esiSource = Join-Path $root 'esi'
    & "$repo/installer/bootstrap.ps1" -FetchDirectory $esiSource
    Import-Module "$esiSource/Configuration.psm1" -Force
    $profile = Read-InstallerConfig "$repo/installer/installer.yaml"
    Check ("v$($profile.EngineVersion)" -ceq $profile.Settings.esiVersion) 'installer engine matches the configured ESI release'
    Check ($profile.Icon -eq (Join-Path $repo 'installer/ico.ico')) 'ESI resolves the shared EGL icon'
    Check ($profile.Settings.postInstallMode -ceq 'disabled' -and
        -not $profile.Settings.postInstallExecutable) 'Setup leaves storage migration to application startup'

    $required = @('EricGameLauncher.exe', 'EricGameLauncher.dll', 'EricGameLauncher.Cli.exe', 'EricGameLauncher.Cli.dll')
    $package = Package 'payload' ($required + 'feature/new.dll')
    $setup = Join-Path $root $metadata.ReleaseInstallerFileName
    $null = & "$esiSource/build-setup.ps1" -Config "$repo/installer/installer.yaml" -PayloadPath $package -DestinationPath $setup -VerifyRecovery

    $managed = $true
    try { [Reflection.AssemblyName]::GetAssemblyName($setup) | Out-Null } catch [BadImageFormatException] { $managed = $false }
    Check (-not $managed) 'Setup is a native Windows executable'
    Assert-EglReleaseInstaller -InstallerPath $setup -Version $metadata.ExtractedVersion
    Check $true 'release verification can extract the ESI payload and validate its contents'

    Invoke-Process $setup @('--help')
    $destination = Join-Path $root 'native-extract'
    $digest = (Get-FileHash -LiteralPath $setup -Algorithm SHA256).Hash
    Invoke-Process $setup @('--quiet', '--extract', '--directory', $destination, '--sha256', ('0' * 64)) 2
    Check (-not (Test-Path -LiteralPath $destination)) 'incorrect digest prevents extraction'
    Invoke-Process $setup @('--quiet', '--extract', '--directory', $destination, '--sha256', $digest)
    $destination = Join-Path $destination 'EricGameLauncher'
    Check ((Get-ChildItem -LiteralPath $destination -Recurse -File -Force).Count -eq 5 -and -not (Test-Path -LiteralPath (Join-Path $destination 'Uninstall.exe'))) 'extract mode deploys only application files'
    Check ((Get-Content -LiteralPath (Join-Path $destination 'feature/new.dll') -Raw) -ceq 'fixture payload feature/new.dll') 'extraction preserves nested file contents'
    Write-Output "$checks checks passed."
} finally { Remove-EglTestDirectory $root }
