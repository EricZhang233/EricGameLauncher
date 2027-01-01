using System.Diagnostics;
using System.IO;
using System.Text;
using System.Text.Json;
using System.Text.Json.Serialization;

namespace EricGameLauncher;

public static class CliService
{
    private static bool _jsonMode = false;
    private static bool _jsonWritten;

    public static async Task<int> RunAsync(string[] rawArgs)
    {
        ConfigureRedirectedEncodings();
        _jsonMode = rawArgs.Contains("--json");
        _jsonWritten = false;
        try
        {
            int code = await RunCoreAsync(rawArgs);
            if (_jsonMode && !_jsonWritten) WriteJson(new { success = code == 0, exitCode = code });
            return code;
        }
        finally { JumpListService.FlushPending(); LogService.FlushAndStop(); }
    }

    private static void ConfigureRedirectedEncodings()
    {
        UTF8Encoding utf8 = new(false);
        if (Console.IsOutputRedirected) Console.SetOut(new StreamWriter(Console.OpenStandardOutput(), utf8) { AutoFlush = true });
        if (Console.IsErrorRedirected) Console.SetError(new StreamWriter(Console.OpenStandardError(), utf8) { AutoFlush = true });
    }

    private static async Task<int> RunCoreAsync(string[] rawArgs)
    {
        try
        {
            StartupArgs.Parse();
            DebugPaths.ApplyIfDebug();
            Text.Load(Text.DetectSystemLanguage());

            var args = rawArgs.Skip(1).Where(a => !string.Equals(a, "-debug", StringComparison.OrdinalIgnoreCase)).ToArray();

            if (args.Length == 0)
            {
                WriteHelp();
                return 0;
            }

            var command = args[0].ToLowerInvariant();
            var commandArgs = args.Skip(1).ToArray();

            if (command == "-help" || command == "--help" || command == "-h" || command == "/?" || command == "help")
            {
                WriteHelp();
                return 0;
            }

            if (commandArgs.Contains("--help") || commandArgs.Contains("-h"))
            {
                WriteCommandHelp(command);
                return 0;
            }

            _jsonMode = commandArgs.Contains("--json");

            var definition = Commands.FirstOrDefault(x => x.Name == command);
            if (definition == null) return UnknownCommand(command);
            var parsed = CliArguments.Parse(command, commandArgs, definition.Options);
            if (MigrationService.CheckStartupStorage())
            {
                using var restarted = MigrationService.RestartCurrentProcess(rawArgs.Skip(1));
                _jsonWritten = true;
                await restarted.WaitForExitAsync();
                return restarted.ExitCode;
            }
            ConfigService.Initialize();
            if (ConfigService.RequiresMigration) await MigrationService.RunMigrationAsync();
            Text.Load(ConfigService.Language);
            JumpListService.Initialize();
            ServerConfigManager.LoadReadIds();

            return command switch
            {
                "list" => await CmdList(parsed),
                "launch" => await CmdLaunch(parsed),
                "platform" => await CmdLaunchPlatform(parsed),
                "add" => await CmdAdd(parsed),
                "edit" => await CmdEdit(parsed),
                "remove" => await CmdRemove(parsed),
                "restore" => await CmdRestore(parsed),
                "recycle" => await CmdRecycle(parsed),
                "scan" => await CmdScan(parsed),
                "search" => await CmdSearch(parsed),
                "sort" => await CmdSort(parsed),
                "platforms" => await CmdPlatforms(parsed),
                "settings" => await CmdSettings(parsed),
                "config" => CmdConfig(parsed),
                "update" => await CmdUpdate(parsed),
                "announcements" => await CmdAnnouncements(parsed),
                "install" => await CmdInstall(parsed),
                "uninstall" => await CmdUninstall(parsed),
                "storage" => await CmdStorage(parsed),
                "exit" => CmdExit(),
                "skill" => CmdSkill(),
                "version" => CmdVersion(),
                _ => UnknownCommand(command)
            };
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CliService.RunAsync failed", ex); } catch { }
            return 1;
        }
    }

    private static void WriteLine(string text = "", ConsoleColor? color = null)
    {
        try
        {
            if (_jsonMode) { Console.Error.WriteLine(SensitiveText.Redact(text)); return; }
            if (color.HasValue) Console.ForegroundColor = color.Value;
            Console.WriteLine(text);
            if (color.HasValue) Console.ResetColor();
        }
        catch { }
    }

    private static void Write(string text, ConsoleColor? color = null)
    {
        try
        {
            if (_jsonMode) { Console.Error.Write(SensitiveText.Redact(text)); return; }
            if (color.HasValue) Console.ForegroundColor = color.Value;
            Console.Write(text);
            if (color.HasValue) Console.ResetColor();
        }
        catch { }
    }

    private static void WriteJson(object obj)
    {
        var json = JsonSerializer.Serialize(obj, new JsonSerializerOptions { WriteIndented = true, DefaultIgnoreCondition = JsonIgnoreCondition.WhenWritingNull });
        Console.WriteLine(json);
        _jsonWritten = true;
    }

    private static int WriteHelp(string? error = null)
    {
        if (!string.IsNullOrEmpty(error))
        {
            WriteLine(error, ConsoleColor.Red);
            WriteLine();
        }
        WriteLine(Text.Cli("Help_Title"), ConsoleColor.Cyan);
        WriteLine(string.Format(Text.Cli("Help_VersionLine"), AppVersion.Version));
        WriteLine();
        WriteLine(Text.Cli("Help_Usage"), ConsoleColor.Yellow);
        WriteLine(Text.Cli("Help_Footer"));
        WriteLine(Text.Cli("Help_OptionSyntax"));
        WriteLine();
        WriteLine(Text.Cli("Help_CommandsHeader"));
        foreach (var cmd in Commands)
            WriteLine(Text.Cli(cmd.DescKey));
        WriteLine();
        WriteLine(Text.Cli("Help_GlobalOptionsHeader"));
        WriteLine(Text.Cli("Help_OptionDebug"));
        WriteLine(Text.Cli("Help_OptionHelp"));
        WriteLine(Text.Cli("Help_OptionJson"));
        WriteLine();
        return 0;
    }

    private static int UnknownCommand(string command)
    {
        WriteHelp(string.Format(Text.Cli("ErrUnknownCommand"), command));
        return 1;
    }

    private static int WriteCommandHelp(string command)
    {
        var definition = Commands.FirstOrDefault(item => item.Name == command);
        string? helpText = definition != null && !string.IsNullOrEmpty(definition.HelpKey)
            ? Text.Cli(definition.HelpKey) : null;

        if (helpText != null)
        {
            if (definition?.Name == "scan")
                helpText = helpText.Replace("{platformOptions}", string.Join(Environment.NewLine, PlatformScan.Scanners.Select(plugin =>
                    string.Format(Text.Cli("ScanPlatformOption"), "--" + plugin.Option, plugin.Name))));
            WriteLine(helpText, ConsoleColor.Yellow);
        }
        else
        {
            WriteLine(string.Format(Text.Cli("ErrUnknownCommand"), command), ConsoleColor.Red);
            WriteLine(Text.Cli("Help_UnknownCmd"));
        }
        return 0;
    }

