using EricGameLauncher;

internal static class LaunchCountFeatures
{
    internal static async Task RunAsync(Action<bool, string> check)
    {
        var item = ItemService.CreateItem("Launch count fixture", @"C:\EGL-count-fixture-missing.exe");
        ItemService.AddItem(item);
        try
        {
            var increments = await Task.WhenAll(Enumerable.Range(0, 24).Select(_ => Task.Run(() => ConfigService.IncrementLaunchCount(item.Id))));
            check(increments.Distinct().Count() == 24 && increments.Max() == 24, "concurrent count updates are not lost");
            check(ConfigPersistence.Read<ItemsData>(ConfigService.ItemsFilePath).Items.Single(x => x.Id == item.Id).LaunchCount == 24,
                "the launch count is stored on the entry in items.yaml");
            ConfigService.Reload();
            check(ConfigService.LoadItems().Single(x => x.Id == item.Id).LaunchCount == 24, "reloading retains the saved launch count");
            ItemService.EditItem(item, x => x.Title = "Edited count fixture");
            check(item.LaunchCount == 24 && ConfigService.LoadItems().Single(x => x.Id == item.Id).LaunchCount == 24,
                "editing from a stale item preserves the saved launch count");
            ItemService.RemoveItem(item.Id, null);
            var recycled = ConfigService.LoadRecycleBinItems().Single(x => x.Id == item.Id);
            check(recycled.LaunchCount == 24, "recycling retains the launch count");
            ItemService.RestoreItem(recycled.RecycleId, null);
            check(ConfigService.LoadItems().Single(x => x.Id == item.Id).LaunchCount == 24, "restoring retains the launch count");
        }
        finally
        {
            ConfigService.MutateItems((items, recycled) =>
            {
                items.RemoveAll(x => x.Id == item.Id);
                recycled.RemoveAll(x => x.Id == item.Id);
            });
        }
    }
}
