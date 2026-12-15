using System.Runtime.InteropServices;

namespace EricGameLauncher;

internal static class WindowsFolders
{
    private static readonly Guid FileOpenDialog = new("DC1C5A9C-E88A-4DDE-A5A1-60F82A20AEF7");
    private static readonly Guid FileOperation = new("3AD05575-8857-4850-9277-11B85BDB8E09");

    internal static string? Pick(nint owner, string title)
    {
        var dialog = Create<IFileDialog>(FileOpenDialog);
        IShellItem? item = null;
        try
        {
            const uint pickFolders = 0x20, filesystemOnly = 0x40, pathMustExist = 0x800, filesystemPath = 0x80058000;
            dialog.GetOptions(out uint options);
            dialog.SetOptions(options | pickFolders | filesystemOnly | pathMustExist);
            dialog.SetTitle(title);
            int result = dialog.Show(owner);
            if (result == unchecked((int)0x800704C7)) return null;
            Marshal.ThrowExceptionForHR(result);
            dialog.GetResult(out item);
            item.GetDisplayName(filesystemPath, out nint name);
            try { return Marshal.PtrToStringUni(name); }
            finally { Marshal.FreeCoTaskMem(name); }
        }
        finally
        {
            if (item != null) Marshal.FinalReleaseComObject(item);
            Marshal.FinalReleaseComObject(dialog);
        }
    }

    internal static void Recycle(string directory)
    {
        var completion = new TaskCompletionSource();
        var thread = new Thread(() =>
        {
            try { DeleteToRecycleBin(directory); completion.SetResult(); }
            catch (Exception ex) { completion.SetException(ex); }
        }) { IsBackground = true };
        thread.SetApartmentState(ApartmentState.STA);
        thread.Start();
        completion.Task.GetAwaiter().GetResult();
    }

    private static void DeleteToRecycleBin(string directory)
    {
        const uint silent = 0x4, noConfirmation = 0x10, noErrorUi = 0x400;
        const uint recycleOnDelete = 0x80000, earlyFailure = 0x100000;
        var operation = Create<IFileOperation>(FileOperation);
        IShellItem? item = null;
        try
        {
            Guid id = typeof(IShellItem).GUID;
            Marshal.ThrowExceptionForHR(SHCreateItemFromParsingName(directory, 0, in id, out item));
            operation.SetOperationFlags(silent | noConfirmation | noErrorUi | recycleOnDelete | earlyFailure);
            operation.DeleteItem(item, 0);
            int result = operation.PerformOperations();
            operation.GetAnyOperationsAborted(out bool aborted);
            Marshal.ThrowExceptionForHR(result);
            if (aborted || Directory.Exists(directory)) throw new IOException(Text.T("ConfigArchive_LegacyRecycleFailed"));
        }
        finally
        {
            if (item != null) Marshal.FinalReleaseComObject(item);
            Marshal.FinalReleaseComObject(operation);
        }
    }

    private static T Create<T>(Guid id) where T : class
        => (T)Activator.CreateInstance(Type.GetTypeFromCLSID(id, throwOnError: true)!)!;

    [DllImport("shell32.dll", CharSet = CharSet.Unicode, ExactSpelling = true)]
    private static extern int SHCreateItemFromParsingName(string path, nint bindContext, in Guid id, out IShellItem item);

    [ComImport, Guid("43826D1E-E718-42EE-BC55-A1E261C37BFE"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IShellItem
    {
        void BindToHandler();
        void GetParent();
        void GetDisplayName(uint type, out nint name);
    }

    [ComImport, Guid("42F85136-DB7E-439C-85F1-E4075D135FC8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IFileDialog
    {
        [PreserveSig] int Show(nint owner);
        void SetFileTypes();
        void SetFileTypeIndex();
        void GetFileTypeIndex();
        void Advise();
        void Unadvise();
        void SetOptions(uint flags);
        void GetOptions(out uint flags);
        void SetDefaultFolder();
        void SetFolder();
        void GetFolder();
        void GetCurrentSelection();
        void SetFileName();
        void GetFileName();
        void SetTitle([MarshalAs(UnmanagedType.LPWStr)] string title);
        void SetOkButtonLabel();
        void SetFileNameLabel();
        void GetResult(out IShellItem item);
    }

    [ComImport, Guid("947AAB5F-0A5C-4C13-B4D6-4BF7836FC9F8"), InterfaceType(ComInterfaceType.InterfaceIsIUnknown)]
    private interface IFileOperation
    {
        void Advise();
        void Unadvise();
        void SetOperationFlags(uint flags);
        void SetProgressMessage();
        void SetProgressDialog();
        void SetProperties();
        void SetOwnerWindow();
        void ApplyPropertiesToItem();
        void ApplyPropertiesToItems();
        void RenameItem();
        void RenameItems();
        void MoveItem();
        void MoveItems();
        void CopyItem();
        void CopyItems();
        void DeleteItem(IShellItem item, nint sink);
        void DeleteItems();
        void NewItem();
        [PreserveSig] int PerformOperations();
        void GetAnyOperationsAborted([MarshalAs(UnmanagedType.Bool)] out bool aborted);
    }
}
