Set-StrictMode -Version Latest

function Test-PathPart($Name) {
    return ($Name -is [string] -and -not [string]::IsNullOrWhiteSpace($Name) -and
        $Name -notmatch '[\\/:*?"<>|\x00-\x1f]|[. ]$|^(?i:CON|PRN|AUX|NUL|COM[1-9¹²³]|LPT[1-9¹²³])(?:\.|$)')
}

function Assert-PathPart($Name) {
    if (-not (Test-PathPart $Name)) {
        throw "Invalid Windows file or directory name: $Name"
    }
}

function Test-InstallerVersion($Version) {
    return $Version -is [string] -and $Version -match '\A[0-9]{1,5}(?:\.[0-9]{1,5}){2,3}\z' -and
        -not ($Version.Split('.') | Where-Object { [int]$_ -gt 65535 })
}

function Read-ExecutableVersion($File, $Field) {
    if ($null -ne $Field -and $Field -notin 'ProductVersion', 'FileVersion') {
        throw 'The version field for an EXE must be ProductVersion or FileVersion.'
    }
    $info = [Diagnostics.FileVersionInfo]::GetVersionInfo($File.FullName)
    $fields = if ($Field) { @($Field) } else { 'ProductVersion', 'FileVersion' }
    foreach ($name in $fields) {
        if (Test-InstallerVersion $info.$name) { return $info.$name }
        $prefix = $name.Substring(0, $name.Length - 'Version'.Length)
        $parts = @(foreach ($part in 'Major', 'Minor', 'Build', 'Private') { $info.($prefix + $part + 'Part') })
        if ($parts | Where-Object { $_ -ne 0 }) { return ($parts -join '.') }
    }
    throw "No numeric version found in '$($File.FullName)'."
}

function Read-ProductVersion($Source, $Settings, $PathNames) {
    if ($null -eq $Source) { return '' }
    if ($Source -is [string]) {
        if (Test-InstallerVersion $Source) { return $Source }
        throw 'version must have three or four numeric parts from 0 to 65535.'
    }
    if ($Source -isnot [Collections.IDictionary] -or @($Source.Keys | Where-Object { $_ -notin 'file', 'field' }).Count -or
        $Source['file'] -isnot [string] -or [string]::IsNullOrWhiteSpace($Source['file'])) {
        throw 'version must be a numeric version string or a mapping with file and an optional field.'
    }
    $path = Expand-InstallerPath $Source['file'] $Settings $PathNames
    if (-not [IO.Path]::IsPathFullyQualified($path)) { $path = Join-Path $PathNames.Directory $path }
    $file = Get-Item -LiteralPath $path -ErrorAction Stop
    if ($file -isnot [IO.FileInfo]) { throw "Version source must be a file: '$path'." }
    if ($file.Extension -eq '.exe') { return Read-ExecutableVersion $file $Source['field'] }
    return Read-DeclaredVersion $file ($Source['field'] ?? 'Version')
}

function Read-DeclaredVersion($File, $Field) {
    if ($Field -isnot [string] -or $Field -notmatch '\A[A-Za-z_][A-Za-z0-9_]*\z') {
        throw 'The version field must be a declaration name.'
    }
    $contents = [IO.File]::ReadAllText($file.FullName)
    $values = @(switch ($file.Extension.ToLowerInvariant()) {
        { $_ -in '.cpp', '.cs' } {
            $declaration = if ($_ -eq '.cpp') { '\bconstexpr\s+char\s+' + $Field + '\s*\[\s*\]' }
                else { '\bconst\s+string\s+' + $Field }
            $literal = if ($_ -eq '.cpp') { 'R"(?<delimiter>[^\s()\\]{0,16})\(.*?\)\k<delimiter>"|' }
                else { '@"(?:""|[^"])*"|' }
            $pattern = '(?s)//[^\r\n]*|/\*.*?\*/|' + $declaration + '\s*=\s*"(?<value>[^"\r\n]+)"\s*;|' +
                $literal + '"(?:\\.|[^"\\])*"|''(?:\\.|[^''\\\r\n])*'''
            foreach ($match in [regex]::Matches($contents, $pattern)) {
                if ($match.Groups['value'].Success) { $match.Groups['value'].Value }
            }
        }
        { $_ -in '.csproj', '.props' } {
            $project = [xml]$contents
            foreach ($node in $project.SelectNodes("/*[local-name()='Project']/*[local-name()='PropertyGroup']/*[local-name()='$field']")) {
                $node.InnerText.Trim()
            }
        }
        default { throw 'Use a .cpp, .cs, .csproj, .props, or .exe file as the version source.' }
    })
    if ($values.Count -ne 1 -or -not (Test-InstallerVersion $values[0])) {
        throw "Expected one numeric '$field' declaration in '$($file.FullName)'."
    }
    return $values[0]
}

function Expand-InstallerPath($Path, $Settings, $PathNames, [switch]$WildcardPattern) {
    if ($Path -isnot [string]) { return ,$Path }
    $pattern = '\{(publisher|product(?:Name|Id)?|version|architecture|mainExecutable|uninstallerName|installDirectoryName|shortcutName|appUserModelId)\}'
    return [regex]::Replace($Path, $pattern, {
        param($token)
        $name = $token.Groups[1].Value
        if ($name -ieq 'product') { $name = 'productName' }
        $value = if ($PathNames -and $PathNames.Defaults.ContainsKey($name)) {
            Resolve-InstallerPathName $name $Settings $PathNames
        } else { $Settings[$name] }
        if (-not (Test-PathPart $value)) {
            throw "$($token.Value) requires a valid Windows path segment in '$Path'."
        }
        if ($WildcardPattern) { return [Management.Automation.WildcardPattern]::Escape($value) }
        return $value
    }, [Text.RegularExpressions.RegexOptions]'IgnoreCase, CultureInvariant')
}

function Resolve-InstallerPathName([string]$Name, $Settings, $PathNames) {
    if ($PathNames.Resolved.ContainsKey($Name)) { return $PathNames.Resolved[$Name] }
    if (-not $PathNames.Resolving.Add($Name)) { throw "Circular installer path reference: {$Name}." }
    try {
        if ($Name -eq 'version') {
            $version = Read-ProductVersion $Settings[$Name] $Settings $PathNames
            $PathNames.Resolved[$Name] = $version
            return $version
        }
        $value = Expand-InstallerPath $Settings[$Name] $Settings $PathNames
        if ($Name -in 'mainExecutable', 'uninstallerName') {
            if (-not (Test-PayloadExecutable $value)) {
                if ($Name -eq 'mainExecutable') { throw 'mainExecutable must be a valid payload EXE filename.' }
                $value = $PathNames.Defaults[$Name]
            }
        } elseif (-not (Test-PathPart $value) -or
            ($Name -eq 'appUserModelId' -and ($value.Length -gt 128 -or $value -match '\s'))) {
            $value = $PathNames.Defaults[$Name]
        }
        $PathNames.Resolved[$Name] = $value
        return $value
    } finally {
        [void]$PathNames.Resolving.Remove($Name)
    }
}

