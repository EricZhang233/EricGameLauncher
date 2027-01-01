# EricGameLauncher CLI Integration Guide

## When to use

Use the CLI when the user wants to control their EricGameLauncher library from a terminal or automate launcher operations, such as launching, listing, searching, adding, editing, removing, sorting, scanning, settings, updates, announcements, shortcuts, or storage mode.

## Executable location

`EricGameLauncher.Cli.exe` is shipped in the same directory as `EricGameLauncher.exe`. Run it from that directory or use the full path.

## Golden rules

1. When unsure about a command, run `EricGameLauncher.Cli.exe -help` first.
2. Use `--json` whenever you need structured output to parse.
3. Exit code `0` means success, `1` means error. Do not ignore the exit code.
4. Running the CLI with no recognized command prints the help screen.
5. The `-debug` flag switches to local data and cache paths.
6. In JSON mode stdout contains JSON only; diagnostics and progress go to stderr. Mutation commands return a JSON success/exitCode result. Unknown commands return a nonzero exit code.
7. Item IDs remain stable when paths are edited and are preserved when an item moves to the recycle bin. Add, edit and scan import check only the active list for duplicate paths: an item may be re-added while an older copy stays in the recycle bin. Each recycled entry also carries a `recycleId` (shown by `list --recycle` and emitted in JSON); use `restore --recycle-id <recycleId>` when several recycled entries share one item ID.
8. A failed launch returns an error; it does not mean the game was started.
9. A corrupt configuration is preserved and writes fail explicitly. Restore its `.bak` or repair it before retrying. Concurrent item modifications are serialized across processes.
10. Options are checked before configuration writes: valued options require a value, Booleans accept only true/false/1/0, and unknown, repeated or conflicting options fail. An edit requires at least one change option.
11. Scan selection limits invalid detection to the selected platforms; only all/default scans include local entries. Unavailable or incomplete platform scans do not prove uninstallation. Missing or failed platforms are excluded from invalidation and deletion. Other platforms continue scanning and support automatic actions. JSON `scanStatus` reports requested, completed, unavailable and failed platforms. Use `FailureCodes` for automation and `Failures` for localized messages. Platform probes expose `ErrorCode` and `Error`. `--import` cannot be combined with `--invalid` or `--delete-invalid`; this is rejected before scanning in both output formats.

## Commands

`add` and `edit` accept `--isplatform true|false` and `--pin true|false` for all items. Pin is managed solely by application configuration and the property Pin toggle. Platform items default to pinned; explicit choices persist. All Jump List entries use Tasks in two sections: pinned platforms, then frequent nonplatform items. Fixed nonplatform items lead the frequent section in main panel order, followed without a separator by unpinned items ranked by successful launch count, ties in main panel order. A single system separator divides platforms and frequent items when both sections have entries. Unpinned platforms stay hidden. There are no custom destination categories, system pin synchronization, temporary pin candidates, or manual system pin prompts. Tasks cannot be pinned or removed through Windows. Screen space still limits visibility. Existing legacy system pins can be unpinned manually. JSON item output includes IsPlatform, Pin and LaunchCount.

`scan --google [--import] [--json]` reads the Google Play Games SQLite library, decrypting locally with the current Windows user's DPAPI key and AES-GCM. `scan --all` includes it. Packages prefixed with com.google or com.android are excluded. An unavailable library is an error, not evidence of an uninstall. GUI, CLI and Jump List main launches share successful launch counts; manager, alongside and custom actions do not count separately.

`scan --wegame [--import] [--classify] [--json]` reads the current user's WeGame SQLite installation manifest and decodes its two QQTEA-encrypted fields locally. It checks only immediate child directories of the recorded library roots, matches Rail game IDs against the installed list, and requires the game's WeGameLauncher/launcher.exe. Names come from directory names with the matching numeric suffix removed. The WeGame manager is preserved on import when found. Existing entries pointing to another executable inside the same game directory are treated as the same game. No installed-program enumeration or whole-disk scan is used; unsupported or damaged manifest data is an error. `scan --all` and GUI scanning include WeGame. Uninstall records remain a researched fallback, not an enabled scanner.

