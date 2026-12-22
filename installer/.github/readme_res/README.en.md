<p align="right"><a href="../../README.md">简体中文</a> · <strong>English</strong></p>

# EricSoftInstaller

EricSoftInstaller packages Windows applications as a single Setup EXE from one YAML configuration. It supports graphical and silent installation, in-place upgrades, repair, and uninstall. A full installation registers the application with Windows and installs its uninstaller. The package can also offer an extract-only mode.

The installer uses native C++ and Win32 with a WinUI 3-style interface. It runs on Windows components without a separate WPF, .NET, Windows App SDK, or VC++ Redistributable installation. The host project determines the requirements of the application payload.

## Integration and packaging

1. Place the source in the host project's `installer` directory so that the build script is at `installer\build-setup.ps1`. Keep the build script, configuration, license, and `native` directory in their original relative locations. These examples follow the `main` branch. For a released version, use the README at the corresponding tag. [Download the current source](https://github.com/EricZhang233/EricSoftInstaller/archive/refs/heads/main.zip) · [Releases](https://github.com/EricZhang233/EricSoftInstaller/releases)
2. Fill in `productName`, `productId`, and `mainExecutable` in `installer.yaml`. Keep the bilingual comments and fill in or replace values at their existing keys. Replace `[]` or `{}` with indented entries for lists or mappings. Keep the same product ID, main executable filename, and installation scope across upgrades. [Configuration template](../../installer.yaml)
3. Prepare a runnable application directory or ZIP. Place the main program and executables listed in `companionExecutables` at the payload root. Builds require PowerShell 7.3 or later on Windows, Visual Studio C++ tools, and the Windows SDK. Set `architecture` to `x64`, `x86`, or `arm64` and use a matching toolchain and payload.

The example application is at `dist\app\SampleApp.exe`. The `publisher` and `version` fields are optional. Later examples reuse this product information.

```yaml
productName: 'Sample App'
productId: 'Example.SampleApp'
mainExecutable: 'SampleApp.exe'
publisher: 'Example Software'
version: '1.2.3'
```

Run this command from the host project's root to create `dist\SampleApp_Setup_1.2.3.exe`.

```powershell
pwsh -NoProfile -File .\installer\build-setup.ps1 -Config .\installer\installer.yaml -PayloadPath .\dist\app
```

| Build parameter | Purpose |
| --- | --- |
| `-PayloadPath` | Required for Setup builds. Pass an application directory or ZIP. |
| `-Config` | YAML configuration path. The default is `installer.yaml` in the working directory. |
| `-DestinationPath` | Output EXE path. When a payload is supplied, the output must be outside it. Setup defaults to `<main executable stem>_Setup_<version>.exe` next to the payload. An empty `version` omits the version suffix. |
| `-SignCertificateThumbprint` | Select a signing certificate in `Cert:\CurrentUser\My` with its 40-character hexadecimal thumbprint. Setup builds sign the embedded uninstaller first and then Setup. Demo builds sign the preview EXE. Both verify the signature. |
| `-TimestampUrl` | Authenticode RFC 3161 timestamp service. |
| `-VerifyRecovery` | Run the native lifecycle and interruption recovery tests for a per-user Setup build. |
| `-DemoMode` | Build a standalone UI preview. The default filename uses `_Demo` with the same version suffix convention. If `-PayloadPath` is omitted, the output defaults to the working directory. |

Relative build arguments are resolved from the working directory. `-PayloadPath` and `-DestinationPath` support path placeholders. Pass the actual YAML path to `-Config`. The YAML fields `icon`, `homeFile`, `eulaFile`, and `customFile` use paths relative to the configuration file.

Setup builds check that the main executable, `companionExecutables`, and `requiredPayloadFiles` exist. A match in `excludedPayloadPatterns` stops the build. Remove matching files during the host's packaging step. Payload limits are 100,000 ZIP entries, 4 GiB per file, and 8 GiB total after extraction.

Setup extracts payloads with the Windows Compression API. The build script checks the digest of its YamlDotNet dependency. For offline builds, place `yamldotnet.18.1.2.nupkg` in `yamldotnet\18.1.2` under the NuGet cache. The cache root comes from `$env:NUGET_PACKAGES` and defaults to `.nuget\packages` in the user's profile. YamlDotNet parses configuration at build time. [YamlDotNet 18.1.2](https://www.nuget.org/packages/YamlDotNet/18.1.2)