function Test-RelativePath($Path) {
    if ($Path -isnot [string]) { return $false }
    foreach ($part in ($Path -split '[/\\]')) {
        if (-not (Test-PathPart $part)) { return $false }
    }
    return $true
}

function Test-InstallerAssetPath($Path) {
    if ($Path -isnot [string] -or [string]::IsNullOrWhiteSpace($Path) -or [IO.Path]::IsPathRooted($Path)) {
        return $false
    }
    foreach ($part in ($Path -split '[/\\]')) {
        if ($part -in '.', '..') { continue }
        if (-not (Test-PathPart $part)) { return $false }
    }
    return $true
}

function Test-PayloadExecutable($Name) {
    return ((Test-PathPart $Name) -and $Name -like '*.exe' -and $Name -notmatch '^\.(?:_|migration-)')
}

function Test-PayloadPattern($Pattern) {
    if ($Pattern -isnot [string] -or [string]::IsNullOrWhiteSpace($Pattern) -or $Pattern -match '[\x00-\x1f]') { return $false }
    try {
        $null = [Management.Automation.WildcardPattern]::new($Pattern).IsMatch('')
        return $true
    } catch [Management.Automation.WildcardPatternException] { return $false }
}

function Get-PathParts([string]$RelativePath) {
    $parts = $RelativePath -split '[/\\]'
    foreach ($part in $parts) { Assert-PathPart $part }
    return $parts
}

function Import-InstallerYaml {
    if ('YamlDotNet.Serialization.DeserializerBuilder' -as [type]) { return }
    $version = '18.1.2'
    $cache = if ($env:NUGET_PACKAGES) { $env:NUGET_PACKAGES } else {
        Join-Path ([Environment]::GetFolderPath('UserProfile')) '.nuget/packages'
    }
    $package = Join-Path $cache "yamldotnet/$version/yamldotnet.$version.nupkg"
    $temporary = $null
    try {
        if (-not (Test-Path -LiteralPath $package -PathType Leaf)) {
            $temporary = [IO.Path]::GetTempFileName()
            $package = $temporary
            Invoke-WebRequest "https://api.nuget.org/v3-flatcontainer/yamldotnet/$version/yamldotnet.$version.nupkg" -OutFile $package -TimeoutSec 60
        }
        if ((Get-FileHash -LiteralPath $package -Algorithm SHA256).Hash -ne '96EAEBF79675B8A13E6C4ADD85E1FA1E327ADAE950ACEEDCC008FD46D70D33CF') {
            throw 'YamlDotNet package integrity check failed.'
        }
        $zip = [IO.Compression.ZipFile]::OpenRead($package)
        try {
            $entry = $zip.GetEntry('lib/netstandard2.0/YamlDotNet.dll')
            $input = $entry.Open()
            $assembly = [IO.MemoryStream]::new()
            try {
                $input.CopyTo($assembly)
                $null = [Reflection.Assembly]::Load($assembly.ToArray())
            } finally { $input.Dispose(); $assembly.Dispose() }
        } finally { $zip.Dispose() }
    } finally {
        if ($temporary) { [IO.File]::Delete($temporary) }
    }
}

function Convert-InstallerYamlValue($Value) {
    if ($Value -is [Collections.IDictionary]) {
        $mapping = [ordered]@{}
        foreach ($entry in $Value.GetEnumerator()) {
            if ($entry.Key -is [string]) { $mapping[$entry.Key] = Convert-InstallerYamlValue $entry.Value }
        }
        return $mapping
    }
    if ($Value -is [Collections.IList]) {
        $items = @(foreach ($item in $Value) { Convert-InstallerYamlValue $item })
        return ,$items
    }
    return $Value
}

function Read-InstallerYaml([string]$Path) {
    Import-InstallerYaml
    $deserializer = [YamlDotNet.Serialization.DeserializerBuilder]::new().WithDuplicateKeyChecking().WithAttemptingUnquotedStringTypeDeserialization().Build()
    return (Convert-InstallerYamlValue ($deserializer.Deserialize([IO.File]::ReadAllText($Path))))
}

function Resolve-InstallerAsset($Path, [string]$Directory, [string[]]$Extensions) {
    if (Test-InstallerAssetPath $Path) {
        $candidatePath = [IO.Path]::GetFullPath((Join-Path $Directory $Path))
        $candidate = Get-Item -LiteralPath $candidatePath -ErrorAction SilentlyContinue
        if ($candidate -is [IO.FileInfo] -and $candidate.Extension -in $Extensions) { return $candidate }
    }
}