    private static async Task<int> CmdList(Dictionary<string, string> opts)
    {
        try
        {
            bool recycle = opts.ContainsKey("recycle");
            if (recycle)
            {
                var items = ConfigService.LoadRecycleBinItems();
                if (_jsonMode)
                {
                    WriteJson(new { recycleBinItems = items.Select(ItemToJson) });
                }
                else
                {
                    if (items.Count == 0)
                    {
                        WriteLine(Text.Cli("MsgRecycleEmpty"), ConsoleColor.DarkGray);
                        return 0;
                    }
                    WriteLine(string.Format(Text.Cli("MsgRecycleBinHeader"), items.Count), ConsoleColor.Cyan);
                    WriteLine(new string('-', 60));
                    foreach (var item in items)
                    {
                        WriteLine(string.Format(Text.Cli("FmtItemEntry"), item.Id, item.Title ?? Text.Cli("LblUntitled")));
                        WriteLine(string.Format(Text.Cli("FmtItemPath"), item.ExePath ?? Text.Cli("LblNA")));
                        if (!string.IsNullOrEmpty(item.RecycleId))
                            WriteLine(string.Format(Text.Cli("FmtRecycleId"), item.RecycleId));
                        if (item.Status == (int)AppItemStatus.PendingDeletion)
                            WriteLine(string.Format(Text.Cli("LblStatusPending"), string.IsNullOrEmpty(item.TimeRemainingText) ? Text.Cli("LblNA") : item.TimeRemainingText), ConsoleColor.DarkYellow);
                        else
                            WriteLine(Text.Cli("LblStatusRecycled"));
                    }
                }
            }
            else
            {
                var items = ConfigService.LoadItems();
                if (_jsonMode)
                {
                    WriteJson(new { items = items.Select(ItemToJson) });
                }
                else
                {
                    if (items.Count == 0)
                    {
                        WriteLine(Text.Cli("MsgItemsEmpty"), ConsoleColor.DarkGray);
                        return 0;
                    }
                    WriteLine(string.Format(Text.Cli("MsgItemsHeader"), items.Count), ConsoleColor.Cyan);
                    WriteLine(new string('-', 60));
                    foreach (var item in items)
                    {
                        WriteLine(string.Format(Text.Cli("FmtItemEntry"), item.Id, item.Title ?? Text.Cli("LblUntitled")));
                        WriteLine(string.Format(Text.Cli("FmtItemPath"), item.ExePath ?? Text.Cli("LblNA")));
                        if (!string.IsNullOrEmpty(item.PlatformName))
                            WriteLine(string.Format(Text.Cli("FmtItemPlatform"), item.PlatformName));
                        if (item.IsAdmin)
                            WriteLine(Text.Cli("LblAdmin"), ConsoleColor.DarkYellow);
                    }
                }
            }
            return 0;
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrListItemsFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdList failed", ex); } catch { }
            return 1;
        }
    }

    private static async Task<int> CmdLaunch(Dictionary<string, string> opts)
    {
        try
        {
            var id = opts.GetValueOrDefault("id");
            var title = opts.GetValueOrDefault("title");
            var path = opts.GetValueOrDefault("path");
            var admin = opts.ContainsKey("admin");
            var alt = opts.ContainsKey("alt");
            var alongside = opts.ContainsKey("alongside");

            if (!string.IsNullOrEmpty(path))
            {
                WriteLine(string.Format(Text.Cli("MsgLaunching"), path) + (admin ? Text.Cli("FmtAdminSuffix") : ""), ConsoleColor.Green);
                ProcessRunner.Run(path, admin).EnsureSuccess();
                return 0;
            }

            var item = ItemService.FindItem(id, title);
            if (item == null)
            {
                WriteLine(Text.Cli("ErrItemNotFound"), ConsoleColor.Red);
                return 1;
            }

            if (string.IsNullOrEmpty(item.ExePath) && !(alt && !string.IsNullOrEmpty(item.AlternativeLaunchCommand)))
            {
                WriteLine(Text.Cli("ErrNoExePath"), ConsoleColor.Red);
                return 1;
            }

            WriteLine(string.Format(Text.Cli("MsgLaunching"), item.Title), ConsoleColor.Green);
            LaunchService.Launch(item, alt || item.UseAlternativeLaunch, alongside, admin ? true : null).EnsureSuccess();
            if (LaunchService.GetAlongsideTarget(item, alongside).HasValue)
                WriteLine(string.Format(Text.Cli("MsgAlongside"), item.AlongsideCommand), ConsoleColor.Green);

            return 0;
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrLaunchingFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdLaunch failed", ex); } catch { }
            return 1;
        }
    }

    private static async Task<int> CmdAdd(Dictionary<string, string> opts)
    {
        try
        {
            var title = opts.GetValueOrDefault("title");
            var path = opts.GetValueOrDefault("path");
            var admin = opts.ContainsKey("admin");
            var icon = opts.GetValueOrDefault("icon");
            var platform = opts.GetValueOrDefault("platform");
            var mgr = opts.GetValueOrDefault("mgr");
            var alt = opts.GetValueOrDefault("alt");
            var alongside = opts.GetValueOrDefault("alongside");

            if (string.IsNullOrEmpty(title)) { WriteLine(Text.Cli("ErrTitleRequired"), ConsoleColor.Red); return 1; }
            if (string.IsNullOrEmpty(path)) { WriteLine(Text.Cli("ErrPathRequired"), ConsoleColor.Red); return 1; }

            if (ItemService.CheckDuplicate(path))
            {
                WriteLine(Text.Cli("ErrDuplicatePath"), ConsoleColor.Yellow);
                return 1;
            }

            var item = ItemService.CreateItem(title, path, admin, icon, platform, mgr, alt, alongside);
            if (opts.TryGetValue("isplatform", out var platformFlag)) { item.IsPlatform = ParseBool(platformFlag); item.Pin = item.IsPlatform; }
            if (opts.TryGetValue("pin", out var pinFlag)) item.Pin = ParseBool(pinFlag);
            await ItemService.AddItemAsync(item);

            WriteLine(string.Format(Text.Cli("MsgAdded"), item.Id, title), ConsoleColor.Green);
            WriteLine(string.Format(Text.Cli("FmtItemPath"), path));
            if (admin) WriteLine(Text.Cli("LblAdminIndent"));
            return 0;
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrAddItemFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdAdd failed", ex); } catch { }
            return 1;
        }
    }

    private static async Task<int> CmdRemove(Dictionary<string, string> opts)
    {
        try
        {
            var id = opts.GetValueOrDefault("id");
            var title = opts.GetValueOrDefault("title");
            var permanent = opts.ContainsKey("permanent");

            ItemService.RemoveItem(id, title, permanent);
            WriteLine(string.Format(Text.Cli("MsgRemoved"), (permanent ? Text.Cli("MsgPermanentlyDeleted") : Text.Cli("MsgMovedToRecycle")), (title ?? id)), ConsoleColor.Green);
            return 0;
        }
        catch (InvalidOperationException)
        {
            WriteLine(Text.Cli("ErrNotFound"), ConsoleColor.Red);
            return 1;
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrRemoveItemFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdRemove failed", ex); } catch { }
            return 1;
        }
    }

