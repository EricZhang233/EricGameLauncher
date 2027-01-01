using System.Globalization;
using System.Text.RegularExpressions;

namespace EricGameLauncher;

[System.Text.Json.Serialization.JsonConverter(typeof(System.Text.Json.Serialization.JsonStringEnumConverter<PlatformOptionType>))]
internal enum PlatformOptionType { Boolean, Integer, Number, Text, Choice, File, Folder, Folders }

internal sealed record PlatformChoice(string Value, PlatformLabel Label);

internal sealed record PlatformOption([property: System.Text.Json.Serialization.JsonIgnore] PlatformField Id, PlatformOptionType Type, string Default, PlatformLabel Label,
    double? Minimum = null, double? Maximum = null, IReadOnlyList<PlatformChoice>? Choices = null)
{
    public string Key => Id.Key();
    internal static bool ValidKey(string key) => Regex.IsMatch(key, @"\A[a-z][a-z0-9_-]*\z");

    public PlatformOption Freeze()
    {
        if (!ValidKey(Key) || Key is "enabled" or "timeout" || !Label.Complete ||
            Minimum is double min && !double.IsFinite(min) || Maximum is double max && !double.IsFinite(max) ||
            Minimum > Maximum || (Minimum != null || Maximum != null) && Type is not (PlatformOptionType.Integer or PlatformOptionType.Number) ||
            Type == PlatformOptionType.Integer && (Minimum is double lower && (lower < int.MinValue || lower % 1 != 0) ||
                Maximum is double upper && (upper > int.MaxValue || upper % 1 != 0)))
            throw new InvalidDataException(Key);
        var choices = Choices?.ToArray() ?? [];
        if ((Type == PlatformOptionType.Choice) != (choices.Length > 0) ||
            choices.Any(c => string.IsNullOrWhiteSpace(c.Value) || !c.Label.Complete) ||
            choices.Select(c => c.Value).Distinct(StringComparer.Ordinal).Count() != choices.Length)
            throw new InvalidDataException(Key);
        return this with { Choices = Array.AsReadOnly(choices), Default = Normalize(Default) };
    }

    public string Normalize(string value)
    {
        if (value == null || value.Contains('\0')) throw new InvalidDataException(Key);
        var culture = CultureInfo.InvariantCulture;
        switch (Type)
        {
            case PlatformOptionType.Boolean:
                if (bool.TryParse(value, out bool flag)) return flag ? "true" : "false";
                break;
            case PlatformOptionType.Integer:
                if (int.TryParse(value, NumberStyles.Integer, culture, out int number) && InRange(number))
                    return number.ToString(culture);
                break;
            case PlatformOptionType.Number:
                if (double.TryParse(value, NumberStyles.Float, culture, out double real) && double.IsFinite(real) && InRange(real))
                    return real.ToString("R", culture);
                break;
            case PlatformOptionType.Text:
                return value;
            case PlatformOptionType.Choice:
                if (Choices?.Any(c => c.Value == value) == true) return value;
                break;
            case PlatformOptionType.File:
            case PlatformOptionType.Folder:
            case PlatformOptionType.Folders:
                if (string.IsNullOrWhiteSpace(value)) return "";
                var paths = Type == PlatformOptionType.Folders ? value.Split(';', StringSplitOptions.TrimEntries) : [value.Trim()];
                if (paths.All(p => Path.IsPathFullyQualified(p) && p.IndexOfAny(Path.GetInvalidPathChars()) < 0 && !p.Contains('*') && !p.Contains('?')))
                    return string.Join(";", paths.Distinct(StringComparer.OrdinalIgnoreCase));
                break;
        }
        throw new InvalidDataException(Key);
    }

    private bool InRange(double value) => !(value < Minimum || value > Maximum);
}