function Read-DataLocations($Entries, $Settings) {
    if ($Entries -isnot [Collections.IList]) { throw 'dataLocations must be a list.' }
    foreach ($entry in $Entries) {
        if ($entry -isnot [Collections.IDictionary] -or
            $entry['type'] -notin 'directory', 'file', 'registry' -or
            $entry['path'] -isnot [string]) {
            throw 'Each dataLocations entry needs a type and path.'
        }
        $type = ([string]$entry['type']).ToLowerInvariant()
        $validFields = if ($type -eq 'registry') { 'type', 'path', 'value', 'view' } else { 'type', 'path' }
        if (@($entry.Keys | Where-Object { $_ -notin $validFields }).Count -gt 0) {
            throw "Unexpected field in a $type dataLocations entry."
        }
        $path = $entry['path'].Replace('/', '\')
        $value = $null
        $view = 0
        if ($type -eq 'registry') {
            if ($path -notmatch '^(HKCU|HKLM|HKEY_CURRENT_USER|HKEY_LOCAL_MACHINE)\\(Software\\[^\\]+(?:\\[^\\]+)*)\z') {
                throw "Use an application registry path under HKCU\Software or HKLM\Software: $path"
            }
            $root = $Matches[1].ToUpperInvariant()
            $relative = Expand-InstallerPath $Matches[2] $Settings
            if ($root -eq 'HKEY_CURRENT_USER') { $root = 'HKCU' }
            if ($root -eq 'HKEY_LOCAL_MACHINE') { $root = 'HKLM' }
            if ($relative.Split('\')[1] -in 'Classes', 'Microsoft', 'Policies', 'WOW6432Node', 'WOWAA32Node') {
                throw "The registry data path must identify an application-owned key: $path"
            }
            if ($entry.Contains('value')) {
                $value = Expand-InstallerPath $entry['value'] $Settings
                if ($value -isnot [string] -or $value -match '[\x00-\x1f]') {
                    throw "Invalid registry value name in dataLocations: $path"
                }
            }
            if ($entry.Contains('view')) {
                switch ([string]$entry['view']) {
                    default { throw "The registry view must be default, 32, or 64: $path" }
                    'default' {}
                    '32' { $view = 32 }
                    '64' { $view = 64 }
                }
            }
        } else {
            if ($path -notmatch '^%(ProgramData|LocalAppData|AppData)%\\(.+)\z') {
                throw "Use a path under %ProgramData%, %LocalAppData%, or %AppData%: $path"
            }
            $root = $Matches[1].ToUpperInvariant()
            $relative = Expand-InstallerPath $Matches[2] $Settings
        }
        if (-not (Test-RelativePath $relative)) { throw "Invalid dataLocations path: $path" }
        [pscustomobject]@{ Type = $type; Root = $root; Path = $relative; Value = $value; View = $view }
    }
}

function Read-InstallerConfig([string]$Path) {
    $file = Get-Item -LiteralPath $Path -ErrorAction Stop
    $settings = Read-InstallerYaml $file.FullName
    if ($settings -isnot [Collections.IDictionary]) { throw 'The installer YAML must contain a mapping.' }
    if ($settings.Contains('dataSubdirectory')) { throw 'Use dataLocations to configure application data paths.' }
    foreach ($key in @($settings.Keys)) {
        if ($settings[$key] -is [string] -and [string]::IsNullOrWhiteSpace($settings[$key])) { $settings[$key] = $null }
    }
    $publisher = $settings['publisher']
    $settings['publisher'] = if ($publisher -is [string] -and $publisher -notmatch '["\\\x00-\x1f\x7f]') { $publisher.Trim() } else { '' }
    $architecture = $settings['architecture']
    $settings['architecture'] = if ($architecture -is [string] -and $architecture -in 'x64', 'arm64', 'x86') {
        $architecture.ToLowerInvariant()
    } else { 'x64' }
    foreach ($name in @('productName', 'productId', 'mainExecutable')) {
        if ([string]::IsNullOrWhiteSpace($settings[$name])) { throw "Missing installer setting: $name" }
        Assert-PathPart $settings[$name]
    }
    $pathNames = @{
        Directory = $file.DirectoryName
        Defaults = @{
            version = ''
            mainExecutable = $null
            uninstallerName = 'Uninstall.exe'
            installDirectoryName = $settings.productId
            shortcutName = $settings.productName
            appUserModelId = $settings.productId
        }
        Resolved = @{}
        Resolving = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    }
    if ((Resolve-InstallerPathName 'mainExecutable' $settings $pathNames) -eq
        (Resolve-InstallerPathName 'uninstallerName' $settings $pathNames)) {
        $settings['uninstallerName'] = $pathNames.Defaults.uninstallerName
        $pathNames.Resolved.Clear()
    }
    foreach ($name in $pathNames.Defaults.Keys) { $null = Resolve-InstallerPathName $name $settings $pathNames }
    foreach ($name in $pathNames.Defaults.Keys) { $settings[$name] = $pathNames.Resolved[$name] }
    if ($settings.mainExecutable -eq $settings.uninstallerName) { throw 'The main executable and uninstaller need distinct names.' }
    if ($settings.appUserModelId.Length -gt 128 -or $settings.appUserModelId -match '\s') {
        throw 'Provide a productId or appUserModelId with at most 128 characters and no whitespace.'
    }
    foreach ($name in @('tempSubdirectory', 'icon', 'homeFile', 'eulaFile', 'customFile',
        'startupExecutable', 'startupValueName', 'shutdownPipeName')) {
        $settings[$name] = Expand-InstallerPath $settings[$name] $settings
    }

    $hasConfiguredDirectory = $null -ne $settings['defaultInstallSubdirectory']
    $configuredDirectory = $settings['defaultInstallSubdirectory'] ?? '{AppData}'
    if ($configuredDirectory -isnot [string] -or
        $configuredDirectory -notmatch '^\{(AppData|UserPrograms|ProgramFiles)\}(?:[/\\](.*))?\z') {
        throw 'defaultInstallSubdirectory must start with {AppData}, {UserPrograms}, or {ProgramFiles}.'
    }
    $base = $Matches[1]
    $suffix = Expand-InstallerPath (([string]$Matches[2]).TrimEnd([char[]]@('/', '\'))) $settings
    if ($suffix -and -not (Test-RelativePath $suffix)) { throw "Invalid defaultInstallSubdirectory: $configuredDirectory" }
    $machineInstall = $base -eq 'ProgramFiles'
    $directory = if ($suffix) { $suffix } else { $settings.installDirectoryName }
    $settings['defaultInstallSubdirectory'] = if ($base -eq 'UserPrograms') { 'Programs/' + $directory } else { $directory }
    $defaults = @{
        tempSubdirectory = 'EricSoftInstaller/' + $settings.productId
        startupValueName = $settings.productId
        appendInstallDirectoryName = $true
        allowExtract = $true
        allowSameVersion = $true
        allowDowngrade = $false
        trustedPublisherSha256 = @()
        minimumWindowsBuild = 0
        components = @()
        prerequisites = @()
        fileAssociations = @()
        protocols = @()
        registryValues = @()
        services = @()
        postInstallCommand = ''
        postUninstallCommand = ''
        defaultDesktopShortcut = $false
        defaultStartMenuShortcut = $true
        startupExecutable = ''
        startupArguments = @()
        defaultKeepData = $true
        showHomeIcon = $true
        showCustomAfterExtract = $false
        companionExecutables = @()
        shutdownPipeName = ''
        shutdownPipeCommand = 'EXIT'
        protectedPaths = @()
        requiredPayloadFiles = @()
        excludedPayloadPatterns = @('*.pdb', '*.log', '*.bak')
        text = @{}
        icon = ''
        homeFile = ''
        eulaFile = ''
        customFile = ''
    }
    foreach ($entry in $defaults.GetEnumerator()) { $settings[$entry.Key] ??= $entry.Value }
    if ($settings.text -isnot [Collections.IDictionary]) { $settings.text = $defaults.text }
    foreach ($name in @('startupValueName', 'shutdownPipeName')) {
        if (-not (Test-PathPart $settings[$name])) { $settings[$name] = $defaults[$name] }
    }
    if (-not (Test-RelativePath $settings.tempSubdirectory)) { $settings.tempSubdirectory = $defaults.tempSubdirectory }
    foreach ($name in @('defaultDesktopShortcut', 'defaultStartMenuShortcut', 'defaultKeepData', 'appendInstallDirectoryName', 'allowExtract', 'allowSameVersion', 'allowDowngrade', 'showHomeIcon', 'showCustomAfterExtract')) {
        if ($settings[$name] -isnot [bool]) { $settings[$name] = $defaults[$name] }
    }
    if ($settings.trustedPublisherSha256 -isnot [Collections.IList] -or
        @($settings.trustedPublisherSha256 | Where-Object { $_ -isnot [string] -or $_ -notmatch '\A[0-9a-f]{64}\z' }).Count) {
        throw 'trustedPublisherSha256 must contain SHA-256 certificate fingerprints.'
    }
    $minimumWindowsBuild = 0u
    if (-not [uint32]::TryParse([string]$settings.minimumWindowsBuild, [ref]$minimumWindowsBuild)) {
        throw 'minimumWindowsBuild must be a non-negative Windows build number.'
    }
    $settings.minimumWindowsBuild = $minimumWindowsBuild
    $componentIds = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $componentDirs = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    if ($settings.components -isnot [Collections.IList]) { throw 'components must be a list.' }
    foreach ($component in $settings.components) {
        if ($component -is [Collections.IDictionary]) {
            $component['directory'] = Expand-InstallerPath $component['directory'] $settings
        }
        if ($component -isnot [Collections.IDictionary] -or $component.id -notmatch '\A[a-zA-Z][a-zA-Z0-9_-]{0,31}\z' -or
            $component.id -ieq 'none' -or -not (Test-PathPart $component.directory) -or
            $component.directory -in @($settings.mainExecutable, $settings.uninstallerName) -or
            -not $componentIds.Add($component.id) -or -not $componentDirs.Add($component.directory)) {
            throw 'Each component needs a unique id and top-level payload directory.'
        }
        $component['label'] ??= $component.id
        $component['default'] ??= $true
        if ($component.label -isnot [string] -or $component.label -match '[\x00-\x1f]' -or $component.default -isnot [bool]) {
            throw 'Component label must be text and default must be a boolean.'
        }
    }
    if ($settings.prerequisites -isnot [Collections.IList]) { throw 'prerequisites must be a list.' }
    $prerequisitePackages = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($dependency in $settings.prerequisites) {
        if ($dependency -is [Collections.IDictionary]) {
            $dependency['registryKey'] = Expand-InstallerPath $dependency['registryKey'] $settings
            $dependency['package'] = Expand-InstallerPath $dependency['package'] $settings
        }
        if ($dependency -isnot [Collections.IDictionary] -or $dependency.name -isnot [string] -or
            [string]::IsNullOrWhiteSpace($dependency.name) -or $dependency.name -match '[\x00-\x1f]' -or
            $dependency.registryKey -isnot [string] -or $dependency.registryKey -notmatch '\AHKLM\\Software\\[^\x00-\x1f]+\z') {
            throw 'Each prerequisite needs a name and a detection registryKey under HKLM\Software.'
        }
        $dependency['registryValue'] ??= ''
        $dependency['package'] ??= ''
        $dependency['arguments'] ??= ''
        $dependency['sha256'] ??= ''
        foreach ($field in @('registryValue', 'arguments')) {
            $dependency[$field] = Expand-InstallerPath $dependency[$field] $settings
            if ($dependency[$field] -isnot [string] -or $dependency[$field] -match '[\x00-\x1f]') { throw "Invalid prerequisite $field." }
        }
        if ($dependency.package) {
            if (-not (Test-RelativePath $dependency.package) -or
                -not (Test-PayloadExecutable (($dependency.package -split '[/\\]')[-1])) -or
                $dependency.sha256 -notmatch '\A[0-9a-f]{64}\z') {
                throw 'A bundled prerequisite needs a payload EXE and its SHA-256.'
            }
            $dependency.package = $dependency.package.Replace('/', '\')
            if ($dependency.package -in @($settings.mainExecutable, $settings.uninstallerName) -or
                $componentDirs.Contains($dependency.package.Split('\')[0]) -or
                -not $prerequisitePackages.Add($dependency.package)) { throw 'Prerequisite payload path is already reserved.' }
        }
    }
    foreach ($field in @('fileAssociations', 'protocols', 'registryValues', 'services')) {
        if ($settings[$field] -isnot [Collections.IList]) { throw "$field must be a list." }
    }
    $managed = [Collections.Generic.List[string[]]]::new()
    $identities = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($extension in $settings.fileAssociations) {
        if ($extension -isnot [string] -or $extension -notmatch '\A\.[a-zA-Z0-9][a-zA-Z0-9_-]{0,30}\z' -or
            -not $identities.Add('F' + $extension)) { throw 'fileAssociations needs unique file extensions.' }
        $managed.Add(@('F', $extension))
    }
    foreach ($scheme in $settings.protocols) {
        if ($scheme -isnot [string] -or $scheme -notmatch '\A[a-zA-Z][a-zA-Z0-9+.-]{1,63}\z' -or
            -not $identities.Add('P' + $scheme)) { throw 'protocols needs unique URI schemes.' }
        $managed.Add(@('P', $scheme))
    }
    foreach ($value in $settings.registryValues) {
        if ($value -is [Collections.IDictionary]) {
            $value['key'] = Expand-InstallerPath $value['key'] $settings
            $value['name'] = Expand-InstallerPath $value['name'] $settings
        }
        if ($value -isnot [Collections.IDictionary] -or -not (Test-RelativePath $value.key) -or
            $value.name -isnot [string] -or $value.value -isnot [string] -or
            $value.name -match '[\x00-\x1f]' -or $value.value -match '[\x00-\x1f]') {
            throw 'registryValues needs a relative key, name and string value.'
        }
        $key = $value.key.Replace('/', '\')
        if (-not $identities.Add('R' + $key + [char]9 + $value.name)) { throw 'Duplicate registryValues entry.' }
        $managed.Add(@('R', $key, $value.name, $value.value))
    }
    foreach ($service in $settings.services) {
        if ($service -is [Collections.IDictionary]) {
            $service['executable'] = Expand-InstallerPath $service['executable'] $settings
        }
        if (-not $machineInstall -or $service -isnot [Collections.IDictionary] -or
            $service.id -notmatch '\A[a-zA-Z][a-zA-Z0-9_-]{0,31}\z' -or
            -not $identities.Add('S' + $service.id) -or -not (Test-RelativePath $service.executable) -or
            -not (Test-PayloadExecutable (($service.executable -split '[/\\]')[-1]))) {
            throw 'services needs an all-users profile, unique id and a payload EXE.'
        }
        $service['start'] ??= 'manual'
        $service['arguments'] ??= ''
        $service.arguments = Expand-InstallerPath $service.arguments $settings
        $service.executable = $service.executable.Replace('/', '\')
        if ($service.start -notin 'manual','automatic' -or $service.arguments -isnot [string] -or
            $service.arguments -match '[\x00-\x1f]' -or $prerequisitePackages.Contains($service.executable) -or
            $componentDirs.Contains($service.executable.Split('\')[0])) {
            throw 'A service needs a mandatory payload executable and manual or automatic startup.'
        }
        $managed.Add(@('S', $service.id, $service.executable, $service.arguments, $service.start.ToLowerInvariant()))
    }
    $settings.managedPlan = ($managed | ForEach-Object { $_ -join [char]31 }) -join [char]30
    foreach ($action in @('postInstall', 'postUninstall')) {
        $commandKey = $action + 'Command'
        $modeKey = $action + 'Mode'
        $command = $settings[$commandKey]
        if ($command -isnot [string] -or $command -match '[\x00-\x08\x0a-\x1f\x7f]' -or $command.Length -ge 32767) {
            throw "$commandKey must be a single Windows command line."
        }
        $command = $command.Trim()
        $mode = $settings[$modeKey] ?? 'required'
        if ($mode -isnot [string] -or $mode -notin 'disabled', 'unchecked', 'checked', 'required') {
            throw "$modeKey must be disabled, unchecked, checked, or required."
        }
        $settings[$modeKey] = if ($command) { $mode.ToLowerInvariant() } else { 'disabled' }
        $settings[$commandKey] = $command
        $settings[$action + 'Executable'] = ''
        $settings[$action + 'Arguments'] = ''
        if ($settings[$modeKey] -eq 'disabled') { continue }
        $parts = [regex]::Match($command, '\A(?:"(?<exe>[^"]+)"|(?<exe>[^"\s]+))(?:[ \t]+(?<args>.*))?\z')
        if (-not $parts.Success) { throw "Quote the executable path in $commandKey if it contains spaces." }
        $settings[$action + 'Executable'] = Expand-InstallerPath $parts.Groups['exe'].Value $settings
        $settings[$action + 'Arguments'] = Expand-InstallerPath $parts.Groups['args'].Value $settings
    }
    $startupMode = $settings['startupMode']
    $startupScope = $settings['startupScope'] ?? 'off'
    if ($null -ne $startupMode -and $startupMode -notin 'unchecked', 'checked', 'required') {
        throw 'startupMode must be unchecked, checked, or required. Use startupScope: off to disable startup.'
    }
    if ($startupScope -notin 'system', 'user', 'off') {
        throw 'startupScope must be system, user, or off.'
    }
    $settings['startupScope'] = $startupScope
    $settings['startupMode'] = if ($startupScope -eq 'off') { 'disabled' } else { $startupMode ?? 'unchecked' }
    $startupExecutable = if ($settings.startupExecutable -is [string]) { $settings.startupExecutable.Replace('/', '\') } else { '' }
    if ($startupExecutable.StartsWith('{installDir}\', [StringComparison]::Ordinal)) {
        $startupRelative = $startupExecutable.Substring('{installDir}\'.Length)
    } elseif ([IO.Path]::IsPathFullyQualified($startupExecutable)) {
        $startupRelative = $startupExecutable.Substring([IO.Path]::GetPathRoot($startupExecutable).Length)
    } else {
        $startupRelative = $startupExecutable
    }
    if (-not (Test-RelativePath $startupRelative) -or -not (Test-PayloadExecutable ($startupRelative.Split('\')[-1]))) {
        $settings.startupMode = 'disabled'
        $startupExecutable = ''
    }
    $settings.startupExecutable = $startupExecutable
    if ($settings.startupArguments -isnot [Collections.IList] -or
        @($settings.startupArguments | Where-Object { $_ -isnot [string] -or $_ -match '[\x00-\x1f]' }).Count -gt 0) {
        throw 'startupArguments must be a list of strings.'
    }
    $settings.startupArguments = @(foreach ($argument in $settings.startupArguments) { Expand-InstallerPath $argument $settings })
    foreach ($name in @('companionExecutables', 'protectedPaths', 'requiredPayloadFiles')) {
        $settings[$name] = @(foreach ($entry in $settings[$name]) { Expand-InstallerPath $entry $settings })
    }
    $settings.companionExecutables = @($settings.companionExecutables | Where-Object {
        (Test-PayloadExecutable $_) -and $_ -ne $settings.uninstallerName -and $_ -ne $settings.mainExecutable
    })
    $executables = @($settings.mainExecutable, $settings.uninstallerName) + $settings.companionExecutables
    $settings.protectedPaths = @($settings.protectedPaths | Where-Object {
        (Test-PathPart $_) -and $_ -notin $executables -and $_ -notlike '._*' -and $_ -notlike '.migration-*'
    })
    $settings.requiredPayloadFiles = @($settings.requiredPayloadFiles | Where-Object { Test-RelativePath $_ })
    $patterns = @($settings.excludedPayloadPatterns | ForEach-Object { Expand-InstallerPath $_ $settings -WildcardPattern } |
        Where-Object { Test-PayloadPattern $_ })
    if ($patterns.Count -eq 0 -and @($settings.excludedPayloadPatterns).Count -gt 0) { $patterns = $defaults.excludedPayloadPatterns }
    $settings.excludedPayloadPatterns = $patterns
    if ($settings.shutdownPipeCommand -isnot [string] -or $settings.shutdownPipeCommand -match '[\x00-\x1f]') {
        $settings.shutdownPipeCommand = $defaults.shutdownPipeCommand
    }
    $icon = Resolve-InstallerAsset $settings.icon $file.DirectoryName '.ico'
    $dataLocations = @(if ($settings.Contains('dataLocations')) { Read-DataLocations $settings['dataLocations'] $settings })
    $homePage = Resolve-InstallerAsset $settings.homeFile $file.DirectoryName '.cpp'
    $eula = Resolve-InstallerAsset $settings.eulaFile $file.DirectoryName '.cpp'
    $custom = Resolve-InstallerAsset $settings.customFile $file.DirectoryName '.cpp'
    $engineVersionFile = Get-Item -LiteralPath (Join-Path $PSScriptRoot 'esi-version.cpp') -ErrorAction Stop
    $engineVersion = Read-DeclaredVersion $engineVersionFile 'Version'
    if ($engineVersion.Split('.').Count -ne 3) {
        throw 'esi-version.cpp must declare a three-part ESI release version.'
    }
    return [pscustomobject]@{
        File = $file.FullName
        Settings = $settings
        EngineVersion = $engineVersion
        HasConfiguredInstallDirectory = $hasConfiguredDirectory
        Icon = if ($icon) { $icon.FullName }
        DataLocations = $dataLocations
        HomeFile = if ($homePage -and $homePage.Length) { $homePage.FullName }
        EulaFile = if ($eula -and $eula.Length) { $eula.FullName }
        CustomFile = if ($custom -and $custom.Length) { $custom.FullName }
        MachineInstall = $machineInstall
    }
}

function Assert-PayloadEntries($Entries, $Settings) {
    # Keep these bounds in sync with Extract in native/setup.core/Installer.cpp.
    if ($Entries.Count -gt 100000) { throw 'The payload has more than 100,000 ZIP entries.' }
    $totalSize = 0L
    $seen = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    $files = [Collections.Generic.HashSet[string]]::new([StringComparer]::OrdinalIgnoreCase)
    foreach ($entry in $Entries) {
        $path = $entry.FullName.Replace('\', '/')
        $directory = $path.EndsWith('/')
        $path = $path.TrimEnd('/')
        $parts = @(Get-PathParts $path)
        $top = $parts[0]
        if ($top.StartsWith('._') -or $top.StartsWith('.migration-', [StringComparison]::OrdinalIgnoreCase) -or $top -in $Settings.protectedPaths -or $top -eq $Settings.uninstallerName) {
            throw "Payload contains a reserved path: $path"
        }
        foreach ($pattern in $Settings.excludedPayloadPatterns) {
            if ($path -like $pattern -or ($parts | Where-Object { $_ -like $pattern })) { throw "Payload contains an excluded file or directory: $path" }
        }
        if (-not $seen.Add($path)) { throw "Payload contains a duplicate path: $path" }
        if (-not $directory) {
            $totalSize += $entry.Length
            if ($entry.Length -gt 4GB -or $totalSize -gt 8GB) { throw "Payload exceeds the size limit at: $path" }
            $null = $files.Add($path)
        }
    }
    foreach ($file in $files) {
        $parts = $file.Split('/')
        for ($i = 1; $i -lt $parts.Length; $i++) {
            if ($files.Contains(($parts[0..($i - 1)] -join '/'))) { throw "Payload uses a file as a directory: $file" }
        }
    }
    foreach ($required in @($Settings.mainExecutable) + @($Settings.companionExecutables) + @($Settings.requiredPayloadFiles)) {
        $name = (Get-PathParts $required) -join '/'
        if (-not $files.Contains($name)) { throw "Payload is missing $name." }
    }
    foreach ($component in $Settings.components) {
        if (-not ($files | Where-Object { $_.StartsWith($component.directory + '/', [StringComparison]::OrdinalIgnoreCase) } | Select-Object -First 1)) {
            throw "Payload has no files for component $($component.id)."
        }
    }
    foreach ($dependency in $Settings.prerequisites) {
        if ($dependency.package -and -not $files.Contains($dependency.package.Replace('\', '/'))) {
            throw "Payload is missing prerequisite $($dependency.package)."
        }
    }
    foreach ($service in $Settings.services) {
        if (-not $files.Contains($service.executable.Replace('\', '/'))) { throw "Payload is missing service $($service.executable)." }
    }
}

function Quote-Cpp([string]$Value) {
    return '"' + $Value.Replace('\', '\\').Replace('"', '\"').Replace([string][char]13, '\r').Replace([string][char]10, '\n').Replace([string][char]9, '\t') + '"'
}

function Add-InformationProfile($Lines, $Configuration) {
    $s = $Configuration.Settings
    $root = if ($Configuration.MachineInstall) { '%ProgramFiles%' } else { '%LocalAppData%' }
    $scope = if ($Configuration.MachineInstall) { 'Installer_InfoAllUsers' } else { 'Installer_InfoCurrentUser' }
    $startupScope = @{ user = 'Installer_InfoCurrentUser'; system = 'Installer_InfoAllUsers'; off = 'Installer_InfoOff' }[$s.startupScope]
    $modeLabels = @{ disabled = 'Installer_InfoOff'; unchecked = 'Installer_InfoUnchecked'; checked = 'Installer_InfoChecked'; required = 'Installer_InfoRequired' }
    $dataRoots = @{ PROGRAMDATA = '%ProgramData%'; LOCALAPPDATA = '%LocalAppData%'; APPDATA = '%AppData%' }
    $dataPaths = @(foreach ($item in $Configuration.DataLocations) {
        $path = if ($item.Type -eq 'registry') { $item.Root + '\' + $item.Path } else { $dataRoots[$item.Root] + '\' + $item.Path }
        if ($null -ne $item.Value) { $path += '  [' + $item.Value + ']' }
        if ($item.View) { $path += '  (' + $item.View + '-bit)' }
        $path
    })
    $packageRows = [ordered]@{
        Installer_InfoName = $s.productName
        Installer_InfoProductId = $s.productId
        Installer_Version = $s.version
        Installer_Publisher = $s.publisher
        Installer_InfoArchitecture = $s.architecture
        Installer_InfoMainExecutable = $s.mainExecutable
    }
    $rows = [ordered]@{
        Installer_InfoScope = @{ Key = $scope }
        Installer_InfoDefaultDirectory = $root + '\' + $s.defaultInstallSubdirectory.Replace('/', '\')
        Installer_InfoMinimumWindowsBuild = if ($s.minimumWindowsBuild) { [string]$s.minimumWindowsBuild }
        Installer_InfoAppendDirectory = $s.appendInstallDirectoryName
        Installer_InfoAllowExtract = $s.allowExtract
        Installer_InfoAllowSameVersion = $s.allowSameVersion
        Installer_InfoAllowDowngrade = $s.allowDowngrade
        Installer_InfoComponents = @($s.components | ForEach-Object { $_.label + '  [' + $_.directory + ']' })
        Installer_InfoPrerequisites = @($s.prerequisites | ForEach-Object { $_.name })
        Installer_InfoShortcutName = $s.shortcutName
        Installer_InfoDesktop = $s.defaultDesktopShortcut
        Installer_InfoStartMenu = $s.defaultStartMenuShortcut
        Installer_InfoStartupScope = @{ Key = $startupScope }
        Installer_InfoStartupMode = @{ Key = $modeLabels[$s.startupMode] }
        Installer_InfoStartupExecutable = $s.startupExecutable
        Installer_InfoStartupArguments = $s.startupArguments
        Installer_InfoStartupValueName = if ($s.startupScope -ne 'off') { $s.startupValueName }
        Installer_InfoFileAssociations = $s.fileAssociations
        Installer_InfoProtocols = $s.protocols
        Installer_InfoRegistryKeys = @($s.registryValues | ForEach-Object { $_.key + '  [' + $_.name + ']' })
        Installer_InfoServices = @($s.services | ForEach-Object { $_.id + '  [' + $_.executable + ']' })
        Installer_InfoPostInstall = if ($s.postInstallExecutable) { $s.postInstallCommand } else { @{ Key = 'Installer_InfoOff' } }
        Installer_InfoPostInstallMode = @{ Key = $modeLabels[$s.postInstallMode] }
    }
    $uninstallRows = [ordered]@{
        Installer_InfoUninstaller = $s.uninstallerName
        Installer_InfoPreserveData = $s.defaultKeepData
        Installer_InfoCleanupPaths = if ($dataPaths.Count) { ,$dataPaths } else { @{ Key = 'Installer_InfoNone' } }
        Installer_InfoProtectedPaths = $s.protectedPaths
        Installer_InfoPostUninstall = if ($s.postUninstallExecutable) { $s.postUninstallCommand } else { @{ Key = 'Installer_InfoOff' } }
        Installer_InfoPostUninstallMode = @{ Key = $modeLabels[$s.postUninstallMode] }
    }
    $formats = @{
        Installer_InfoDefaultDirectory = 'DefaultDirectory'
        Installer_InfoStartupExecutable = 'StartupExecutable'
        Installer_InfoStartupArguments = 'InstallDirectory'
    }
    $Lines.Add('enum class InstallerInfoFormat { Text, DefaultDirectory, StartupExecutable, InstallDirectory };')
    $Lines.Add('struct InstallerInformationEntry { const char* label; const wchar_t* value; const char* translation; InstallerInfoFormat format = InstallerInfoFormat::Text; };')
    $tables = [ordered]@{
        InstallerPackageInformation = $packageRows
        InstallerInformation = $rows
        InstallerUninstallInformation = $uninstallRows
    }
    foreach ($table in $tables.GetEnumerator()) {
        $entries = [Collections.Generic.List[string]]::new()
        foreach ($row in $table.Value.GetEnumerator()) {
            $value = $row.Value
            $label = Quote-Cpp $row.Key
            $format = if ($formats.ContainsKey($row.Key)) { ", InstallerInfoFormat::$($formats[$row.Key])" } else { '' }
            if ($value -is [bool] -or $value -is [Collections.IDictionary]) {
                $key = if ($value -is [bool]) {
                    if ($value) { 'Installer_InfoYes' } else { 'Installer_InfoNo' }
                } else { $value.Key }
                $entries.Add("    { $label, nullptr, $(Quote-Cpp $key) },")
            } elseif ($value -is [Collections.IList]) {
                foreach ($item in $value) {
                    $entries.Add("    { $label, L$(Quote-Cpp $item), nullptr$format },")
                    $label = 'nullptr'
                }
            } elseif (-not [string]::IsNullOrWhiteSpace($value)) {
                $entries.Add("    { $label, L$(Quote-Cpp $value), nullptr$format },")
            }
        }
        $Lines.Add("inline constexpr std::array<InstallerInformationEntry, $($entries.Count)> $($table.Key) = {{")
        $Lines.AddRange($entries)
        $Lines.Add('}};')
    }
}

function Add-TextProfile($Lines, [string]$Name, $Translations, $Settings) {
    $entries = [Collections.Generic.List[string]]::new()
    foreach ($language in $Translations.Keys) {
        $messages = $Translations[$language]
        if ($language -isnot [string] -or $messages -isnot [Collections.IDictionary]) { continue }
        foreach ($key in $messages.Keys) {
            $value = $messages[$key]
            if ($key -isnot [string] -or $key -notlike 'Installer_*' -or
                ($null -ne $value -and ($value -isnot [string] -or $value -match '[\x00-\x08\x0b\x0c\x0e-\x1f\x7f]'))) { continue }
            $value = ([string]$value).Replace('{product}', $Settings.productName).Replace('{publisher}', $Settings.publisher).Trim()
            $entries.Add("    { L$(Quote-Cpp $language), $(Quote-Cpp $key), L$(Quote-Cpp $value) },")
        }
    }
    $Lines.Add("inline constexpr std::array<TextEntry, $($entries.Count)> $Name = {{")
    $Lines.AddRange($entries)
    $Lines.Add('}};')
}

function Write-NativeProfile($Configuration, [string]$Destination) {
    $settings = $Configuration.Settings
    $fields = [ordered]@{
        Product = $settings.productName
        ProductId = $settings.productId
        Publisher = $settings.publisher
        Version = $settings.version
        InstallerEngineVersion = $Configuration.EngineVersion
        MainExecutable = $settings.mainExecutable
        UninstallerName = $settings.uninstallerName
        InstallDirectoryName = $settings.installDirectoryName
        ShortcutFile = $settings.shortcutName + '.lnk'
        AppUserModelId = $settings.appUserModelId
        StartupValueName = $settings.startupValueName
        StartupExecutable = $settings.startupExecutable
        ShutdownPipeName = $settings.shutdownPipeName
        WindowClass = $settings.productId + '.ModernSetup'
        DataMutexPrefix = 'Local\' + $settings.productName + '.Data.'
        UninstallKey = 'Software\Microsoft\Windows\CurrentVersion\Uninstall\' + $settings.productId
        AppPathKey = 'Software\Microsoft\Windows\CurrentVersion\App Paths\' + $settings.mainExecutable
        DefaultInstallSubdirectory = $settings.defaultInstallSubdirectory.Replace('/', '\')
        TempSubdirectory = $settings.tempSubdirectory.Replace('/', '\')
    }
    $lines = [Collections.Generic.List[string]]::new()
    $lines.AddRange([string[]]@('#pragma once', '#include <array>', 'namespace setup {'))
    foreach ($field in $fields.Keys) { $lines.Add("inline constexpr auto $field = L$(Quote-Cpp $fields[$field]);") }
    $managedPlan = (Quote-Cpp $settings.managedPlan).Replace([string][char]31, '\037').Replace([string][char]30, '\036')
    $lines.Add("inline constexpr auto ConfiguredManagedPlan = L$managedPlan;")
    $machineInstall = $Configuration.MachineInstall.ToString().ToLowerInvariant()
    $lines.Add("inline constexpr unsigned MinimumWindowsBuild = $($settings.minimumWindowsBuild);")
    $lines.Add('struct ComponentSetting { const wchar_t* id; const wchar_t* directory; const wchar_t* label; bool selected; };')
    $lines.Add("inline constexpr std::array<ComponentSetting, $($settings.components.Count)> Components = {{")
    foreach ($component in $settings.components) {
        $values = @($component.id, $component.directory, $component.label | ForEach-Object { 'L' + (Quote-Cpp $_) })
        $lines.Add('    {' + ($values -join ', ') + ", $($component.default.ToString().ToLowerInvariant())},")
    }
    $lines.Add('}};')
    $lines.Add('struct PrerequisiteSetting { const wchar_t* name; const wchar_t* key; const wchar_t* value; const wchar_t* package; const wchar_t* arguments; const wchar_t* sha256; };')
    $lines.Add("inline constexpr std::array<PrerequisiteSetting, $($settings.prerequisites.Count)> Prerequisites = {{")
    foreach ($dependency in $settings.prerequisites) {
        $values = @($dependency.name, $dependency.registryKey.Substring(5), $dependency.registryValue,
            $dependency.package, $dependency.arguments, $dependency.sha256 | ForEach-Object { 'L' + (Quote-Cpp $_) })
        $lines.Add('    {' + ($values -join ', ') + '},')
    }
    $lines.Add('}};')
    $publishers = @($settings.trustedPublisherSha256 | ForEach-Object { 'L' + (Quote-Cpp $_) })
    $lines.Add("inline constexpr std::array<const wchar_t*, $($publishers.Count)> TrustedPublishers = {$($publishers -join ', ')};")
    $lines.Add("inline constexpr bool MachineInstall = $machineInstall;")
    $explicitDirectory = $Configuration.HasConfiguredInstallDirectory.ToString().ToLowerInvariant()
    $lines.Add("inline constexpr bool HasConfiguredInstallDirectory = $explicitDirectory;")
    $lines.Add("inline constexpr auto ShutdownPipeCommand = $(Quote-Cpp $settings.shutdownPipeCommand);")
    foreach ($field in @('DefaultDesktopShortcut', 'DefaultStartMenuShortcut', 'DefaultKeepData', 'AppendInstallDirectoryName', 'AllowExtract', 'AllowSameVersion', 'AllowDowngrade', 'ShowHomeIcon', 'ShowCustomAfterExtract')) {
        $key = $field.Substring(0, 1).ToLowerInvariant() + $field.Substring(1)
        $value = $settings[$key].ToString().ToLowerInvariant()
        $lines.Add("inline constexpr bool $field = $value;")
    }
    $modeNames = @{ disabled = 'Disabled'; unchecked = 'Unchecked'; checked = 'Checked'; required = 'Required' }
    $startupMode = $modeNames[$settings.startupMode]
    $startupScope = @{ system = 'System'; user = 'User'; off = 'Off' }[$settings.startupScope]
    $lines.Add('enum class StartupPolicy { Disabled, Unchecked, Checked, Required };')
    $lines.Add("inline constexpr StartupPolicy StartupMode = StartupPolicy::$startupMode;")
    $lines.Add('enum class PostActionPolicy { Disabled, Unchecked, Checked, Required };')
    $lines.Add('struct PostActionSetting { const wchar_t* executable; const wchar_t* arguments; PostActionPolicy mode; const char* friendlyName; };')
    foreach ($action in @('PostInstall', 'PostUninstall')) {
        $key = $action.Substring(0, 1).ToLowerInvariant() + $action.Substring(1)
        $executable = Quote-Cpp $settings[$key + 'Executable']
        $arguments = Quote-Cpp $settings[$key + 'Arguments']
        $mode = $modeNames[$settings[$key + 'Mode']]
        $lines.Add("inline constexpr PostActionSetting ${action}{ L$executable, L$arguments, PostActionPolicy::$mode, `"Installer_${action}FriendlyName`" };")
    }
    $lines.Add('enum class StartupRegistryScope { System, User, Off };')
    $lines.Add("inline constexpr StartupRegistryScope ConfiguredStartupScope = StartupRegistryScope::$startupScope;")
    $startupArguments = @($settings.startupArguments | ForEach-Object { 'L' + (Quote-Cpp $_) })
    $lines.Add("inline constexpr std::array<const wchar_t*, $($startupArguments.Count)> StartupArguments = {$($startupArguments -join ', ')};")
    $lines.Add('struct DataLocationSetting { const wchar_t* type; const wchar_t* root; const wchar_t* path; const wchar_t* value; unsigned view; };')
    $lines.Add("inline constexpr std::array<DataLocationSetting, $($Configuration.DataLocations.Count)> ConfiguredDataLocations = {{")
    foreach ($entry in $Configuration.DataLocations) {
        $value = if ($null -ne $entry.Value) { 'L' + (Quote-Cpp $entry.Value) } else { 'nullptr' }
        $fields = @($entry.Type, $entry.Root, $entry.Path | ForEach-Object { 'L' + (Quote-Cpp $_) })
        $lines.Add('    {' + ($fields -join ', ') + ", $value, $($entry.View)},")
    }
    $lines.Add('}};')
    foreach ($field in @('CompanionExecutables', 'ProtectedPaths')) {
        $key = $field.Substring(0, 1).ToLowerInvariant() + $field.Substring(1)
        $values = @($settings[$key] | ForEach-Object { 'L' + (Quote-Cpp $_) })
        $lines.Add("inline constexpr std::array<const wchar_t*, $($values.Count)> $field = { $($values -join ', ') };")
    }
    $builtInText = Read-InstallerYaml (Join-Path $PSScriptRoot 'text.yaml')
    if ($builtInText -isnot [Collections.IDictionary]) { throw 'text.yaml must contain built-in messages by language.' }
    $lines.Add('struct TextEntry { const wchar_t* language; const char* key; const wchar_t* value; };')
    Add-TextProfile $lines 'BuiltInTranslations' $builtInText $settings
    Add-TextProfile $lines 'ConfiguredTranslations' $settings.text $settings
    Add-InformationProfile $lines $Configuration
    $lines.Add('}')
    [IO.File]::WriteAllLines($Destination, $lines, [Text.UTF8Encoding]::new($false))
}

function Add-SetupPayload([string]$Installer, [string]$Zip, $Settings) {
    if (-not ('PayloadArchive' -as [type])) {
        Add-Type -Path (Join-Path $PSScriptRoot 'PayloadArchive.cs')
    }
    $source = [IO.Compression.ZipFile]::OpenRead($Zip)
    try {
        Assert-PayloadEntries $source.Entries $Settings
        [PayloadArchive]::Append($Installer, $source)
    } finally { $source.Dispose() }
}

function Remove-BuildWorkspace([string]$Directory) {
    $full = [IO.Path]::GetFullPath($Directory)
    $tempRoot = [IO.Path]::TrimEndingDirectorySeparator([IO.Path]::GetFullPath([IO.Path]::GetTempPath()))
    if (([IO.Path]::GetDirectoryName($full) -eq $tempRoot) -and ([IO.Path]::GetFileName($full) -like 'EricSoftInstaller-*')) {
        Remove-Item -LiteralPath $full -Recurse -Force
    }
}

Export-ModuleMember -Function Read-InstallerConfig, Expand-InstallerPath, Assert-PayloadEntries, Write-NativeProfile, Add-SetupPayload, Remove-BuildWorkspace