Signing requires the Windows SDK's SignTool and access to the certificate's private key. The signing certificate's SHA-256 fingerprint is added to the installer's trust list. Supply 64 hexadecimal characters for each additional fingerprint in `trustedPublisherSha256`. Setup checks the signature and certificate fingerprint before requesting elevation. Run an unsigned machine-wide test build from an already elevated terminal.

## Versioning

`version` is the application's display version. Setup and the uninstaller use it in EXE resources, Windows registration, and upgrade comparisons. Leave it empty, use a value such as `'1.2.3'` or `'1.2.3.4'`, or load it from a version file. Each numeric component ranges from 0 to 65535.

```yaml
version:
  file: '../src/Version.cpp'
  field: Version
```

Use a numeric version string in the host project's `src/Version.cpp`.

```cpp
constexpr char Version[] = "1.2.3";
```

The reader also accepts a `const string` declaration in `.cs` or an XML property in `.csproj` or `.props`. The default `field` is `Version`. The selected field must have exactly one matching declaration.

```yaml
version:
  file: '../dist/app/{mainExecutable}'
```

For an EXE, the reader tries its numeric product version first and then its numeric file version. Use `field: ProductVersion` or `field: FileVersion` to select one explicitly. These paths are relative to `installer.yaml`. The resolved application version is available as `{version}`.

The installer engine's release version is `esi::Version`. Release tags use `v<version>`, such as `v1.0.0`. The build writes the engine version into the `ESIVersion` resource of Setup, the uninstaller, and Demo. Setup and uninstall logs also record it. [Engine version source](../../esi-version.cpp)

## Paths, scope, and application data

`defaultInstallSubdirectory` selects the installation scope through a mode in braces. The default is `{AppData}`. A mode can be followed by a backslash and a subpath. Use single quotes around the full YAML value. With a mode alone, the app directory name comes from `installDirectoryName`, which defaults to `productId`.

| Mode | Default directory with the mode alone | Registration and shortcuts |
| --- | --- | --- |
| `{AppData}` | `%LocalAppData%\<app directory name>` | Current user's `HKCU`, desktop, and Start menu |
| `{UserPrograms}` | `%LocalAppData%\Programs\<app directory name>` | Current user's `HKCU`, desktop, and Start menu |
| `{ProgramFiles}` | Target architecture's `Program Files\<app directory name>` | `HKLM`, public desktop, and common Start menu |

`'{AppData}\Sample App'` resolves to `%LocalAppData%\Sample App` and `'{UserPrograms}\Sample App'` to `%LocalAppData%\Programs\Sample App`. For new installs and extraction, `appendInstallDirectoryName` is enabled by default. For example, with `installDirectoryName` set to `Sample App`, choosing `C:\Apps` uses `C:\Apps\Sample App`. Setup uses the path as supplied if it ends in `Sample App` or matches the full default directory. Set `appendInstallDirectoryName: false` to use a selected path or the value of `--directory` directly.

Build-time path placeholders include `{publisher}`, `{productName}` (or `{product}`), `{productId}`, `{version}`, `{architecture}`, `{mainExecutable}`, `{uninstallerName}`, `{installDirectoryName}`, `{shortcutName}`, and `{appUserModelId}`. A referenced value must be a valid single Windows path segment. For example, fill in the publisher before using `{publisher}`. The filename and directory fields can reference one another as long as the references are acyclic.

Placeholders work in files, directories, registry locations, payload matching patterns, and paths in command arguments. `excludedPayloadPatterns` matches placeholder values literally, including characters such as square brackets in a publisher name. Use double quotes around paths with spaces inside a single-string command. WinGet's installer input and manifest output also support these placeholders. The update manifest script accepts `-Config` for full product metadata.

```yaml
defaultInstallSubdirectory: '{AppData}\{publisher}\{productName}'
```

With the sample configuration, this selects `%LocalAppData%\Example Software\Sample App`.