- `list [--recycle] [--json]` — list active items or the recycle bin (recycle entries include `recycleId`)
- `launch --id <id> | --title <title> | --path <path> [--admin] [--alt] [--alongside]` — launch a game or application

For stored items, `--alongside` runs the configured alongside command for this launch even when its saved switch is off. Without the flag, the saved switch applies. It never changes that switch or starts the command twice. An empty alongside command does nothing. Alongside failures return a launch error; a successful main launch still counts once. `--path` launches only the supplied command.

`launch --admin` temporarily elevates the selected main or alternative command for ID, title, and path selectors. Alongside commands use their saved independent privilege. Omitting `--admin` uses the selected command's saved privilege. A launch override preserves the stored settings.

Executable Windows shortcuts imported through the property picker retain their `.lnk` path, including the shortcut's arguments and working directory. Keep the shortcut file available after importing. Bare commands such as `cmd.exe /d /c exit 0` may include arguments and use Windows command lookup. Existing unquoted file paths with spaces are supported, and quoting the executable path makes its boundary explicit. Shell built-ins require an explicit shell command.

Google Play Games shortcut matching accepts mixed-case `id` keys and percent-encoded package IDs. Malformed or unmatched targets leave installed games available. Duplicate matches use a stable URI ordering, retaining the selected shortcut's original launch URI.
- `platform --id <id> | --title <title>` — launch the platform manager
- `add --title <title> --path <path> [--admin] [--icon <path>] [--platform <name>] [--mgr <path>] [--alt <path>] [--alongside <path>]` — add a new item
- `edit --id <id> [options]` — edit an item; run `edit --help` for all supported fields

Edits retain concurrent changes to other fields. A conflicting change returns an error. Reload the item before retrying. Property saves preserve custom menu entries beyond the first ten visible rows. Use `--custom-add`, `--custom-remove`, and `--custom-clear` to manage the full list.
- `remove --id <id> | --title <title> [--permanent]` — remove an item (to recycle bin by default)
- `restore --id <id> | --recycle-id <recycleId> | --title <title> | --all` — restore items from the recycle bin; restore fails if the main list already holds the same path or ID
- `recycle --list | --mark <id> | --empty | --purge | --clean [--json]` — manage the recycle bin (for `--mark`, an item ID or recycle ID is accepted)
- `scan [{platformOptions} | --all] [--classify] [--invalid] [--delete-invalid] [--import] [--json]` — scan for installed games
  `--classify` lists saved entries from missing or failed platforms separately as `unverifiedGames` in JSON. Unselected platforms are excluded.
- `search <query> [--json]` — search by title, path, pinyin, or pinyin initials
- `sort --list | --id <id> --move-up | --move-down | --swap-with <id>` — reorder items

Update installation and repair verify the downloaded package against the GitHub asset SHA256 digest before proceeding. A missing or invalid digest, a hash mismatch, or an updater failure returns an error without reporting the update as ready.
- `platforms [--list | --probe | --set <option>.<key>=<value> | --reset <option>] [--json]` — list built-in adapters, inspect availability and library roots, or configure one adapter. Use the scan flag without leading dashes. Keys include enabled (true/false), timeout (1–3600 seconds, default 120), and adapter options returned by --list. Inspect schema and version in --list --json before editing. Use stable choice values, invariant decimal numbers and semicolon-separated absolute folder paths. Reset replaces the saved settings for one adapter including timeout and enabled. If migration fails, keep the original data until the user explicitly requests a reset. Disabled adapters do not scan or invalidate entries.
- `settings --list | --get <key> | --set <key>=<value>` — view or modify settings
- `config --export --path <backup.zip> [--json]` — export settings, library, recycle bin and referenced icons
- `config --import --path <backup.zip> [--settings] [--items] [--preview | --replace | --merge] [--json]` — preview or import a configuration backup
- `config --import-legacy --path <program-folder> --preview [--json]` — preview the old portable copy and resolved data source
- `config --import-legacy --path <program-folder> --recycle-source [--replace | --merge] [--json]` — import all available sections and recycle the old program folder after success

Legacy import reads the selected copy's `Data` folder first and looks up the old shared system data when that folder is absent. The shared system data directory is retained. In JSON, `sourceRecycled` reports whether cleanup succeeded and `cleanupWarning` explains when the configuration was imported but the old folder remains.

