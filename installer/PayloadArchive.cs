using System;
using System.ComponentModel;
using System.IO;
using System.IO.Compression;
using System.Linq;
using System.Runtime.InteropServices;
using System.Security.Cryptography;
using System.Text;

public static class PayloadArchive
{
    // Keep the little-endian layout and chunk size in sync with Installer.cpp.
    private const int ChunkSize = 1024 * 1024;
    private const uint XpressHuffman = 4;
    private const int InsufficientBuffer = 122;

    [DllImport("cabinet.dll", SetLastError = true)]
    private static extern bool CreateCompressor(uint algorithm, IntPtr allocator, out IntPtr compressor);

    [DllImport("cabinet.dll", SetLastError = true)]
    private static extern bool Compress(IntPtr compressor, byte[] source, UIntPtr sourceSize,
        [Out] byte[] destination, UIntPtr destinationSize, out UIntPtr compressedSize);

    [DllImport("cabinet.dll")]
    private static extern bool CloseCompressor(IntPtr compressor);

    public static void Append(string installer, ZipArchive source)
    {
        using var output = File.Open(installer, FileMode.Open, FileAccess.Write, FileShare.None);
        using var writer = new BinaryWriter(output);
        var entries = source.Entries.Where(entry => !entry.FullName.Replace('\\', '/').EndsWith('/')).ToArray();
        long archiveStart = output.Seek(0, SeekOrigin.End);
        writer.Write(entries.Length);

        if (!CreateCompressor(XpressHuffman, IntPtr.Zero, out IntPtr compressor))
            throw new Win32Exception(Marshal.GetLastWin32Error());
        try
        {
            byte[] input = new byte[ChunkSize];
            byte[] compressed = new byte[ChunkSize];
            foreach (var entry in entries)
                WriteEntry(writer, entry, compressor, input, compressed);
        }
        finally { CloseCompressor(compressor); }

        long archiveSize = output.Position - archiveStart;
        // Authenticode aligns its certificate table to eight bytes.
        while (output.Position % 8 != 0) writer.Write((byte)0);
        writer.Write(archiveStart);
        writer.Write(archiveSize);
        writer.Write(Encoding.ASCII.GetBytes("ESIPKG01"));
        output.Flush(true);
    }

    private static void WriteEntry(BinaryWriter writer, ZipArchiveEntry entry, IntPtr compressor,
        byte[] input, byte[] compressed)
    {
        byte[] name = Encoding.UTF8.GetBytes(entry.FullName.Replace('\\', '/'));
        if (name.Length == 0 || name.Length > 32767)
            throw new InvalidDataException($"Invalid payload path length: {entry.FullName}");

        Stream output = writer.BaseStream;
        writer.Write(name.Length);
        writer.Write(entry.Length);
        long metadata = output.Position;
        writer.Write(0L);
        writer.Write(new byte[32]);
        writer.Write(name);
        long dataStart = output.Position;

        using var source = entry.Open();
        using var digest = IncrementalHash.CreateHash(HashAlgorithmName.SHA256);
        for (long remaining = entry.Length; remaining > 0;)
        {
            int length = (int)Math.Min(remaining, ChunkSize);
            source.ReadExactly(input, 0, length);
            digest.AppendData(input, 0, length);
            if (Compress(compressor, input, (UIntPtr)length, compressed, (UIntPtr)(length - 1), out UIntPtr size))
            {
                int compressedLength = checked((int)size);
                writer.Write(compressedLength);
                writer.Write(compressed, 0, compressedLength);
            }
            else
            {
                int error = Marshal.GetLastWin32Error();
                if (error != InsufficientBuffer) throw new Win32Exception(error);
                writer.Write(length);
                writer.Write(input, 0, length);
            }
            remaining -= length;
        }
        if (source.ReadByte() != -1)
            throw new InvalidDataException($"Payload file exceeds its declared size: {entry.FullName}");

        long end = output.Position;
        output.Position = metadata;
        writer.Write(end - dataStart);
        writer.Write(digest.GetHashAndReset());
        output.Position = end;
    }
}