Machine-wide installations default to Program Files and can use a custom directory or another volume. Registered upgrades, repairs, and uninstalls use the registered directory. Update packages must keep the product ID, main executable filename, and installation scope. Machine-wide install, upgrade, and uninstall require administrator rights. A silent run can still show UAC. [Windows installation context](https://learn.microsoft.com/en-us/windows/win32/msi/installation-context)

- **Application data** is created by the host application. Put removable data in `dataLocations`, which defaults to an empty list.
- **Data inside the installation directory** can be preserved with `protectedPaths`. It lists top-level files or directories. Builds reject payload entries with protected names. Deployment stops and preserves an existing file if an incoming payload conflicts with a file the installer does not manage.

The uninstaller cleans `dataLocations` when the user clears **Keep data** on the confirmation page or passes `--remove-data`. A directory entry includes its contents. A file entry identifies one file. Registry paths must be application-specific keys under `HKCU\Software` or `HKLM\Software`, and `value` limits removal to a single value. Filesystem entries support `%ProgramData%`, `%LocalAppData%`, and `%AppData%`. User paths and `HKCU` resolve for the user who started the operation. Use `view: 32` or `view: 64` to select a registry view. The default is the uninstaller's process view.

Use the locations the application actually writes. Data files and directories marked for cleanup must be outside the install directory. The example stores data and cache files under `%LocalAppData%\Example.SampleApp.Data` and uses the `RetrySeconds` value in the `Preferences` registry key.

```yaml
dataLocations:
  - type: directory
    path: '%LocalAppData%\{productId}.Data\data'
  - type: file
    path: '%LocalAppData%\{productId}.Data\cache.bin'
  - type: registry
    path: 'HKCU\Software\{publisher}\{productName}\Preferences'
    value: 'RetrySeconds'
```

## Running Setup

| Argument | Purpose |
| --- | --- |
| `--quiet` | Run silently. A normal install becomes an upgrade if the product is already installed in this scope, and uses the registered directory. |
| `--unattended` | Run silently and return 740 if elevation is required. |
| `--log <path>` | Append logs for the current execution context to the supplied file. |
| `--in-use <policy>` | Silent file lock policy. Use `force`, `close`, `fail`, or `restart`. |
| `--directory <path>` | Installation or extraction destination. With `--update`, it must match the full registered directory. |
| `--update` | Silently upgrade a registered installation of the same product. Fails if registration is missing or the directory does not match. |
| `--repair` | Use a Setup of the installed version to restore files and registered shortcuts while retaining component choices and data. |
| `--restart-after-install` | Relaunch the main application after a successful silent installation or upgrade. Use with `--quiet`, `--unattended`, or `--update`. |
| `--components <ID,...>` | Select optional components. Use `none` to deploy only required files. |
| `--uninstall --keep-data` or `--uninstall --remove-data` | Start the registered uninstaller from Setup and return its exit code after cleanup. |
| `--sha256 <digest>` | Verify the whole Setup EXE before deployment. Supply 64 hexadecimal characters, optionally prefixed with `sha256:`. |
| `--desktop` / `--no-desktop` | Choose whether to create a desktop shortcut during a new install. |
| `--start-menu` / `--no-start-menu` | Choose whether to create a Start menu shortcut during a new install. |
| `--startup` / `--no-startup` | Set sign-in startup, subject to `startupScope` and `startupMode`. |
| `--extract` | Extract only the payload files. Can be combined with `--quiet`. |
| `--help` | Show console help. |

On a new graphical installation, `defaultDesktopShortcut` and `defaultStartMenuShortcut` set the initial shortcut selections. An upgrade keeps the existing Start menu choice and creates a desktop shortcut if the previous one still exists. Repair restores registered shortcuts.

`force` is the default silent file lock policy. An upgrade asks the application to exit and can end verified blocking processes when necessary. `close` requests a normal exit only. `fail` returns a file-in-use error immediately. `restart` returns 1604 when it detects a lock so the caller can retry after restarting Windows.

Silent processes return an exit code. `0` means success, `1` is a generic failure, and `2` indicates an invalid or unmatched Setup SHA-256 digest. Other common codes include `32` for a locked file, `87` for invalid arguments, `112` for insufficient space, `740` for required elevation, `1223` for cancellation, `1604` for retry after a restart, and `1605` when Setup cannot find a registered product to uninstall.

### Start at sign-in

| `startupScope` | Registry scope |
| --- | --- |
| `user` | Start when the current user signs in, registered under `HKCU`. |
| `system` | Start when any user signs in, registered in the machine's `HKLM` registry view. |
| `off` | Disable startup and hide the checkbox by default. |

| `startupMode` | Checkbox behavior with `user` or `system` |
| --- | --- |
| `unchecked` | Default. Starts unchecked and can be enabled. |
| `checked` | Starts checked and can be disabled. |
| `required` | Always checked. `--no-startup` is rejected. |

`startupExecutable` accepts a path relative to the deployed directory, `{installDir}\...`, or an absolute path to an external EXE. An empty or invalid target hides the checkbox. Put each argument in a separate `startupArguments` entry. `{installDir}` resolves to the final deployment path, and a value with spaces is passed as one argument.

The expanded startup command must fit the Windows Run key's 260-character limit. [Microsoft Run registry keys](https://learn.microsoft.com/windows/win32/setupapi/run-and-runonce-registry-keys)

This example assumes that `SampleApp.exe` supports `--background` and `--settings <file>`.

```yaml
startupScope: user
startupMode: checked
startupExecutable: '{mainExecutable}'
startupArguments:
  - '--background'
  - '--settings'
  - '{installDir}\settings.json'
```

After deployment, the installer writes the command under `Software\Microsoft\Windows\CurrentVersion\Run` in the selected hive. The value name comes from `startupValueName`. The `system` scope requires registry write permission and protected permissions on the executable and transaction directory. Optional modes read the current registry state. An upgrade retains the selected state and migrates it according to the configuration. Switching to `off` or uninstalling cleans up startup entries the installer can identify.

### Version changes and extraction

`allowSameVersion` defaults to `true` to allow a same-version reinstall. `allowDowngrade` defaults to `false` to block replacement by an older version. Both take `true` or `false`. Omitted, empty, or invalid values use the defaults. The Version change page shows the installed and target versions side by side. If a version rule blocks the operation, the UI explains the reason and disables the action. A silent run returns `1`.

Setup compares the application version and the registered Windows version numerically by component. A missing fourth component is treated as `0`, so `1.2.3` and `1.2.3.0` are equivalent. Setup skips this comparison on a new install or when the versions cannot be compared.

`allowExtract` controls extract-only availability in the UI, help, and CLI. It defaults to `true`. Passing `--extract` when it is disabled returns `1`. Extract into a separate directory. Existing installation directories are rejected. Extracting again into a separate directory replaces files with the same names.

## Components, prerequisites, and Windows integration

Setup checks disk space for the payload and backups of the files it manages. Use `minimumWindowsBuild` to set a higher minimum Windows build.

Each `components` entry declares an `id`, a separate top-level payload `directory`, and optional `label` and `default` values. The label defaults to the component ID and the choice to `true`. Upgrades reuse saved choices for available components. Change them in the GUI or with `--components`. Clearing a component removes its managed files.

Each `prerequisites` entry requires `name` and a `registryKey` under `HKLM\Software`. Use `registryValue` to check for a particular value. A bundled `package` requires a payload-relative EXE path and its `sha256`, with optional `arguments`. When a prerequisite is missing, Setup verifies and executes its bundled installer in configuration order and rechecks each dependency before deployment. Uninstall retains the prerequisites.

`fileAssociations` adds the app to the **Open with** list for the specified extensions. `protocols` registers URL schemes. The file or URL is passed to the main application. `registryValues` writes under `Software\<productId>`. Each entry supplies a relative `key`, `name`, and string `value`.

`services` applies to machine-wide installs. Each entry declares an `id`, an `executable` within the deployed directory, and optional `arguments` and `start` values. The start mode is `manual` or `automatic`. Services run as LocalService under `<productId>.<id>`. Setup checks access permissions on the service executable and its directories before registration, including at custom destinations.

## Native custom pages

`homeFile`, `eulaFile`, and `customFile` accept `.cpp` paths relative to `installer.yaml`. The selected sources are compiled into Setup or Demo. An empty path, missing file, or mismatched extension uses the standard flow. Compilation errors or invalid entry points in supplied source files fail the build.

### Welcome page content

For `homeFile`, include `InstallerPage.h` and define `void setup::DrawHomePage(const setup::InstallerHomeContext&)`. Create Win32 controls inside `context.content`. Use `context.dpi` for scaling and `context.font` for text. Setup draws the heading, version, and bottom actions. An empty `homeFile` shows the built-in welcome or installed-product text. [Page interface](../../native/setup/InstallerPage.h)

`showHomeIcon` is on by default. Set it to `false` to hide the icon next to Setup's welcome heading while continuing to use the icon in the EXE and window. Setup, the uninstaller, and Demo share `icon`. Without a valid ICO, the build prefers the full Windows Installer (`msiexec.exe`) icon group and retains its source sizes and color depths.

### EULA and Custom pages

- `eulaFile` defines `setup::EulaPage`. It appears second in graphical setup, upgrade, or extraction. The page source controls acceptance and uses the standard **Next** button.
- `customFile` defines `setup::CustomPage`. After a successful graphical installation or upgrade, the result page leads to Custom via **Next**. Set `showCustomAfterExtract: true` to offer this page after graphical extraction. After Custom, the result page offers to open the app or its directory for installation or upgrade, or the destination for extraction.

Include `InstallerPage.h` and define the appropriate `const setup::InstallerPage` object. The constructor takes `draw`, `canContinue`, optional `onContinue`, and optional `title` in that order. Both page objects and the welcome drawing function can share a source file.

| Callback | Behavior |
| --- | --- |
| `draw` | Create and lay out Win32 controls inside `context.content`. Use `GetClientRect` for the available area and `context.dpi` and `context.font` for consistent scaling and text. |
| `canContinue` | Decide whether **Next** is enabled. Setup calls it after creating the page, on control notifications, and before navigating onward. Returning `false` disables the button. |
| `onContinue` | Optional. Runs when `canContinue` is true and the user clicks **Next**. It can save user choices. |
| `title` | Optional. Returns the page title as `const wchar_t*`. An omitted callback or a null, empty, or whitespace-only result uses the localized default title. |

The preset titles are **End User License Agreement** and **Custom Page**. Override them with `Installer_EulaTitle` and `Installer_CustomTitle` under `text`. Setup and Demo use the same title selection rules.

Call `context.RefreshNavigation()` after changing control state programmatically to request another check. Navigating back or changing the system appearance may rebuild the page, so store inputs that should persist outside the controls. `context.installDirectory` is valid during callbacks. EULA may appear before the final destination is selected, while Custom receives the deployed path. Silent runs skip both pages.

## In-app updates

The host discovers releases, downloads Setup, and verifies the digest before launch. This example assumes that `$setupPath` is the full path to the downloaded EXE and that `$expectedSha256` came from a verified, signed manifest. `--update` finds the registered directory using the product ID and installation scope. Save application state, launch Setup, and exit promptly to release any files that need replacement.

```powershell
if ((Get-FileHash -LiteralPath $setupPath -Algorithm SHA256).Hash -ne $expectedSha256) {
    throw 'Setup SHA-256 mismatch.'
}
Start-Process -FilePath $setupPath -ArgumentList @(
    '--unattended', '--update', '--in-use', 'close',
    '--sha256', $expectedSha256, '--restart-after-install'
)
```

`--sha256` makes Setup verify the entire EXE again before deployment. Pass `--restart-after-install` for each run that should relaunch the main application. Relaunch errors are logged and leave the installation result successful. With `--unattended`, the caller needs sufficient privileges for a machine-wide update. Use `--quiet` to let Setup request elevation.

A silent upgrade with `close` or `force` requests the main application to exit and waits for configured companion processes. The main application can implement the pipe named by `shutdownPipeName` and read the UTF-8 command in `shutdownPipeCommand`. Setup also sends a close request to the main window.

`Update.ps1` generates a JSON update manifest and detached `.p7s` signature for a signed Setup. Consumers verify the manifest signature and product ID. If `-Apply` is supplied and a newer release is found, the script downloads Setup, checks its signature, version, and SHA-256, then runs the upgrade. `New-WinGetManifest.ps1` creates a single-file WinGet manifest from the publisher, Setup version, HTTPS download URL, and the application's license.

## Uninstall

Start uninstall from Windows Installed apps or run `uninstallerName` in the installation directory. The default is `Uninstall.exe`. A direct silent invocation requires `--keep-data` or `--remove-data`. `defaultKeepData` sets the initial GUI choice and the choice registered in the Windows silent uninstall command.

If `dataLocations` contains multiple entries, the confirmation and result pages list them on separate lines below **Application data locations**. The result displays the program directory and application data locations whether data was kept or removed. An empty list displays **Not configured**.

Automation can use a Setup for the same product and installation scope to launch the uninstaller and wait for its exit code.

```powershell
$setup = Start-Process -FilePath '.\dist\SampleApp_Setup_1.2.3.exe' -PassThru -ArgumentList @(
    '--uninstall', '--keep-data', '--unattended'
)
$setup.WaitForExit()
if ($setup.ExitCode -ne 0) {
    throw "Uninstall failed with exit code $($setup.ExitCode)."
}
```

Use `--remove-data` to clean up application data. When launched directly, the installed uninstaller exits after handing off to its worker process.

## Post-install and post-uninstall actions

Configure `postInstallCommand` and `postInstallMode`, and separately `postUninstallCommand` and `postUninstallMode`, in `installer.yaml`. The post-install action applies to installation and upgrades. Each action starts asynchronously after its operation succeeds. A launch failure is logged and leaves the operation result successful.

| Mode | Graphical confirmation | Silent behavior |
| --- | --- | --- |
| `disabled` | Hide the checkbox | Skip the action |
| `unchecked` | Initially unchecked and editable | Skip the action |
| `checked` | Initially checked and editable | Run the action |
| `required` | Always checked and locked | Run the action |

An empty or omitted command disables its action. A configured command defaults to `required` when the mode is omitted. Set the checkbox labels per language under `text`. An empty label uses the built-in text.

```yaml
postInstallCommand: '"{installDir}\{mainExecutable}" --welcome'
postInstallMode: checked
postUninstallCommand: '"C:\Program Files\Example Software\Maintenance\Cleanup.exe"'
postUninstallMode: unchecked
text:
  zh-CN:
    Installer_PostInstallFriendlyName: "打开欢迎指南"
    Installer_PostUninstallFriendlyName: "运行维护工具"
  en:
    Installer_PostInstallFriendlyName: "Open the welcome guide"
    Installer_PostUninstallFriendlyName: "Run the maintenance tool"
```

A command can use a program name from the Windows system directory, an absolute executable path, or `{installDir}\...`. Environment variables in the executable path expand, and `{installDir}` in the path and arguments resolves to the actual install directory. The uninstall command must still be available after cleanup. The post-install action inherits the initiating Setup's privileges. The post-uninstall action inherits the uninstall worker's privileges. Both start from the executable's own directory.

Shortcut, startup, and post-install choices on the install confirmation page, and data retention and post-uninstall choices on the uninstall page, flow across the available space. A choice moves to the next line as a whole when it does not fit.

## File lock handling

If a graphical upgrade or uninstall detects a lock, it shows programs and paths together in a scrollable **Items in use** list. **Cancel** stops the operation, and **Retry** scans again after the user closes any blocking program. **Release locks and continue** ends verified processes by PID using `taskkill /F`, then checks again. A UAC prompt appears when administrator rights are required. The page is skipped when there are no locks.

Silent upgrade and uninstall use the selected `--in-use` policy. When files to replace or delete encounter a sharing violation, the installer uses Windows Restart Manager to identify the locking processes.

## Package information

Open package information with the circular **i** at the lower left of the installer or uninstaller welcome page. Click it again to return.

| Section | Contents |
| --- | --- |
| Installer information | EricSoftInstaller description, engine version, and project homepage. |
| App information | Product name, product ID, display version, publisher, architecture, and executable. |
| App installation settings | Installation scope, directories, shortcuts, start at sign-in, Windows integrations, post-install command, and checkbox policy. |
| App uninstall settings | Uninstaller, default data retention, data locations, protected paths, post-uninstall command, and checkbox policy. |

Registered applications show the registered directory. Before installation, the page uses the packaged directory configuration. With the directory setting omitted, the directory row shows the default path and fields that depend on the deployed path retain the `{installDir}` placeholder.

## Languages, logs, and recovery

The installer and uninstaller load their built-in labels from `text.yaml`. Override individual labels by language in the `text` mapping in `installer.yaml`. Omitted keys use built-in text. Explicitly empty values hide fields that support it. The lookup checks the Windows UI language, related locales, and then English. `{product}` and `{publisher}` resolve to product metadata. [Built-in strings](../../text.yaml)

Standard-user logs are stored under the system's temporary directory at `<tempSubdirectory>\setup\<process ID>.log`. Elevated processes default to `Program Files\EricSoftInstaller-Logs\<product ID>`. Check the respective logs for each privilege context when execution crosses an elevation boundary.

After an interrupted install, upgrade, or uninstall, rerun Setup for the same product and scope, or rerun the installed uninstaller if it is still available. Recovery rolls back an uncommitted transaction or completes cleanup for a committed one. If the application is still present after recovery and needs removal, start uninstall again. Keep the install directory and logs when troubleshooting a recovery failure.

## Pre-release verification

- Use the [Demo UI preview](#demo-ui-preview) to review layouts, translations, and control states for the current configuration.
- Build a per-user package with default shortcut settings and add `-VerifyRecovery` to run the native lifecycle and interruption tests. The tests use the system temp directory and an isolated per-user registry branch.
- Test install, upgrade, uninstall, shortcuts, and Windows registration with the real payload on the target Windows version and architecture. Repeat the machine-wide lifecycle at a custom destination. Machine-wide uninstall workers use a protected temporary directory. Verify UAC, shared shortcuts, and `HKLM` registration under a standard account.
- Verify directory name completion, extraction, same-version installation, and downgrade behavior. With C++ pages enabled, test both allowed and blocked navigation.
- Verify application shutdown and optional relaunch. Pass both correct and incorrect SHA-256 digests. After signing or other post-processing, generate a new digest for the final EXE and rerun deployment.
- Verify both uninstall data choices in a dedicated test directory. Check post-install and post-uninstall checkbox behavior in the graphical and silent flows.

### Demo UI preview

Build a standalone preview EXE from the same YAML used for Setup. Demo uses the configured product information, icon, translations, components, data locations, action names, and native custom pages. The preview build can omit `-PayloadPath`. If `version` comes from a file, provide the referenced file.

```powershell
pwsh -NoProfile -File .\installer\build-setup.ps1 -DemoMode -Config .\installer\installer.yaml
```

Use the floating toolbar at the upper left to select **First install**, **Upgrade**, **Same-version install**, **Downgrade**, **Extract only**, or **Uninstall**. When **Use navigation buttons** is checked, use the toolbar's **Previous** and **Next** buttons to inspect states. Clear it to follow the simulated wizard using the installer's own buttons and options. Changing the toggle or scenario returns to the selected scenario's welcome page and restores the defaults. Drag the toolbar by its title bar.

Demo uses simulated installation records, file lock reports, and operation results. It covers Welcome, package information, EULA, directory selection, components, confirmation, progress, locks, result, Custom, and the final page. It provides running, cancelling, successful, failed, and cancelled states. The same-version and downgrade pages respect the actual configuration. If EULA or Custom is unconfigured, its preview shows a placeholder.

The interactive mode simulates progress, lock handling, and results. Closing the result returns to the simulated welcome page. Built-in actions only alter preview state. Opening the directory, launching the application, and visiting the project link are also preview-only. Custom pages use a simulated **Next** state. Real Setup calls `canContinue` and `onContinue`. Use `SETUP_DEMO` in host page code to limit custom control handlers to interface behavior in Demo. Select Demo through the build flag.

## License

The installer template is MIT-licensed. Retain the copyright notice and license when copying or modifying the template. The build embeds the license in Setup, the uninstaller, and Demo. [MIT License](../../LICENSE)

The MIT license lets closed-source applications integrate this installer. Please avoid maintaining a separate modified copy. We welcome feature requests, feedback, and contributions to the project. [Open an issue](https://github.com/EricZhang233/EricSoftInstaller/issues)

If you modify the installer, please submit all your changes to the upstream repository in a pull request. [Open a pull request](https://github.com/EricZhang233/EricSoftInstaller/pulls)