`config --import --preview` validates the backup and reports its original filename, format/configuration/generator versions, local creation time, selected sections, missing icons and whether current configuration conflicts. It does not import data. Select either or both sections; omitting both selects both. An import into existing configuration requires explicit `--replace` or `--merge`; no implicit overwrite is allowed. Replace only replaces selected sections. Merge preserves existing setting values, fills missing keys, skips duplicate launch targets across the library and recycle bin and renews conflicting IDs for new items. Settings imports synchronize Quick Start and recommend restarting the GUI. JSON reports `quickStartSynchronized=false` if synchronization fails while the imported configuration remains saved. A concurrent change causes import to fail; preview and reconfirm before retrying. ZIP exports exclude game files, temporary caches, launch counts and announcement read state. Encrypted GitHub tokens may need re-entry on another computer or Windows account.

`settings --set lang=EN|Zh-CN|system` persists the language selection for the GUI and later CLI processes. `--get lang` returns the effective language. The default `system` follows Windows. CLI command messages use the CLI resource dictionary.

Item JSON includes independent `IsMgrAdmin`, `IsAltAdmin`, and `IsAlongsideAdmin` flags. Recycled items with deletion timestamps also expose `DeletedAt` and `deletionDeadline` as ISO timestamps. Added fields preserve the existing item-query shape.

Announcement refresh failures return a nonzero exit code and retain the last successful snapshot within a running process. Read markers merge current disk state under a cross-process lock before an atomic write. Failed marker writes retain the previous read state and report failure.

GUI scans belong to one dialog session. Closing the dialog cancels that session. Import and deletion remove result rows only after successful persistence. Skipped deletion candidates remain available for review. Property saves determine automatic platform labels from the submitted command, and explicit custom platform labels persist across command changes. Platform-manager actions are available when Core can resolve a target, including an explicit custom manager.

Icon sizes share the 32–512 range across interfaces. Icon extraction, title suggestions, and file location use the parsed executable target. Custom-command launches return the same failure result as main launches.

Icon maintenance records ownership of newly generated and imported cache files. It preserves library, recycle-bin, active-draft, producer, and published Jump List references. Unreferenced owned files are collected on library changes and startup. Historic files without ownership records are retained. Failed producers may retain their pending files until that process exits. Bitmap lookup metadata is capped at 512 entries, with dead weak references removed during insertion.

Storage transfer retains source data. Completed transactions and successful rollbacks remove their temporary backups. Incomplete transfers retain a journal for recovery on the next transfer. Historic backup folders without a journal are preserved for manual recovery.

Registered installations always use system storage. Portable copies can switch between system and portable storage when the directory is writable. Copies under Program Files or Windows, or whose directory or existing Data directory is not writable, also require system storage. A stored portable preference is ignored, the GUI switch is hidden, and both `storage --switch portable` and `settings --set storageMode=portable` fail while storage is locked, including when running as administrator.

The shared Settings panel offers configuration import and export in every mode, including registered installations and copies whose storage mode is locked. One icon button in the data action row opens a single modal for importing, exporting, section selection, conflict policy and results. It can export a user-named ZIP with the `EricGameLauncher.config.json` format identifier and version metadata, without a Files list. It includes settings, active and recycled items, referenced icons and the custom application icon. GitHub tokens retain their existing Windows encryption. Import validates archive structure and configuration contents first, then offers independent Settings and Items-and-icons checkboxes. Existing data requires Replace or Add without duplicates: Replace replaces the selected sections; merging preserves existing setting values, adds missing keys, skips equivalent launch targets and assigns fresh IDs for new items that collide. Unselected sections are retained. Interrupted imports recover before the next configuration access.

`iconSize` accepts finite numbers from 32 through 512, using a decimal point. Invalid stored sizes fall back to 118 and are recorded in the log. Complete any required configuration migration before changing settings. A rejected save returns failure. Token saves restore the previous active value on failure and can be retried with the same input.

