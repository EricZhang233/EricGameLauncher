using System.Reflection;
using System.Text.RegularExpressions;

namespace EricGameLauncher;

[AttributeUsage(AttributeTargets.Assembly, AllowMultiple = true)]
internal abstract class PlatformRegistrationAttribute(int order) : Attribute
{
    public int Order { get; } = order;
    public abstract PlatformPlugin Create();
}

internal sealed class RegisterPlatformAttribute<T>(int order = 100) : PlatformRegistrationAttribute(order) where T : PlatformPlugin, new()
{
    public override PlatformPlugin Create() => new T();
}

internal static class PlatformPlugins
{
    public static readonly IReadOnlyList<string> CommonOptions =
        Array.AsReadOnly<string>(["all", "classify", "invalid", "delete-invalid", "import", "json"]);

    public static IReadOnlyList<PlatformPlugin> All { get; } = Discover();

    private static IReadOnlyList<PlatformPlugin> Discover() =>
        Register(typeof(PlatformPlugin).Assembly.GetCustomAttributes<PlatformRegistrationAttribute>());

    internal static IReadOnlyList<PlatformPlugin> Register(IEnumerable<PlatformRegistrationAttribute> entries)
    {
        var names = new HashSet<string>(StringComparer.OrdinalIgnoreCase) { "User" };
        var options = new HashSet<string>(CommonOptions, StringComparer.OrdinalIgnoreCase) { "help", "h", "version" };
        var plugins = new List<PlatformPlugin>();
        var registrations = entries
            .OrderBy(entry => entry.Order).ThenBy(entry => entry.GetType().FullName, StringComparer.Ordinal);
        foreach (var entry in registrations)
        {
            try
            {
                var plugin = entry.Create();
                if (string.IsNullOrWhiteSpace(plugin.Name) || plugin.Name != plugin.Name.Trim() || plugin.Name.Any(char.IsControl) ||
                    plugin.Name.Contains("<ptn>", StringComparison.OrdinalIgnoreCase) ||
                    names.Contains(plugin.Name) || !Regex.IsMatch(plugin.Option, @"\A[a-z][a-z0-9-]*\z") ||
                    options.Contains(plugin.Option) || CliArguments.RequiresValue(plugin.Option))
                    throw new InvalidOperationException($"Invalid or duplicate platform registration: {plugin.Name} (--{plugin.Option})");
                plugin.Register();
                names.Add(plugin.Name);
                options.Add(plugin.Option);
                plugins.Add(plugin);
            }
            catch (Exception ex) { LogService.Write("Platform", $"Registration skipped: {entry.GetType()}", ex); }
        }
        return plugins.AsReadOnly();
    }

    private static readonly Dictionary<string, PlatformPlugin> ByName =
        All.ToDictionary(plugin => plugin.Name, StringComparer.OrdinalIgnoreCase);

    public static IEnumerable<PlatformPlugin> Enabled => All.Where(plugin => plugin.Enabled);
    public static IEnumerable<PlatformPlugin> Supporting(PlatformCapabilities flag) =>
        All.Where(plugin => plugin.Supports(flag) && plugin.Enabled);
    public static PlatformPlugin? Find(string? name) => name == null ? null : ByName.GetValueOrDefault(name);
    public static PlatformPlugin? Active(string? name) => Find(name) is { Enabled: true } plugin ? plugin : null;
}
