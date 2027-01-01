using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;

namespace EricGameLauncher;

public sealed partial class MainView
{
    private FrameworkElement PlatformEditor(PlatformOption field, PlatformSettings draft, CancellationToken token)
    {
        var label = field.Label.Localized;
        var value = draft.Options[field.Key];
        if (field.Type == PlatformOptionType.Boolean)
        {
            var check = new CheckBox { Content = label, IsChecked = bool.Parse(value) };
            check.Checked += (_, _) => draft.Options[field.Key] = "true";
            check.Unchecked += (_, _) => draft.Options[field.Key] = "false";
            return check;
        }
        if (field.Type == PlatformOptionType.Choice)
        {
            var choices = field.Choices!;
            var combo = new ComboBox { Header = label, HorizontalAlignment = HorizontalAlignment.Stretch };
            foreach (var item in choices) combo.Items.Add(new ComboBoxItem { Content = item.Label.Localized, Tag = item.Value });
            combo.SelectedIndex = choices.ToList().FindIndex(item => item.Value == value);
            combo.SelectionChanged += (_, _) =>
            {
                if (combo.SelectedItem is ComboBoxItem { Tag: string key }) draft.Options[field.Key] = key;
            };
            return combo;
        }
        if (field.Type is PlatformOptionType.Number or PlatformOptionType.Integer)
        {
            var culture = System.Globalization.CultureInfo.InvariantCulture;
            var number = new NumberBox
            {
                Header = label,
                Minimum = field.Minimum ?? (field.Type == PlatformOptionType.Integer ? int.MinValue : double.MinValue),
                Maximum = field.Maximum ?? (field.Type == PlatformOptionType.Integer ? int.MaxValue : double.MaxValue),
                Value = double.Parse(value, culture),
                SmallChange = field.Type == PlatformOptionType.Integer ? 1 : 0.1,
                SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Compact
            };
            number.ValueChanged += (_, args) => draft.Options[field.Key] = args.NewValue.ToString("R", culture);
            return number;
        }
        var box = new TextBox { Header = label, Text = value };
        box.TextChanged += (_, _) => draft.Options[field.Key] = box.Text;
        if (field.Type == PlatformOptionType.Text) return box;
        var row = new Grid { ColumnSpacing = 8 };
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
        row.ColumnDefinitions.Add(new ColumnDefinition { Width = GridLength.Auto });
        var browse = new Button { Content = Text.T("Platform_Browse"), VerticalAlignment = VerticalAlignment.Bottom };
        browse.Click += async (_, _) =>
        {
            try
            {
                string? path;
                if (field.Type == PlatformOptionType.File)
                {
                    var picker = new Windows.Storage.Pickers.FileOpenPicker();
                    WinRT.Interop.InitializeWithWindow.Initialize(picker, _hWnd);
                    picker.FileTypeFilter.Add("*");
                    path = (await picker.PickSingleFileAsync())?.Path;
                }
                else
                {
                    var picker = new Windows.Storage.Pickers.FolderPicker();
                    WinRT.Interop.InitializeWithWindow.Initialize(picker, _hWnd);
                    picker.FileTypeFilter.Add("*");
                    path = (await picker.PickSingleFolderAsync())?.Path;
                }
                if (token.IsCancellationRequested || string.IsNullOrEmpty(path)) return;
                box.Text = field.Type == PlatformOptionType.Folders && box.Text.Length > 0 ? box.Text + ";" + path : path;
            }
            catch (Exception ex) { if (!token.IsCancellationRequested) ShowOperationError(ex); }
        };
        Grid.SetColumn(browse, 1);
        row.Children.Add(box);
        row.Children.Add(browse);
        return row;
    }

    private static Grid PlatformRow(params FrameworkElement[] cells)
    {
        var row = new Grid { ColumnSpacing = 10, MinHeight = cells.Length == 3 ? 30 : 54 };
        foreach (var width in new[] { new GridLength(1, GridUnitType.Star), new GridLength(56), new GridLength(104), new GridLength(32) })
            row.ColumnDefinitions.Add(new ColumnDefinition { Width = width });
        for (var index = 0; index < cells.Length; index++)
        {
            cells[index].VerticalAlignment = VerticalAlignment.Center;
            Grid.SetColumn(cells[index], index);
            row.Children.Add(cells[index]);
        }
        return row;
    }