internal sealed record PlatformContract(PlatformCapabilities Flags, int Version, IReadOnlyList<PlatformOption> Fields)
{
    public static PlatformContract Create(PlatformPlugin plugin)
    {
        var flags = plugin.Capabilities;
        var type = plugin.GetType();
        var overrides = type.GetMethods().Where(method => method.DeclaringType != typeof(PlatformPlugin) &&
            method.GetBaseDefinition().DeclaringType == typeof(PlatformPlugin)).Select(method => method.Name).ToHashSet();
        bool Implements(string name) => overrides.Contains(name);
        void Require(PlatformCapabilities flag, bool implemented)
        {
            if (flags.HasFlag(flag) != implemented) throw new InvalidDataException($"{type.Name}: {flag}");
        }

        if ((flags & ~Enum.GetValues<PlatformCapabilities>().Aggregate((a, b) => a | b)) != 0)
            throw new InvalidDataException(type.Name);
        Require(PlatformCapabilities.Scan, Implements(nameof(PlatformPlugin.ScanAsync)));
        Require(PlatformCapabilities.Installation, Implements(nameof(PlatformPlugin.Probe)));
        Require(PlatformCapabilities.Libraries, Implements(nameof(PlatformPlugin.DiscoverLibraries)));
        Require(PlatformCapabilities.Identity, Implements(nameof(PlatformPlugin.Identity)));
        Require(PlatformCapabilities.Validation, Implements(nameof(PlatformPlugin.Validate)));
        Require(PlatformCapabilities.CustomLaunch, Implements(nameof(PlatformPlugin.LaunchTarget)));
        Require(PlatformCapabilities.Manager, plugin.HasDefaultManager || Implements(nameof(PlatformPlugin.IsManager)) ||
            Implements(nameof(PlatformPlugin.ConfirmedManager)));
        Require(PlatformCapabilities.Executable, Implements(nameof(PlatformPlugin.HandlesExecutable)));
        Require(PlatformCapabilities.Executable, Implements(nameof(PlatformPlugin.ResolveExecutable)));
        if (flags.HasFlag(PlatformCapabilities.Validation) && !flags.HasFlag(PlatformCapabilities.Scan) ||
            Implements(nameof(PlatformPlugin.ReadForDeletionAsync)) && !flags.HasFlag(PlatformCapabilities.Validation) ||
            Implements(nameof(PlatformPlugin.IsLocalTargetInstalled)) && !flags.HasFlag(PlatformCapabilities.Validation))
            throw new InvalidDataException(type.Name);

        var fields = plugin.Fields.Select(field => PlatformFields.Describe(plugin, field).Freeze()).ToArray();
        var version = plugin.SettingsVersion;
        if (version is < 1 or > 10000 || fields.DistinctBy(field => field.Key).Count() != fields.Length ||
            version > 1 && !Implements(nameof(PlatformPlugin.Migrate)))
            throw new InvalidDataException(type.Name);
        var contract = new PlatformContract(flags, version, Array.AsReadOnly(fields));
        contract.Normalize(plugin, contract.Defaults());
        return contract;
    }

    public PlatformSettings Defaults() => new()
    {
        Version = Version,
        Options = Fields.ToDictionary(field => field.Key, field => field.Default)
    };

    public PlatformSettings Normalize(PlatformPlugin plugin, PlatformSettings source)
    {
        if (source.Version < 1 || source.Version > Version || source.TimeoutSeconds is < 1 or > 3600)
            throw new InvalidDataException(plugin.Option);
        var values = new Dictionary<string, string>(source.Options ?? new());
        for (int from = source.Version; from < Version; from++) plugin.Migrate(from, values);
        if (values.Keys.Except(Fields.Select(field => field.Key)).Any()) throw new InvalidDataException(plugin.Option);
        var result = new PlatformSettings { Version = Version, Enabled = source.Enabled, TimeoutSeconds = source.TimeoutSeconds };
        foreach (var field in Fields)
        {
            var normalized = field.Normalize(values.GetValueOrDefault(field.Key, field.Default));
            if (!plugin.AcceptOption(field.Id, normalized)) throw new InvalidDataException(field.Key);
            result.Options.Add(field.Key, normalized);
        }
        return result;
    }
}