    private static async Task<int> CmdRestore(Dictionary<string, string> opts)
    {
        try
        {
            var id = opts.GetValueOrDefault("id");
            var recycleId = opts.GetValueOrDefault("recycle-id");
            var title = opts.GetValueOrDefault("title");
            var all = opts.ContainsKey("all");

            if (all)
            {
                var (restored, skipped) = ItemService.RestoreAll();
                WriteLine(string.Format(Text.Cli("MsgRestoreAllFmt"), restored, skipped), ConsoleColor.Green);
                return 0;
            }

            string? key = !string.IsNullOrEmpty(recycleId) ? recycleId : id;
            if (string.IsNullOrEmpty(key) && string.IsNullOrEmpty(title))
            {
                WriteLine(Text.Cli("ErrIdRequired"), ConsoleColor.Red);
                return 1;
            }

            if (string.IsNullOrEmpty(recycleId) && !string.IsNullOrEmpty(id) &&
                ConfigService.LoadRecycleBinItems().Count(x => x.Id.Equals(id, StringComparison.OrdinalIgnoreCase)) > 1)
            {
                WriteLine(Text.Cli("ErrRestoreAmbiguousId"), ConsoleColor.Red);
                return 1;
            }

            ItemService.RestoreItem(key, title);
            WriteLine(string.Format(Text.Cli("MsgRestored"), title ?? key), ConsoleColor.Green);
            return 0;
        }
        catch (ItemConflictException ex)
        {
            WriteLine(Text.Cli(ex.Key), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdRestore conflict", ex); } catch { }
            return 1;
        }
        catch (InvalidOperationException)
        {
            WriteLine(Text.Cli("ErrNotInRecycle"), ConsoleColor.Red);
            return 1;
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrRestoreItemFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdRestore failed", ex); } catch { }
            return 1;
        }
    }

    private static async Task<int> CmdRecycle(Dictionary<string, string> opts)
    {
        try
        {
            if (opts.ContainsKey("purge"))
            {
                var recycleItems = ConfigService.LoadRecycleBinItems();
                var count = recycleItems.Count;
                ItemService.EmptyRecycle();
                WriteLine(string.Format(Text.Cli("MsgRecycleEmptied"), count), ConsoleColor.Green);
                return 0;
            }

            if (opts.ContainsKey("mark"))
            {
                var markId = opts.GetValueOrDefault("mark");
                if (string.IsNullOrEmpty(markId) || markId == "true")
                {
                    WriteLine(Text.Cli("ErrMarkIdRequired"), ConsoleColor.Red);
                    return 1;
                }
                if (!ItemService.MarkPendingDeletion(markId))
                {
                    WriteLine(Text.Cli("ErrNotInRecycle"), ConsoleColor.Red);
                    return 1;
                }
                WriteLine(string.Format(Text.Cli("MsgMarkedPending"), markId), ConsoleColor.Green);
                return 0;
            }

            if (opts.ContainsKey("empty"))
            {
                var count = ItemService.MarkAllPendingDeletion();
                WriteLine(string.Format(Text.Cli("MsgMarkedAllPending"), count), ConsoleColor.Green);
                return 0;
            }

            if (opts.ContainsKey("clean"))
            {
                ItemService.AutoCleanExpired();
                WriteLine(Text.Cli("MsgCleanExpired"), ConsoleColor.Green);
                return 0;
            }

            return await CmdList(new Dictionary<string, string>(StringComparer.OrdinalIgnoreCase) { ["recycle"] = "true" });
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdRecycle failed", ex); } catch { }
            return 1;
        }
    }

    private static async Task<int> CmdScan(Dictionary<string, string> opts)
    {
        try
        {
            var requested = PlatformScan.Scanners.Where(plugin => opts.ContainsKey(plugin.Option)).Select(plugin => plugin.Name).ToList();
            bool all = opts.ContainsKey("all") || requested.Count == 0;
            bool import = opts.ContainsKey("import");
            bool classify = opts.ContainsKey("classify");
            bool invalid = opts.ContainsKey("invalid");
            bool deleteInvalid = opts.ContainsKey("delete-invalid");

            var scan = await PlatformScan.RunAsync(all ? null : requested);
            var scanStatus = new { scan.Requested, scan.Completed, scan.Unavailable, scan.Failures, scan.FailureCodes };
            if (!_jsonMode)
                foreach (var failure in scan.Failures)
                    WriteLine(failure.Value, ConsoleColor.Yellow);
            var scannedGames = scan.Games;

            if (classify || invalid || deleteInvalid)
            {
                var allItems = ConfigService.LoadItems();
                var (newGames, existingGames) = ScanService.Classify(scannedGames, allItems);
                var (invalidGames, unverifiedGames) = ScanService.ValidateGames(allItems, scan);

                if (deleteInvalid)
                {
                    var count = (await ScanService.DeleteInvalidGamesAsync(invalidGames, CancellationToken.None)).Changed;
                    if (_jsonMode) WriteJson(new { scanStatus, removed = count });
                    else WriteLine(string.Format(Text.Cli("MsgRemovedInvalid"), count), ConsoleColor.Green);
                    return 0;
                }

                if (_jsonMode)
                {
                    WriteJson(new
                    {
                        scanStatus,
                        newGames = newGames.Select(g => new { g.Title, g.ExePath, g.PlatformBadge }),
                        imported = import ? ItemService.ImportGames(newGames) : 0,
                        existingGames = existingGames.Select(g => new { g.Title, g.ExePath, g.PlatformBadge }),
                        unverifiedGames = unverifiedGames.Select(g => new { g.Title, g.ExePath, g.PlatformBadge, g.ItemId }),
                        invalidGames = invalid || classify
                            ? invalidGames.Select(g => new { g.Title, g.ExePath, g.PlatformBadge, g.ItemId })
                            : null
                    });
                    return 0;
                }

                if (invalid)
                {
                    if (invalidGames.Count == 0)
                    {
                        WriteLine(Text.Cli("MsgNoInvalid"), ConsoleColor.DarkGray);
                        return 0;
                    }
                    WriteLine(string.Format(Text.Cli("MsgInvalidGamesHeader"), invalidGames.Count), ConsoleColor.Red);
                    WriteLine(new string('-', 60));
                    foreach (var game in invalidGames)
                    {
                        WriteLine(string.Format(Text.Cli("FmtScanGameEntry"), game.PlatformBadge, game.Title));
                        WriteLine(string.Format(Text.Cli("FmtScanGamePath"), game.ExePath));
                        WriteLine(string.Format(Text.Cli("FmtScanGameItemId"), game.ItemId));
                    }
                    return 0;
                }

                WriteLine();
                WriteLine(Text.Cli("MsgScanResults"), ConsoleColor.Cyan);
                WriteLine(new string('-', 60));
                WriteLine(string.Format(Text.Cli("MsgNewGames"), newGames.Count), ConsoleColor.Green);
                WriteLine(string.Format(Text.Cli("MsgExistingGames"), existingGames.Count), ConsoleColor.DarkGray);
                WriteLine(string.Format(Text.Cli("MsgInvalidGames"), invalidGames.Count), ConsoleColor.Red);

                if (newGames.Count > 0)
                {
                    WriteLine();
                    WriteLine(Text.Cli("MsgNewGamesHeader"), ConsoleColor.Green);
                    foreach (var game in newGames)
                        WriteLine(string.Format(Text.Cli("FmtScanGameEntry"), game.PlatformBadge, game.Title));
                }

                if (unverifiedGames.Count > 0)
                {
                    WriteLine();
                    WriteLine(string.Format(Text.Cli("MsgUnverifiedGames"), unverifiedGames.Count), ConsoleColor.Yellow);
                    foreach (var game in unverifiedGames)
                        WriteLine(string.Format(Text.Cli("FmtScanGameEntry"), game.PlatformBadge, game.Title));
                }

                if (invalidGames.Count > 0)
                {
                    WriteLine();
                    WriteLine(Text.Cli("MsgInvalidGamesHeader"), ConsoleColor.Red);
                    foreach (var game in invalidGames)
                        WriteLine(string.Format(Text.Cli("FmtScanInvalidGameEntry"), game.PlatformBadge, game.Title, game.ItemId));
                }

                WriteLine();
                WriteLine(Text.Cli("MsgScanHint"));

                if (import && newGames.Count > 0)
                {
                    var addedCount = ItemService.ImportGames(newGames);
                    WriteLine(string.Format(Text.Cli("MsgImported"), addedCount), ConsoleColor.Green);
                }

                return 0;
            }

            if (_jsonMode)
            {
                int imported = import ? ItemService.ImportGames(scannedGames) : 0;
                WriteJson(new { scanStatus, imported, scannedGames = scannedGames.Select(g => new { g.Title, g.ExePath, g.PlatformBadge }) });
                return 0;
            }

            if (scannedGames.Count == 0)
            {
                WriteLine(Text.Cli("MsgNoGames"), ConsoleColor.DarkGray);
                return 0;
            }

            WriteLine();
            WriteLine(string.Format(Text.Cli("MsgFoundGames"), scannedGames.Count), ConsoleColor.Green);
            WriteLine(new string('-', 60));
            foreach (var game in scannedGames)
            {
                WriteLine(string.Format(Text.Cli("FmtScanGameEntry"), game.PlatformBadge, game.Title));
                WriteLine(string.Format(Text.Cli("FmtScanGamePath"), game.ExePath));
            }

            if (import)
            {
                WriteLine();
                WriteLine(Text.Cli("MsgImporting"), ConsoleColor.Cyan);
                var addedCount = ItemService.ImportGames(scannedGames);
                if (addedCount > 0)
                    WriteLine(string.Format(Text.Cli("MsgImported"), addedCount), ConsoleColor.Green);
                else
                    WriteLine(Text.Cli("MsgNoNewGames"), ConsoleColor.DarkGray);
            }

            return 0;
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrScanningFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdScan failed", ex); } catch { }
            return 1;
        }
    }

    private static async Task<int> CmdSearch(Dictionary<string, string> opts)
    {
        try
        {
            var query = opts.GetValueOrDefault("_positional") ?? "";
            if (string.IsNullOrWhiteSpace(query))
            {
                WriteLine(Text.Cli("MsgSearchUsage"), ConsoleColor.Yellow);
                return 1;
            }

            var items = ConfigService.LoadItems();
            var results = ItemService.Search(items, query);

            if (_jsonMode)
            {
                WriteJson(new { query, results = results.Select(ItemToJson) });
                return 0;
            }

            if (results.Count == 0)
            {
                WriteLine(string.Format(Text.Cli("MsgNoSearchResults"), query), ConsoleColor.DarkGray);
                return 0;
            }

            WriteLine(string.Format(Text.Cli("MsgSearchResults"), query, results.Count), ConsoleColor.Cyan);
            WriteLine(new string('-', 60));
            foreach (var item in results)
            {
                WriteLine(string.Format(Text.Cli("FmtItemEntry"), item.Id, item.Title ?? Text.Cli("LblUntitled")));
                WriteLine(string.Format(Text.Cli("FmtItemPath"), item.ExePath ?? Text.Cli("LblNA")));
                if (!string.IsNullOrEmpty(item.PlatformName))
                    WriteLine(string.Format(Text.Cli("FmtItemPlatform"), item.PlatformName));
            }
            return 0;
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrSearchingFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdSearch failed", ex); } catch { }
            return 1;
        }
    }

    private static async Task<int> CmdPlatforms(Dictionary<string, string> opts)
    {
        if (opts.TryGetValue("set", out var assignment)) PlatformService.Set(assignment);
        if (opts.TryGetValue("reset", out var reset)) PlatformService.Reset(reset);
        var statuses = await Task.WhenAll(PlatformPlugins.All.Select(plugin =>
            PlatformService.StatusAsync(plugin, opts.ContainsKey("probe"), CancellationToken.None)));
        if (_jsonMode) WriteJson(statuses);
        else foreach (var status in statuses)
        {
            WriteLine(string.Format(Text.Cli("PlatformStatus"), status.Name, status.Option, status.Enabled,
                status.TimeoutSeconds, status.Availability, status.Capabilities));
            foreach (var field in status.Schema)
                WriteLine($"  {status.Option}.{field.Key}={status.Options[field.Key]}  [{field.Type}] {field.Label.Localized}");
            foreach (var library in status.Libraries) WriteLine("  " + library);
            if (status.Error != null) WriteLine(status.Error, ConsoleColor.Red);
        }
        return 0;
    }

    private static async Task<int> CmdSettings(Dictionary<string, string> opts)
    {
        try
        {
            bool list = opts.ContainsKey("list");
            var get = opts.GetValueOrDefault("get");
            var set = opts.GetValueOrDefault("set");

            if (list || (!list && string.IsNullOrEmpty(get) && string.IsNullOrEmpty(set)))
            {
                var settingsObj = new
                {
                    launchMode = ConfigService.LaunchMode,
                    lang = ConfigService.Language,
                    closeAfterLaunch = ConfigService.CloseAfterLaunch,
                    quickStart = ConfigService.QuickStart,
                    quickStartRegistered = QuickStartService.IsAutoStartRegistered(),
                    quickStartCommand = QuickStartService.GetRegisteredCommand() ?? "",
                    quickStartHostRunning = ServiceHost.IsHostRunning(),
                    iconSize = ConfigService.IconSize,
                    updateChannel = ConfigService.UpdateChannel,
                    githubToken = string.IsNullOrEmpty(ConfigService.GitHubToken) ? Text.Cli("LblNotSet") : Text.Cli("LblConfigured"),
                    appIconPath = ConfigService.AppIconPath,
                    appTitle = ConfigService.AppTitle,
                    storageMode = ConfigService.IsSystemMode ? "system" : "portable",
                    dataPath = ConfigService.CurrentDataPath,
                    cachePath = ConfigService.SystemCachePath,
                    window = new
                    {
                        x = ConfigService.GetWindowBounds().X,
                        y = ConfigService.GetWindowBounds().Y,
                        width = ConfigService.GetWindowBounds().Width,
                        height = ConfigService.GetWindowBounds().Height
                    }
                };

                if (_jsonMode)
                {
                    WriteJson(settingsObj);
                }
                else
                {
                    WriteLine(Text.Cli("LblSettings"), ConsoleColor.Cyan);
                    WriteLine(new string('-', 40));
                    WriteLine(string.Format(Text.Cli("FmtSettingsLine"), "launchMode", ConfigService.LaunchMode));
                    WriteLine(string.Format(Text.Cli("FmtSettingsLine"), "closeAfterLaunch", ConfigService.CloseAfterLaunch));
                    WriteLine(string.Format(Text.Cli("FmtSettingsLine"), "quickStart", ConfigService.QuickStart));
                    WriteLine(string.Format(Text.Cli("FmtSettingsLine"), "quickStartRegistered", QuickStartService.IsAutoStartRegistered()));
                    WriteLine(string.Format(Text.Cli("FmtSettingsLine"), "quickStartHostRunning", ServiceHost.IsHostRunning()));
                    WriteLine(string.Format(Text.Cli("FmtSettingsLine"), "iconSize", ConfigService.IconSize));
                    WriteLine(string.Format(Text.Cli("FmtSettingsLine"), "updateChannel", ConfigService.UpdateChannel));
                    WriteLine(string.Format(Text.Cli("FmtSettingsLine"), "githubToken", (string.IsNullOrEmpty(ConfigService.GitHubToken) ? Text.Cli("LblNotSet") : Text.Cli("LblConfigured"))));
                    WriteLine(string.Format(Text.Cli("FmtSettingsLine"), "appIconPath", ConfigService.AppIconPath));
                    WriteLine(string.Format(Text.Cli("FmtSettingsLine"), "appTitle", ConfigService.AppTitle));
                    WriteLine(string.Format(Text.Cli("FmtSettingsLine"), "storageMode", (ConfigService.IsSystemMode ? "system" : "portable")));
                    WriteLine(string.Format(Text.Cli("FmtSettingsLine"), "dataPath", ConfigService.CurrentDataPath));
                    WriteLine(string.Format(Text.Cli("FmtSettingsLine"), "cachePath", ConfigService.SystemCachePath));
                    var wb = ConfigService.GetWindowBounds();
                    WriteLine(string.Format(Text.Cli("FmtSettingsLine"), "windowX", wb.X));
                    WriteLine(string.Format(Text.Cli("FmtSettingsLine"), "windowY", wb.Y));
                    WriteLine(string.Format(Text.Cli("FmtSettingsLine"), "windowWidth", wb.Width));
                    WriteLine(string.Format(Text.Cli("FmtSettingsLine"), "windowHeight", wb.Height));
                }
                return 0;
            }

            if (!string.IsNullOrEmpty(set))
            {
                var parts = set.Split('=', 2);
                if (parts.Length != 2)
                {
                    WriteLine(Text.Cli("ErrInvalidFormat"), ConsoleColor.Red);
                    return 1;
                }
                var key = parts[0].Trim();
                var value = parts[1].Trim();

                if (key.Equals("storagemode", StringComparison.OrdinalIgnoreCase))
                {
                    if (value != "system" && value != "portable")
                    {
                        WriteLine(Text.Cli("ErrStorageSwitch"), ConsoleColor.Red);
                        return 1;
                    }
                    await ConfigService.SwitchStorageModeAsync(value == "system");
                }
                else
                {
                    var errKey = ConfigService.SetSetting(key, value);
                    if (errKey != null)
                    {
                        if (errKey == "ErrUnknownSetting")
                            WriteLine(string.Format(Text.Cli(errKey), key), ConsoleColor.Red);
                        else
                            WriteLine(Text.Cli(errKey), ConsoleColor.Red);
                        return 1;
                    }
                }

                WriteLine(string.Format(Text.Cli("MsgSetSetting"), key, SensitiveText.SettingValue(key, value)), ConsoleColor.Green);
                try { LogService.Write("CLI", $"Set setting {key}={SensitiveText.SettingValue(key, value)}"); } catch { }
                return 0;
            }

            if (!string.IsNullOrEmpty(get))
            {
                var key = get.ToLowerInvariant();
                string? result = key switch
                {
                    "launchmode" => ConfigService.LaunchMode,
                    "lang" => ConfigService.Language,
                    "closeafterlaunch" => ConfigService.CloseAfterLaunch.ToString(),
                    "quickstart" => ConfigService.QuickStart.ToString(),
                    "iconsize" => ConfigService.IconSize.ToString(),
                    "updatechannel" => ConfigService.UpdateChannel,
                    "githubtoken" => string.IsNullOrEmpty(ConfigService.GitHubToken) ? Text.Cli("LblNotSet") : Text.Cli("LblConfigured"),
                    "appiconpath" => ConfigService.AppIconPath,
                    "apptitle" => ConfigService.AppTitle,
                    "storagemode" => ConfigService.IsSystemMode ? "system" : "portable",
                    "datapath" => ConfigService.CurrentDataPath,
                    "cachepath" => ConfigService.SystemCachePath,
                    "windowx" => ConfigService.GetWindowBounds().X.ToString(),
                    "windowy" => ConfigService.GetWindowBounds().Y.ToString(),
                    "windowwidth" => ConfigService.GetWindowBounds().Width.ToString(),
                    "windowheight" => ConfigService.GetWindowBounds().Height.ToString(),
                    _ => null
                };

                if (result == null)
                {
                    WriteLine(string.Format(Text.Cli("ErrUnknownSetting"), key), ConsoleColor.Red);
                    return 1;
                }

                if (_jsonMode) WriteJson(new { key, value = result });
                else WriteLine(result);
                return 0;
            }

            return 0;
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdSettings failed", ex); } catch { }
            return 1;
        }
    }

    private static async Task<int> CmdUpdate(Dictionary<string, string> opts)
    {
        try
        {
            UpdateService.InvalidateCache();
            var channel = opts.GetValueOrDefault("channel") ?? "stable";
            if (channel != "stable" && channel != "latest")
            {
                WriteLine(Text.Cli("ErrChannel"), ConsoleColor.Red);
                return 1;
            }

            if (opts.ContainsKey("install"))
                return await CmdUpdateInstall(channel);

            if (opts.ContainsKey("repair"))
                return await CmdUpdateRepair(channel);

            if (opts.ContainsKey("history"))
                return await CmdUpdateHistory();

            WriteLine(string.Format(Text.Cli("MsgCheckingUpdate"), channel), ConsoleColor.Cyan);

            var release = await UpdateService.CheckForUpdateAsync(channel);

            if (_jsonMode)
            {
                WriteJson(new
                {
                    currentVersion = AppVersion.Version,
                    channel,
                    hasUpdate = release != null,
                    latestReleaseUrl = UpdateService.LatestReleaseUrl,
                    release = release == null ? null : new
                    {
                        release.tag_name,
                        release.name,
                        release.prerelease,
                        release.html_url,
                        release.body
                    }
                });
                return 0;
            }

            if (release == null)
            {
                WriteLine(string.Format(Text.Cli("MsgNoUpdates"), AppVersion.Version), ConsoleColor.Green);
            }
            else
            {
                WriteLine(Text.Cli("MsgUpdateAvailable"), ConsoleColor.Green);
                WriteLine(string.Format(Text.Cli("LblUpdateCurrent"), AppVersion.Version));
                WriteLine(string.Format(Text.Cli("LblUpdateLatest"), release.tag_name, release.name));
                WriteLine(string.Format(Text.Cli("LblUpdateUrl"), release.html_url));
                WriteLine(string.Format(Text.Cli("LblReleaseNotesUrl"), UpdateService.LatestReleaseUrl));
                if (release.prerelease)
                    WriteLine(Text.Cli("LblUpdatePrerelease"), ConsoleColor.DarkYellow);
                if (!string.IsNullOrEmpty(release.body))
                {
                    WriteLine();
                    WriteLine(Text.Cli("LblReleaseNotes"));
                    WriteLine(new string('-', 40));
                    WriteLine(release.body);
                }
            }

            return 0;
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrUpdateFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdUpdate failed", ex); } catch { }
            return 1;
        }
    }

    private static async Task<int> CmdUpdateHistory()
    {
        var entries = await UpdateService.GetReleaseHistoryAsync();
        if (entries == null)
        {
            WriteLine(Text.Cli("ErrHistoryFetch"), ConsoleColor.Red);
            return 1;
        }

        if (_jsonMode)
        {
            WriteJson(new
            {
                currentVersion = AppVersion.Version,
                history = entries.Select(entry => new
                {
                    tag = entry.TagName,
                    name = entry.Name,
                    date = entry.PublishedAt?.ToLocalTime().ToString("yyyy-MM-dd"),
                    body = entry.Body
                })
            });
            return 0;
        }

        WriteLine(Text.Cli("LblHistoryHeader"), ConsoleColor.Cyan);
        foreach (var entry in entries)
        {
            WriteLine();
            string title = string.IsNullOrEmpty(entry.Name) ? entry.TagName : $"{entry.TagName} ({entry.Name})";
            WriteLine(title, ConsoleColor.Green);
            if (entry.PublishedAt != null)
                WriteLine(string.Format(Text.Cli("LblHistoryDate"), entry.PublishedAt.Value.ToLocalTime().ToString("yyyy-MM-dd")));
            WriteLine(new string('-', 40));
            if (!string.IsNullOrEmpty(entry.Body)) WriteLine(entry.Body);
        }
        return 0;
    }

    private static async Task<int> CmdUpdateInstall(string channel)
    {
        WriteLine(string.Format(Text.Cli("MsgCheckingUpdate"), channel), ConsoleColor.Cyan);
        var release = await UpdateService.CheckForUpdateAsync(channel);
        if (release == null)
        {
            WriteLine(string.Format(Text.Cli("MsgNoUpdates"), AppVersion.Version), ConsoleColor.Green);
            return 0;
        }

        var asset = UpdateService.SelectUpdateAsset(release);
        if (asset == null || string.IsNullOrEmpty(asset.browser_download_url))
        {
            WriteLine(Text.Cli("ErrNoDownloadUrl"), ConsoleColor.Red);
            return 1;
        }

        WriteLine(string.Format(Text.Cli("MsgUpgradeStart"), release.tag_name), ConsoleColor.Green);
        await StartUpdaterWithProgressAsync(asset);
        WriteLine(Text.Cli("MsgUpgradeReady"), ConsoleColor.Green);
        return 0;
    }

    private static async Task<int> CmdUpdateRepair(string channel)
    {
        WriteLine(string.Format(Text.Cli("MsgCheckingUpdate"), channel), ConsoleColor.Cyan);
        var release = await UpdateService.GetReleaseAsync(channel);
        if (release == null)
        {
            WriteLine(Text.Cli("ErrNoRelease"), ConsoleColor.Red);
            return 1;
        }

        var asset = UpdateService.SelectUpdateAsset(release);
        if (asset == null || string.IsNullOrEmpty(asset.browser_download_url))
        {
            WriteLine(Text.Cli("ErrNoDownloadUrl"), ConsoleColor.Red);
            return 1;
        }

        WriteLine(string.Format(Text.Cli("MsgRepairStart"), release.tag_name), ConsoleColor.Green);
        await StartUpdaterWithProgressAsync(asset);
        WriteLine(Text.Cli("MsgUpgradeReady"), ConsoleColor.Green);
        return 0;
    }

    private static async Task StartUpdaterWithProgressAsync(UpdateService.Asset asset)
    {
        await UpdateService.StartUpdaterAndWaitAsync(asset, msg =>
        {
            if (msg.StartsWith("DOWNLOAD "))
            {
                var pct = msg.Split(' ')[1];
                WriteLine(string.Format(Text.Cli("MsgUpgradeProgress"), pct));
            }
        });
    }

    private static int CmdVersion()
    {
        if (_jsonMode) { WriteJson(new { version = AppVersion.Version }); return 0; }
        WriteLine(string.Format(Text.Cli("MsgVersion"), AppVersion.Version), ConsoleColor.Cyan);
        WriteLine(Text.Cli("MsgCliMode"));
        try { LogService.Write("CLI", $"Version displayed: {AppVersion.Version}"); } catch { }
        return 0;
    }

    private static int CmdSkill()
    {
        try
        {
            using var stream = typeof(CliService).Assembly.GetManifestResourceStream("EricGameLauncher.CliSkill.md");
            if (stream == null)
            {
                WriteLine(Text.Cli("ErrSkillMissing"), ConsoleColor.Red);
                return 1;
            }
            using var reader = new StreamReader(stream);
            WriteLine(reader.ReadToEnd().Replace("{platformOptions}", string.Join(" | ", PlatformScan.Scanners.Select(plugin => "--" + plugin.Option))));
            try { LogService.Write("CLI", "Skill guide printed"); } catch { }
            return 0;
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdSkill failed", ex); } catch { }
            return 1;
        }
    }

    private static async Task<int> CmdEdit(Dictionary<string, string> opts)
    {
        try
        {
            var id = opts.GetValueOrDefault("id");
            if (string.IsNullOrEmpty(id)) { WriteLine(Text.Cli("ErrIdRequired"), ConsoleColor.Red); return 1; }

            var items = ConfigService.LoadItems();
            var item = ItemService.FindItem(id, null, items);
            if (item == null) { WriteLine(Text.Cli("ErrNotFound"), ConsoleColor.Red); return 1; }

            bool modified = false;
            await ItemService.EditItemAsync(item, i =>
            {
                if (opts.TryGetValue("title", out var v)) { i.Title = v; modified = true; }
                if (opts.TryGetValue("path", out v)) { i.ExePath = v; modified = true; }
                if (opts.TryGetValue("admin", out v)) { i.IsAdmin = ParseBool(v); modified = true; }
                if (opts.TryGetValue("icon", out v)) { i.IconPath = v; modified = true; }
                if (opts.TryGetValue("platform", out v)) { i.Platform = v; modified = true; }
                if (opts.TryGetValue("isplatform", out v)) { bool next = ParseBool(v); if (next && !i.IsPlatform) i.Pin = true; i.IsPlatform = next; modified = true; }
                if (opts.TryGetValue("pin", out v)) { i.Pin = ParseBool(v); modified = true; }
                if (opts.TryGetValue("mgr", out v)) { i.MgrPath = v; modified = true; }
                if (opts.TryGetValue("mgr-admin", out v)) { i.IsMgrAdmin = ParseBool(v); modified = true; }
                if (opts.TryGetValue("alt", out v)) { i.AlternativeLaunchCommand = v; modified = true; }
                if (opts.TryGetValue("alt-admin", out v)) { i.IsAltAdmin = ParseBool(v); modified = true; }
                if (opts.TryGetValue("alt-enable", out v)) { i.UseAlternativeLaunch = ParseBool(v); modified = true; }
                if (opts.TryGetValue("alongside", out v)) { i.AlongsideCommand = v; modified = true; }
                if (opts.TryGetValue("alongside-admin", out v)) { i.IsAlongsideAdmin = ParseBool(v); modified = true; }
                if (opts.TryGetValue("alongside-enable", out v)) { i.RunAlongside = ParseBool(v); modified = true; }
                if (opts.TryGetValue("custom-add", out v))
                {
                    var parts = v.Split('|');
                    if (parts.Length >= 2)
                    {
                        i.CustomMenuItems ??= new List<CustomMenuItem>();
                        var cm = new CustomMenuItem { Title = parts[0], Command = parts[1] };
                        if (parts.Length >= 3) cm.IsAdmin = ParseBool(parts[2]);
                        i.CustomMenuItems.Add(cm);
                        modified = true;
                    }
                }
                if (opts.ContainsKey("custom-clear")) { i.CustomMenuItems?.Clear(); modified = true; }
                if (opts.TryGetValue("custom-remove", out v) && int.TryParse(v, out var idx))
                {
                    if (i.CustomMenuItems != null && idx >= 0 && idx < i.CustomMenuItems.Count)
                    { i.CustomMenuItems.RemoveAt(idx); modified = true; }
                }
            });

            if (!modified) { WriteLine(Text.Cli("ErrNoChanges"), ConsoleColor.Yellow); return 1; }

            WriteLine(string.Format(Text.Cli("MsgUpdated"), item.Id, item.Title), ConsoleColor.Green);
            return 0;
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrEditItemFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdEdit failed", ex); } catch { }
            return 1;
        }
    }

    private static async Task<int> CmdSort(Dictionary<string, string> opts)
    {
        try
        {
            var items = ConfigService.LoadItems();

            if (opts.ContainsKey("list"))
            {
                if (_jsonMode)
                {
                    WriteJson(new { items = items.Select((item, idx) => new { index = idx, item.Id, item.Title, item.SortOrder }) });
                }
                else
                {
                    WriteLine(string.Format(Text.Cli("MsgSortList"), items.Count), ConsoleColor.Cyan);
                    WriteLine(new string('-', 60));
                    for (int idx = 0; idx < items.Count; idx++)
                        WriteLine(string.Format(Text.Cli("FmtSortListItem"), idx, items[idx].Title ?? Text.Cli("LblUntitled"), items[idx].Id, items[idx].SortOrder));
                }
                return 0;
            }

            var id = opts.GetValueOrDefault("id");
            if (string.IsNullOrEmpty(id)) { WriteLine(Text.Cli("ErrIdRequiredSort"), ConsoleColor.Red); return 1; }

            var item = items.FirstOrDefault(i => string.Equals(i.Id, id, StringComparison.OrdinalIgnoreCase));
            if (item == null) { WriteLine(Text.Cli("ErrNotFound"), ConsoleColor.Red); return 1; }

            if (opts.ContainsKey("move-up"))
            {
                var newIdx = ItemService.MoveUp(items, id);
                if (newIdx < 0) { WriteLine(Text.Cli("ErrAtTop"), ConsoleColor.Yellow); return 0; }
                WriteLine(string.Format(Text.Cli("MsgMovedUp"), item.Title, newIdx), ConsoleColor.Green);
            }
            else if (opts.ContainsKey("move-down"))
            {
                var newIdx = ItemService.MoveDown(items, id);
                if (newIdx < 0) { WriteLine(Text.Cli("ErrAtBottom"), ConsoleColor.Yellow); return 0; }
                WriteLine(string.Format(Text.Cli("MsgMovedDown"), item.Title, newIdx), ConsoleColor.Green);
            }
            else if (opts.TryGetValue("swap-with", out var swapId))
            {
                if (!ItemService.Swap(items, id, swapId)) { WriteLine(Text.Cli("ErrSwapNotFound"), ConsoleColor.Red); return 1; }
                var other = items.First(i => string.Equals(i.Id, swapId, StringComparison.OrdinalIgnoreCase));
                WriteLine(string.Format(Text.Cli("MsgSwapped"), item.Title, other.Title), ConsoleColor.Green);
            }
            else
            {
                WriteLine(Text.Cli("ErrSpecifyMove"), ConsoleColor.Yellow);
                return 1;
            }

            ItemService.SaveOrder(items);
            return 0;
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrSortingFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdSort failed", ex); } catch { }
            return 1;
        }
    }

    private static async Task<int> CmdAnnouncements(Dictionary<string, string> opts)
    {
        try
        {
            if (!ServerConfigManager.LoadReadIds()) throw new DataFileException(ServerConfigManager.ReadIdsPath);
            await ServerConfigManager.FetchConfigAsync();
            var readId = opts.GetValueOrDefault("read");

            if (!string.IsNullOrEmpty(readId))
            {
                ServerConfigManager.MarkAsRead(readId);
                WriteLine(string.Format(Text.Cli("ErrMarkedReadFmt"), readId), ConsoleColor.Green);
                try { LogService.Write("CLI", $"Marked announcement read id={readId}"); } catch { }
                return 0;
            }

            var announcements = ServerConfigManager.GetActiveAnnouncements();

            if (_jsonMode)
            {
                WriteJson(new
                {
                    announcements = announcements.Select(a => new
                    {
                        a.Id,
                        title = a.GetDisplayTitle(),
                        body = a.GetDisplayBody(),
                        a.Position,
                        a.Time,
                        isRead = ServerConfigManager.IsRead(a.Id)
                    })
                });
                return 0;
            }

            if (announcements.Count == 0)
            {
                WriteLine(Text.Cli("MsgNoAnnouncements"), ConsoleColor.DarkGray);
                return 0;
            }

            WriteLine(string.Format(Text.Cli("MsgAnnouncementsHeader"), announcements.Count), ConsoleColor.Cyan);
            WriteLine(new string('-', 60));
            foreach (var a in announcements)
            {
                var readMark = ServerConfigManager.IsRead(a.Id) ? Text.Cli("LblReadMark") : Text.Cli("LblNewMark");
                var color = ServerConfigManager.IsRead(a.Id) ? (ConsoleColor?)null : ConsoleColor.Green;
                WriteLine(string.Format(Text.Cli("FmtAnnouncementEntry"), readMark, a.Id, a.GetDisplayTitle()), color);
                WriteLine(string.Format(Text.Cli("FmtAnnouncementBody"), a.GetDisplayBody()));
                WriteLine();
            }
            return 0;
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdAnnouncements failed", ex); } catch { }
            return 1;
        }
    }

    private static async Task<int> CmdInstall(Dictionary<string, string> opts)
    {
        try
        {
            AppInstallService.Install();
            WriteLine(Text.Cli("MsgShortcutsCreated"), ConsoleColor.Green);
            return 0;
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrInstallFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdInstall failed", ex); } catch { }
            return 1;
        }
    }

    private static int CmdExit()
    {
        try
        {
            if (!ServiceHost.IsHostRunning())
            {
                WriteLine(Text.Cli("LblHostNotRunning"));
                return 0;
            }

            if (!ServiceHost.NotifyExit())
            {
                WriteLine(Text.Cli("ErrExitFailed"), ConsoleColor.Red);
                return 1;
            }

            WriteLine(Text.Cli("LblExitSent"), ConsoleColor.Green);
            return 0;
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdExit failed", ex); } catch { }
            return 1;
        }
    }

    private static async Task<int> CmdUninstall(Dictionary<string, string> opts)
    {
        try
        {
            bool keep = opts.ContainsKey("keep-data"), remove = opts.ContainsKey("remove-data");
            if (keep && remove) throw new ArgumentException(Text.Cli("ErrUninstallDataChoice"));
            bool? keepData = keep ? true : remove ? false : null;
            if (AppInstallService.TryStartUninstaller(keepData))
            {
                WriteLine(Text.Cli("MsgUninstallerStarted"), ConsoleColor.Green);
                return 0;
            }
            if (keepData.HasValue) throw new InvalidOperationException(Text.Cli("ErrUninstallPortableDataChoice"));
            AppInstallService.Uninstall();
            WriteLine(Text.Cli("MsgShortcutsRemoved"), ConsoleColor.Green);
            return 0;
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrUninstallFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdUninstall failed", ex); } catch { }
            return 1;
        }
    }

    private static async Task<int> CmdLaunchPlatform(Dictionary<string, string> opts)
    {
        try
        {
            var id = opts.GetValueOrDefault("id");
            var title = opts.GetValueOrDefault("title");

            var item = ItemService.FindItem(id, title);
            if (item == null) { WriteLine(Text.Cli("ErrNotFound"), ConsoleColor.Red); return 1; }

            var mgr = LaunchService.GetManagerTarget(item);
            if (!mgr.HasValue) { WriteLine(Text.Cli("ErrNoManager"), ConsoleColor.Yellow); return 1; }

            WriteLine(string.Format(Text.Cli("MsgLaunchingMgr"), mgr.Value.path), ConsoleColor.Green);
            LaunchService.LaunchManager(item).EnsureSuccess();
            return 0;
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdLaunchPlatform failed", ex); } catch { }
            return 1;
        }
    }

    private static async Task<int> CmdStorage(Dictionary<string, string> opts)
    {
        try
        {
            if (opts.TryGetValue("switch", out var mode))
            {
                if (mode != "system" && mode != "portable")
                {
                    WriteLine(Text.Cli("ErrStorageMode"), ConsoleColor.Red);
                    return 1;
                }
                bool useSystem = mode == "system";
                if (useSystem == ConfigService.IsSystemMode)
                {
                    WriteLine(string.Format(Text.Cli("MsgAlreadyMode"), mode), ConsoleColor.Yellow);
                    return 0;
                }
                await ConfigService.SwitchStorageModeAsync(useSystem);
                WriteLine(string.Format(Text.Cli("MsgSwitchedTo"), mode), ConsoleColor.Green);
                WriteLine(string.Format(Text.Cli("MsgStorageDataPath"), ConfigService.CurrentDataPath));
                try { LogService.Write("CLI", $"Storage switched to {mode}"); } catch { }
            }
            else
            {
                var currentMode = ConfigService.IsSystemMode ? "system" : "portable";
                if (_jsonMode)
                {
                    WriteJson(new { storageMode = currentMode, dataPath = ConfigService.CurrentDataPath, cachePath = ConfigService.SystemCachePath });
                }
                else
                {
                    WriteLine(string.Format(Text.Cli("MsgStorageStatus"), currentMode), ConsoleColor.Cyan);
                    WriteLine(string.Format(Text.Cli("MsgStorageDataPath"), ConfigService.CurrentDataPath));
                    WriteLine(string.Format(Text.Cli("MsgStorageCachePath"), ConfigService.SystemCachePath));
                }
            }
            return 0;
        }
        catch (Exception ex)
        {
            WriteLine(string.Format(Text.Cli("ErrFmt"), ex.Message), ConsoleColor.Red);
            try { LogService.Write("CLI", "CmdStorage failed", ex); } catch { }
            return 1;
        }
    }

    private static int CmdConfig(Dictionary<string, string> opts)
    {
        string path = Path.GetFullPath(opts["path"]);
        if (opts.ContainsKey("export"))
        {
            int missingIcons = ConfigurationArchive.Export(path);
            if (_jsonMode) WriteJson(new { success = true, operation = "export", path, missingIcons });
            else
            {
                WriteLine(Text.T("ConfigArchive_Exported"), ConsoleColor.Green);
                if (missingIcons > 0) WriteLine(string.Format(Text.T("ConfigArchive_MissingIcons"), missingIcons), ConsoleColor.Yellow);
            }
            return 0;
        }
        var legacy = opts.ContainsKey("import-legacy") ? LegacyProgramImport.Open(path) : null;
        var archive = legacy?.Archive ?? ConfigurationArchive.Read(path);
        var sections = (opts.ContainsKey("settings") ? ConfigurationSections.Settings : 0)
            | (opts.ContainsKey("items") ? ConfigurationSections.Items : 0);
        if (sections == 0) sections = ConfigurationSections.Settings | ConfigurationSections.Items;
        if (legacy != null) sections = legacy.Sections;
        var plan = ConfigurationArchive.Preview(sections);
        if (opts.ContainsKey("preview"))
        {
            if (_jsonMode) WriteJson(new { success = true, preview = true, path, information = archive.Information,
                sections = sections.ToString(), hasConflicts = plan.HasConflicts, missingIcons = archive.MissingIcons,
                legacySource = legacy?.DataDirectory, recycleDirectory = legacy?.ProgramDirectory });
            else if (legacy != null) WriteLine(string.Format(Text.T("ConfigArchive_LegacyPreview"), legacy.DataDirectory, legacy.ProgramDirectory));
            else WriteLine(string.Format(Text.Cli("MsgConfigPreview"), archive.Information.OriginalFileName,
                archive.Information.RuleVersion, archive.Information.ConfigurationVersion, archive.Information.GeneratorVersion,
                archive.Information.GeneratedAt.ToLocalTime().ToString("yyyy-MM-dd HH:mm:ss"), plan.HasConflicts, archive.MissingIcons));
            return 0;
        }
        if (plan.HasConflicts && !opts.ContainsKey("replace") && !opts.ContainsKey("merge"))
            throw new InvalidOperationException(Text.Cli("ErrConfigPolicyRequired"));
        var mode = opts.ContainsKey("merge") ? ConfigurationImportMode.Merge : ConfigurationImportMode.Replace;
        var legacyResult = legacy?.Import(mode, plan);
        var result = legacyResult?.Configuration ?? archive.Import(sections, mode, plan);
        bool settingsImported = (sections & ConfigurationSections.Settings) != 0;
        bool quickStartSynchronized = !settingsImported || QuickStartService.SetEnabled(ConfigService.QuickStart);
        if (_jsonMode) WriteJson(new { success = true, operation = "import", added = result.Added, skipped = result.Skipped,
            missingIcons = archive.MissingIcons, quickStartSynchronized, restartRecommended = settingsImported,
            sourceRecycled = legacyResult == null ? (bool?)null : legacyResult.CleanupWarning == null, cleanupWarning = legacyResult?.CleanupWarning });
        else
        {
            WriteLine((sections & ConfigurationSections.Items) != 0
                ? string.Format(Text.T("ConfigArchive_Imported"), result.Added, result.Skipped)
                : Text.T("ConfigArchive_SettingsImported"), ConsoleColor.Green);
            if (archive.MissingIcons > 0) WriteLine(string.Format(Text.T("ConfigArchive_MissingIcons"), archive.MissingIcons), ConsoleColor.Yellow);
            if (settingsImported) WriteLine(Text.T("ConfigArchive_RestartNote"));
            if (legacyResult != null)
                WriteLine(legacyResult.CleanupWarning ?? Text.T("ConfigArchive_LegacyRecycled"),
                    legacyResult.CleanupWarning == null ? ConsoleColor.Green : ConsoleColor.Yellow);
        }
        if (!quickStartSynchronized) WriteLine(Text.T("ConfigArchive_QuickStartFailed"), ConsoleColor.Yellow);
        return 0;
    }

    private static bool ParseBool(string value)
    {
        return CliArguments.ParseBoolean(value);
    }

    private static object ItemToJson(AppItem item) => ItemQuery.FromItem(item);

    private sealed record CommandDef(string Name, string[] Options, string DescKey, string HelpKey);

    private static readonly CommandDef[] Commands =
    [
        new("list",           ["--recycle", "--json"],                 "Help_CmdListDesc",           "Help_List_Text"),
        new("launch",         ["--id", "--title", "--path", "--admin", "--alt", "--alongside"],
                                                                       "Help_CmdLaunchDesc",         "Help_Launch_Text"),
        new("platform",       ["--id", "--title"],                     "Help_CmdPlatformDesc",       "Help_Platform_Text"),
        new("add",            ["--title", "--path", "--admin", "--icon", "--platform", "--isplatform", "--pin", "--mgr", "--alt", "--alongside"],
                                                                       "Help_CmdAddDesc",            "Help_Add_Text"),
        new("edit",           ["--id", "--title", "--path", "--admin", "--icon", "--platform", "--isplatform", "--pin", "--mgr", "--mgr-admin", "--alt", "--alt-admin", "--alt-enable", "--alongside", "--alongside-admin", "--alongside-enable", "--custom-add", "--custom-remove", "--custom-clear"],
                                                                       "Help_CmdEditDesc",           "Help_Edit_Text"),
        new("remove",         ["--id", "--title", "--permanent"],      "Help_CmdRemoveDesc",         "Help_Remove_Text"),
        new("restore",        ["--id", "--recycle-id", "--title", "--all"], "Help_CmdRestoreDesc",   "Help_Restore_Text"),
        new("recycle",        ["--list", "--mark", "--empty", "--purge", "--clean", "--json"],
                                                                       "Help_CmdRecycleDesc",        "Help_Recycle_Text"),
        new("scan",           PlatformScan.Scanners.Select(plugin => plugin.Option).Concat(PlatformPlugins.CommonOptions).Select(option => "--" + option).ToArray(),
                                                                       "Help_CmdScanDesc",           "Help_Scan_Text"),
        new("search",         ["--json"],                              "Help_CmdSearchDesc",         "Help_Search_Text"),
        new("sort",           ["--list", "--id", "--move-up", "--move-down", "--swap-with", "--json"],
                                                                       "Help_CmdSortDesc",           "Help_Sort_Text"),
        new("platforms",      ["--list", "--probe", "--set", "--reset", "--json"], "Help_CmdPlatformsDesc",     "Help_Platforms_Text"),
        new("settings",       ["--list", "--get", "--set", "--json"],  "Help_CmdSettingsDesc",       "Help_Settings_Text"),
        new("config",         ["--export", "--import", "--import-legacy", "--path", "--settings", "--items", "--replace", "--merge", "--preview", "--recycle-source", "--json"],
                                                                       "Help_CmdConfigDesc",         "Help_Config_Text"),
        new("update",         ["--check", "--install", "--repair", "--history", "--channel", "--json"],      "Help_CmdUpdateDesc",         "Help_Update_Text"),
        new("announcements",  ["--list", "--read", "--json"],          "Help_CmdAnnouncementsDesc",  "Help_Announcements_Text"),
        new("install",        [],                                       "Help_CmdInstallDesc",        "Help_Install_Text"),
        new("uninstall",      ["--keep-data", "--remove-data"],           "Help_CmdUninstallDesc",      "Help_Uninstall_Text"),
        new("storage",        ["--status", "--switch", "--json"],      "Help_CmdStorageDesc",        "Help_Storage_Text"),
        new("exit",           [],                                       "Help_CmdExitDesc",           "Help_Exit_Text"),
        new("skill",          [],                                       "Help_CmdSkillDesc",          "Help_Skill_Text"),
        new("version",        [],                                       "Help_CmdVersionDesc",        "Help_Version_Text"),
        new("help",           [],                                       "Help_CmdHelpDesc",           ""),
    ];

}
