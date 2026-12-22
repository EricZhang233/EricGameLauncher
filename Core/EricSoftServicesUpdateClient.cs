using System;
using System.Diagnostics;
using System.Globalization;
using System.IO;
using System.Net;
using System.Net.Http;
using System.Text;
using System.Threading;
using System.Threading.Tasks;
using Microsoft.Win32;

namespace EricSoftServices.Clients;

internal static class UpdateClient
{
    private const string Registration = @"Software\Microsoft\Windows\CurrentVersion\Uninstall\EricSoftServices";

    internal static bool IsInstalled => File.Exists(Executable());

    internal static string ReadCredential(string legacy)
    {
        var (code, value) = Credential("read", legacy, null);
        if (code != 0) throw new IOException("EricSoftServices could not read the GitHub token");
        return value;
    }

    internal static bool WriteCredential(string value, string? expected = null)
    {
        var (code, _) = Credential("set", value, expected);
        if (code is not (0 or 3)) throw new IOException("EricSoftServices could not save the GitHub token");
        return code == 0;
    }

    private static (int Code, string Value) Credential(string operation, string value, string? expected)
    {
        if ((value + expected).IndexOfAny(new[] { '\r', '\n' }) >= 0) return (3, "");
        using var process = Start("credential " + operation);
        using var deadline = new CancellationTokenSource(TimeSpan.FromSeconds(8));
        using var stop = deadline.Token.Register(() => Stop(process));
        process.StandardInput.WriteLine(value);
        if (expected != null) process.StandardInput.WriteLine(expected);
        process.StandardInput.Close();
        string result = process.StandardOutput.ReadToEnd().TrimEnd('\r', '\n');
        process.WaitForExit();
        if (deadline.IsCancellationRequested) throw new IOException("EricSoftServices did not respond");
        return (process.ExitCode, result);
    }

    internal static async Task<HttpResponseMessage> ReleasePageAsync(string product, int page, string token, string? etag,
        CancellationToken cancellation = default)
    {
        if (token.IndexOfAny(new[] { '\r', '\n' }) >= 0 || etag?.IndexOfAny(new[] { '\r', '\n' }) >= 0)
            throw new InvalidDataException("Invalid release request");
        using var process = Start("release-page " + product + " " + page.ToString(CultureInfo.InvariantCulture));
        using var stop = cancellation.Register(() => Stop(process));
        await process.StandardInput.WriteLineAsync(token).ConfigureAwait(false);
        await process.StandardInput.WriteLineAsync(etag ?? "").ConfigureAwait(false);
        process.StandardInput.Close();
        string? status = await process.StandardOutput.ReadLineAsync().ConfigureAwait(false);
        string? receivedTag = await process.StandardOutput.ReadLineAsync().ConfigureAwait(false);
        string body = await process.StandardOutput.ReadToEndAsync().ConfigureAwait(false);
        CheckExit(process, cancellation);
        if (!int.TryParse(status, NumberStyles.None, CultureInfo.InvariantCulture, out int code) || code < 100 || code > 599)
            throw new IOException("EricSoftServices returned an invalid release response");
        var result = new HttpResponseMessage((HttpStatusCode)code) { Content = new StringContent(body, Encoding.UTF8, "application/json") };
        if (!string.IsNullOrEmpty(receivedTag)) result.Headers.TryAddWithoutValidation("ETag", receivedTag);
        return result;
    }

    internal static async Task DownloadAsync(string product, Uri url, long size, string digest, string path,
        Action<int> progress, CancellationToken cancellation)
    {
        string[] segments = url.AbsolutePath.Split('/');
        if (url.Scheme != "https" || url.Host != "github.com" || !url.IsDefaultPort || url.UserInfo.Length > 0
            || url.Query.Length > 0 || url.Fragment.Length > 0 || segments.Length != 7 || segments[1] != "EricZhang233"
            || segments[2] != product || segments[3] != "releases" || segments[4] != "download"
            || !SafeArgument(segments[5]) || !SafeArgument(segments[6]) || !SafeArgument(digest.Replace(":", "")))
            throw new InvalidDataException("Invalid release package URL");
        using var process = Start("download " + product + " " + segments[5] + " " + segments[6] + " "
            + size.ToString(CultureInfo.InvariantCulture) + " " + digest);
        using var stop = cancellation.Register(() => Stop(process));
        await process.StandardInput.WriteLineAsync(Convert.ToBase64String(Encoding.UTF8.GetBytes(path))).ConfigureAwait(false);
        process.StandardInput.Close();
        while (await process.StandardOutput.ReadLineAsync().ConfigureAwait(false) is { } line)
            if (int.TryParse(line, NumberStyles.None, CultureInfo.InvariantCulture, out int value) && value is >= 0 and <= 100)
                progress(value);
        CheckExit(process, cancellation);
    }

    private static bool SafeArgument(string value) => value.Length > 0
        && value.IndexOfAny(new[] { ' ', '\t', '\r', '\n', '"', '\\', '%', '\0' }) == -1;

    private static string Executable()
    {
#if NET
        if (!OperatingSystem.IsWindows()) return "";
#endif
        using var root = RegistryKey.OpenBaseKey(RegistryHive.LocalMachine, RegistryView.Registry64);
        using var app = root.OpenSubKey(Registration);
        return app?.GetValue("InstallLocation") is string path && Path.IsPathRooted(path)
            ? Path.Combine(path, "EricSoftServices.exe") : "";
    }

    private static Process Start(string arguments)
    {
        string executable = Executable();
        if (!File.Exists(executable)) throw new FileNotFoundException("EricSoftServices is required", executable);
        var start = new ProcessStartInfo(executable, arguments)
        {
            UseShellExecute = false,
            CreateNoWindow = true,
            RedirectStandardInput = true,
            RedirectStandardOutput = true,
            StandardOutputEncoding = Encoding.UTF8,
            WorkingDirectory = Path.GetDirectoryName(executable)
        };
        var process = Process.Start(start) ?? throw new IOException("EricSoftServices could not start");
        return process;
    }

    private static void CheckExit(Process process, CancellationToken cancellation)
    {
        process.WaitForExit();
        cancellation.ThrowIfCancellationRequested();
        if (process.ExitCode != 0) throw new IOException($"EricSoftServices exited with code {process.ExitCode}");
    }

    private static void Stop(Process process)
    {
        try { if (!process.HasExited) process.Kill(); }
        catch (InvalidOperationException) { }
        catch (System.ComponentModel.Win32Exception) { }
    }
}
