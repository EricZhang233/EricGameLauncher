function Get-EglBuildMetadata {
    $project = Join-Path $PSScriptRoot '../../EricGameLauncher.csproj'
    $result = & dotnet msbuild $project -nologo '-getProperty:ExtractedVersion,AssemblyVersion,ReleasePackageFileName,ReleaseInstallerFileName,ReleaseArtifactName,OutputPath,IntermediateOutputPath'
    if ($LASTEXITCODE -ne 0) { throw 'Unable to evaluate project release metadata.' }
    $properties = (($result -join "`n") | ConvertFrom-Json -ErrorAction Stop).Properties
    if ([string]::IsNullOrWhiteSpace($properties.ExtractedVersion)) { throw 'Version.cs must define a release version.' }
    return $properties
}

function Assert-EglReleasePackage {
    [CmdletBinding(DefaultParameterSetName = 'Archive')]
    param(
        [Parameter(Mandatory, ParameterSetName = 'Archive')][string]$PackagePath,
        [Parameter(Mandatory, ParameterSetName = 'Directory')][string]$DirectoryPath
    )
    $names = [Collections.Generic.List[string]]::new()
    if ($PSCmdlet.ParameterSetName -eq 'Archive') {
        $archive = [IO.Compression.ZipFile]::OpenRead([IO.Path]::GetFullPath($PackagePath))
        try { foreach ($entry in $archive.Entries) { $names.Add($entry.FullName.Replace('\', '/')) } }
        finally { $archive.Dispose() }
    } else {
        $root = [IO.Path]::GetFullPath($DirectoryPath)
        foreach ($entry in Get-ChildItem -LiteralPath $root -Recurse -Force) {
            $relative = [IO.Path]::GetRelativePath($root, $entry.FullName).Replace('\', '/')
            if ($entry.PSIsContainer) { $relative += '/' }
            $names.Add($relative)
        }
    }
    $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($name in $names) {
        if ($name -match '(^/|^[a-zA-Z]:|(^|/)\.\.(/|$))') { throw "Release package contains an unsafe path: $name" }
        if (-not $seen.Add($name)) { throw "Release package contains a duplicate path: $name" }
        if ($name -match '^publish(/|$)') { throw "Release package contains a temporary publish directory: $name" }
        if ($name -match '\.pdb$') { throw "Release package contains debug symbols: $name" }
        if ($name -match '(^|/)(Uninstall|EricGameLauncher\.(Setup|Uninstall))\.exe$|(^|/)setup\.core\.dll$') { throw "Release payload contains installer code: $name" }
        if ($name -match '\.(xbf|xaml)$') { throw "Release package contains loose XAML resources: $name" }
        if ($name -match '\.(json|pri)$') { throw "Release package contains external startup or resource metadata: $name" }
        if ($name -match '(^|/)ico\.ico$') { throw "Release package contains an external default icon: $name" }
        if ($name -match '(^|/)\.install\.cmd$') { throw "Release package contains the retired shortcut installer: $name" }
        if ($name -match '(^|/)Microsoft\.UI\.Xaml\.dll$') { throw "Release package contains bundled Windows App SDK runtime: $name" }
        if ($name -match '(^|/)(Data|Cache)(/|$)|\.(log|bak)$|(^|/)(settings\.yaml|items\.yaml|storage\.mode)$') { throw "Release package contains private data: $name" }
    }
    foreach ($required in @('EricGameLauncher.exe', 'EricGameLauncher.dll', 'EricGameLauncher.Cli.exe', 'EricGameLauncher.Cli.dll')) {
        if (-not $seen.Contains($required)) { throw "Release package is missing $required." }
    }
}

function Assert-EglReleaseInstaller {
    param(
        [Parameter(Mandatory)][string]$InstallerPath,
        [Parameter(Mandatory)][string]$Version
    )
    $installer = [IO.Path]::GetFullPath($InstallerPath)
    $metadata = [Diagnostics.FileVersionInfo]::GetVersionInfo($installer)
    if ($metadata.ProductName -cne 'EricGameLauncher' -or $metadata.ProductVersion -cne $Version) {
        throw "Unexpected installer metadata in $installer."
    }
    $workspace = [IO.Directory]::CreateTempSubdirectory('EGL.ReleaseInstaller.')
    try {
        $start = [Diagnostics.ProcessStartInfo]::new($installer)
        $start.UseShellExecute = $false
        $start.CreateNoWindow = $true
        foreach ($value in @('--quiet', '--extract', '--directory', $workspace.FullName)) {
            $start.ArgumentList.Add($value)
        }
        $process = [Diagnostics.Process]::Start($start)
        try {
            if (-not $process.WaitForExit(120000)) {
                $process.Kill($true)
                $process.WaitForExit()
                throw 'Installer extraction timed out.'
            }
            if ($process.ExitCode -ne 0) { throw "Installer extraction failed: $($process.ExitCode)." }
        } finally { $process.Dispose() }
        Assert-EglReleasePackage -DirectoryPath (Join-Path $workspace.FullName $metadata.ProductName)
    } finally { $workspace.Delete($true) }
}

Export-ModuleMember -Function Get-EglBuildMetadata, Assert-EglReleasePackage, Assert-EglReleaseInstaller