    private async Task<bool> EditPlatformsAsync(ScannerDialogControl dialog, CancellationToken lifetime)
    {
        using var session = CancellationTokenSource.CreateLinkedTokenSource(lifetime);
        var token = session.Token;
        var scanner = dialog.Content;
        var completion = new TaskCompletionSource<bool>(TaskCreationOptions.RunContinuationsAsynchronously);
        using var registration = token.Register(() => completion.TrySetResult(false));
        try
        {
            var content = new StackPanel { Padding = new Thickness(0, 0, 8, 0) };
            content.Children.Add(new TextBlock { Text = Text.T("Platform_Description"), TextWrapping = TextWrapping.Wrap,
                Opacity = 0.78, Margin = new Thickness(0, 0, 0, 10) });
            static TextBlock Heading(string key) => new() { Text = Text.T(key), FontSize = 12, Opacity = 0.7 };
            content.Children.Add(PlatformRow(Heading("Platform_Name"), Heading("Platform_Enabled"), Heading("Platform_Seconds")));
            var divider = new Microsoft.UI.Xaml.Media.SolidColorBrush(Microsoft.UI.Colors.Gray) { Opacity = 0.22 };
            var fields = new Dictionary<PlatformPlugin, (ToggleSwitch Toggle, NumberBox Timeout, TextBlock Status, PlatformSettings Draft)>();
            var resets = new HashSet<string>();
            foreach (var plugin in PlatformPlugins.All)
            {
                var draft = PlatformService.Options(plugin);
                var name = new TextBlock { Text = plugin.Name, TextTrimming = TextTrimming.CharacterEllipsis };
                ToolTipService.SetToolTip(name, plugin.Name);
                var toggle = new ToggleSwitch { IsOn = draft.Enabled, OnContent = "", OffContent = "", MinWidth = 0 };
                var timeout = new NumberBox { Minimum = 1, Maximum = 3600, MinWidth = 0,
                    Value = draft.TimeoutSeconds, SpinButtonPlacementMode = NumberBoxSpinButtonPlacementMode.Compact };
                var reset = new Button
                {
                    Content = new FontIcon { Glyph = "\uE7A7", FontSize = 15 },
                    Width = 32, Height = 32, Padding = new Thickness(0), BorderThickness = new Thickness(0),
                    Background = new Microsoft.UI.Xaml.Media.SolidColorBrush(Microsoft.UI.Colors.Transparent)
                };
                ToolTipService.SetToolTip(reset, Text.T("Platform_Reset"));
                Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(toggle, plugin.Name + " " + Text.T("Platform_Enabled"));
                Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(timeout, plugin.Name + " " + Text.T("Platform_Seconds"));
                Microsoft.UI.Xaml.Automation.AutomationProperties.SetName(reset, plugin.Name + " " + Text.T("Platform_Reset"));
                content.Children.Add(new Border { Height = 1, Background = divider });
                content.Children.Add(PlatformRow(name, toggle, timeout, reset));
                var options = new StackPanel { Spacing = 8 };
                content.Children.Add(options);
                var warning = new TextBlock { TextWrapping = TextWrapping.Wrap, Visibility = Visibility.Collapsed };
                content.Children.Add(warning);
                if (plugin.Context.InvalidSettings)
                {
                    warning.Text = PlatformMessages.Error(plugin, PlatformError.ConfigurationUnavailable);
                    warning.Visibility = Visibility.Visible;
                    toggle.IsEnabled = timeout.IsEnabled = false;
                    options.Visibility = Visibility.Collapsed;
                }
                void Render()
                {
                    options.Children.Clear();
                    foreach (var field in plugin.Contract.Fields)
                        options.Children.Add(PlatformEditor(field, draft, token));
                }
                Render();
                reset.Click += (_, _) =>
                {
                    var defaults = plugin.Contract.Defaults();
                    toggle.IsOn = defaults.Enabled;
                    timeout.Value = defaults.TimeoutSeconds;
                    draft.Options = defaults.Options;
                    warning.Visibility = Visibility.Collapsed;
                    toggle.IsEnabled = timeout.IsEnabled = true;
                    options.Visibility = Visibility.Visible;
                    resets.Add(plugin.Option);
                    Render();
                };
                var status = new TextBlock { Margin = new Thickness(0, 0, 0, 10), FontSize = 12, Visibility = Visibility.Collapsed, TextWrapping = TextWrapping.Wrap, IsTextSelectionEnabled = true };
                fields.Add(plugin, (toggle, timeout, status, draft));
                content.Children.Add(status);
            }
            var error = new TextBlock { TextWrapping = TextWrapping.Wrap, Visibility = Visibility.Collapsed, IsTextSelectionEnabled = true };
            content.Children.Insert(0, error);
            var viewer = new ScrollViewer { Content = content, MaxHeight = 430, MinWidth = 450 };
            var save = new Button { Content = Text.T("Property_Save"), Style = (Style)Application.Current.Resources["AccentButtonStyle"] };
            var probe = new Button { Content = Text.T("Platform_Probe") };
            var cancel = new Button { Content = Text.T("Scanner_Cancel") };
            var actions = new Grid { ColumnSpacing = 8, Margin = new Thickness(0, 16, 0, 0) };
            foreach (var button in new[] { save, probe, cancel })
            {
                Grid.SetColumn(button, actions.ColumnDefinitions.Count);
                actions.ColumnDefinitions.Add(new ColumnDefinition { Width = new GridLength(1, GridUnitType.Star) });
                button.HorizontalAlignment = HorizontalAlignment.Stretch;
                actions.Children.Add(button);
            }
            var panel = new Grid();
            panel.RowDefinitions.Add(new RowDefinition { Height = new GridLength(1, GridUnitType.Star) });
            panel.RowDefinitions.Add(new RowDefinition { Height = GridLength.Auto });
            Grid.SetRow(actions, 1);
            panel.Children.Add(viewer);
            panel.Children.Add(actions);
            cancel.Click += (_, _) => completion.TrySetResult(false);
            probe.Click += async (_, _) =>
            {
                save.IsEnabled = probe.IsEnabled = false;
                try
                {
                    await Task.WhenAll(fields.Select(async entry =>
                    {
                        var result = await PlatformService.StatusAsync(entry.Key, true, token);
                        if (token.IsCancellationRequested) return;
                        var status = entry.Value.Status;
                        status.Text = string.Join(Environment.NewLine, new[] { Text.T("Platform_" + result.Availability) }
                            .Concat(result.Libraries).Append(result.Error).Where(line => !string.IsNullOrEmpty(line)));
                        status.Visibility = Visibility.Visible;
                    }));
                }
                catch (OperationCanceledException) when (token.IsCancellationRequested) { }
                catch (Exception ex) { ShowOperationError(ex); }
                finally
                {
                    if (!token.IsCancellationRequested) save.IsEnabled = probe.IsEnabled = true;
                }
            };
            save.Click += (_, _) =>
            {
                try
                {
                    var changes = new Dictionary<string, PlatformSettings>();
                    foreach (var (plugin, field) in fields)
                    {
                        var seconds = field.Timeout.Value;
                        if (!double.IsFinite(seconds) || seconds != Math.Truncate(seconds))
                            throw new ArgumentException(Text.T("Platform_InvalidSettings"));
                        field.Draft.TimeoutSeconds = (int)seconds;
                        field.Draft.Enabled = field.Toggle.IsOn;
                        changes.Add(plugin.Option, field.Draft);
                    }
                    if (changes.Count > 0) PlatformService.Configure(changes, resets);
                    completion.TrySetResult(true);
                }
                catch (Exception ex)
                {
                    error.Text = ex.Message;
                    error.Visibility = Visibility.Visible;
                    viewer.ChangeView(null, 0, null, true);
                    LogService.Write("Platform", "Cannot save platform settings", ex);
                }
            };
            dialog.Title = Text.T("Platform_Title");
            dialog.Content = panel;
            return await completion.Task;
        }
        catch (Exception ex) { ShowOperationError(ex); return false; }
        finally
        {
            session.Cancel();
            dialog.Title = null;
            dialog.Content = scanner;
        }
    }
}