Updates and repairs take an exclusive installation-directory lock before recovering or applying files. A competing updater fails with `UPDATE_IN_PROGRESS`. The operating system releases the lock when its owner exits, allowing a later retry to recover an interrupted transaction.
- `update --check [--channel <stable|latest>] [--json] | --install | --repair [--channel <stable|latest>] | --history [--json]` — check, install, or force-reinstall updates, or print the full update history (oldest first, requires network access to GitHub)
- `announcements --list | --read <id>` — view server announcements
- `install` — create desktop and Start menu shortcuts in portable mode; disabled for registered installations
- `uninstall --keep-data | --remove-data` — silently uninstall a registered copy with an explicit data choice; bare `uninstall` only removes shortcuts in portable mode
- `storage --status | --switch <system|portable>` — view or switch storage mode
- `exit` — stop the app and its background host (the quick start setting is kept)
- `skill` — print this integration guide
- `version` — show the version

## Settings keys

LaunchCount counts successful main launches and is stored as `launchCount` on each entry in `items.yaml`. It travels with the entry through configuration export, import, and the recycle bin. Entries without a saved count start at zero.

`launchMode` (single|double), `closeAfterLaunch` (true|false), `quickStart` (true|false), `iconSize` (32-512), `updateChannel` (stable|latest), `githubToken`, `appIconPath`, `appTitle`, `lang` (Zh-CN|EN), `storageMode` (system|portable), `windowX`, `windowY`, `windowWidth`, `windowHeight`.

`quickStart` makes the launcher run as a background host registered for auto start at sign-in; it is disabled by default. The host preloads configuration data, validates and rebuilds icons, completes one warm UI pass and then releases the interface. The main window keeps normal window semantics — closing it closes the window — while the host stays resident with the warmed resources, so the next launch shows the window within a fraction of a second. Use `settings --set quickStart=true|false` to control it; `settings --list` also reports `quickStartRegistered`, `quickStartCommand` and `quickStartHostRunning`.

Startup animations are enabled by default and follow the Windows animation setting, independently of Quick Start. Disabling system animations switches directly between the splash and main view.

## Examples

```
EricGameLauncher.Cli.exe list --json
EricGameLauncher.Cli.exe launch --title "Counter-Strike 2"
EricGameLauncher.Cli.exe add --title "My Game" --path "C:\Games\game.exe" --admin
EricGameLauncher.Cli.exe search "cs"
EricGameLauncher.Cli.exe settings --set lang=EN
EricGameLauncher.Cli.exe settings --set quickStart=true
```

## Notes

- Updates verify the GitHub SHA-256 digest. Registered installations apply the Setup EXE silently. Portable copies apply the ZIP release asset.
- Run Setup with `--help` for the full list of options. Use `--quiet --extract --directory <path>` to extract the application files without creating shortcuts or registering an installation. Use `--update` for a registered installation and `--repair` with a Setup of the installed version. A fresh installation defaults to a Start menu shortcut and no desktop shortcut or login startup.
- Installation and extraction append `EricGameLauncher` when the selected directory has a different final folder name. Registered silent updates retain their existing directory.
- Before a command loads configuration, the configuration updater checks the path history for the selected storage mode. When the latest location has no usable configuration, it copies the newest usable configuration as-is, and the CLI process restarts with the same arguments. Portable history is relative to the program directory.
- Choose Keep data in the uninstaller or pass `--keep-data` with `--quiet` to retain the fixed `%ProgramData%/EricSoft/EricGameLauncher` directory. Pass `--remove-data` to remove it. Portable data and unrelated files in the installation directory are preserved.
- Registered installations hide the application's shortcut menu. Portable copies keep that menu and CLI shortcut management. In installed mode CLI `uninstall` requires exactly one of `--keep-data` or `--remove-data`, forwards it to the native uninstaller with `--quiet`, and refuses a bare command or conflicting choices. It uninstalls directly and exits without confirmation or result pages; reporting that it started does not mean uninstallation has completed. In portable mode use bare `uninstall` for shortcut removal; data options are rejected.
- Item operations share the same data store as the GUI, so changes appear in both.
- Prefer `--id` over `--title` when the ID is known, because titles can collide.
- When stdout or stderr is redirected, both streams are written as UTF-8 without a BOM, so captured output keeps non-ASCII titles intact.
