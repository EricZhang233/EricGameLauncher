using Microsoft.UI.Xaml;
using Microsoft.UI.Xaml.Controls;
using Microsoft.UI.Xaml.Media;
using System;

namespace EricGameLauncher;

public sealed class LauncherAdaptiveGridView : GridView
{
    public static readonly DependencyProperty DesiredWidthProperty = DependencyProperty.Register(nameof(DesiredWidth), typeof(double), typeof(LauncherAdaptiveGridView), new PropertyMetadata(134.0, (owner, _) => ((LauncherAdaptiveGridView)owner).RecalculateAdaptiveWidth()));
    public double DesiredWidth { get => (double)GetValue(DesiredWidthProperty); set => SetValue(DesiredWidthProperty, value); }
    private ScrollViewer? _scrollViewer;
    private Thickness? _basePadding;
    private ItemsWrapGrid? _itemsPanel;
    private XamlRoot? _attachedRoot;
    public event Action<AppItem>? ActivationRequested;

    protected override DependencyObject GetContainerForItemOverride() => new LauncherGridViewItem(item => ActivationRequested?.Invoke(item));

    public LauncherAdaptiveGridView()
    {
        IsTabStop = false;
        UseLayoutRounding = false;
        Items.VectorChanged += (_, _) => RecalculateAdaptiveWidth();
        SizeChanged += (_, _) => RecalculateAdaptiveWidth();
        Loaded += (_, _) => AttachScrollViewer();
        Unloaded += (_, _) => DetachScrollViewer();
    }

    public void RecalculateAdaptiveWidth()
    {
        if (ActualWidth <= 0 || ItemsPanelRoot is not ItemsWrapGrid itemsPanel)
            return;

        if (_basePadding is null)
        {
            if (!IsLoaded) return;
            _basePadding = Padding;
        }

        double scrollbarWidth = GetReservedVerticalScrollbarWidth();
        var basePadding = _basePadding.Value;
        var targetPadding = new Thickness(
            basePadding.Left + scrollbarWidth,
            basePadding.Top,
            basePadding.Right,
            basePadding.Bottom);

        if (Math.Abs(Padding.Left - targetPadding.Left) > 0.01)
            Padding = targetPadding;

        itemsPanel.HorizontalAlignment = HorizontalAlignment.Stretch;

        double viewportWidth = _scrollViewer is { ViewportWidth: > 0 }
            ? Math.Min(ActualWidth, _scrollViewer.ViewportWidth)
            : ActualWidth;
        double leftInset = Padding.Left + BorderThickness.Left + itemsPanel.Margin.Left;
        double rightInset = Padding.Right + BorderThickness.Right + itemsPanel.Margin.Right;
        double availableWidth = viewportWidth - leftInset - rightInset;

        double columns = Math.Max(1, Math.Round(availableWidth / DesiredWidth));
        double scale = XamlRoot?.RasterizationScale ?? 1;
        double slotWidth = Math.Floor((availableWidth * scale - 1) / columns) / scale;
        if (!double.IsFinite(slotWidth) || slotWidth <= 0)
            return;

        if (itemsPanel.ItemWidth != slotWidth)
            itemsPanel.ItemWidth = slotWidth;
    }

    private double GetReservedVerticalScrollbarWidth()
    {
        if (_scrollViewer is not { ViewportWidth: > 0 } scrollViewer)
            return 0;

        return Math.Max(0, scrollViewer.ActualWidth - scrollViewer.ViewportWidth);
    }

    private void AttachScrollViewer()
    {
        DetachScrollViewer();
        _itemsPanel = ItemsPanelRoot as ItemsWrapGrid;
        if (_itemsPanel != null)
            _itemsPanel.SizeChanged += Panel_SizeChanged;
        _attachedRoot = XamlRoot;
        if (_attachedRoot != null)
            _attachedRoot.Changed += Root_Changed;
        _scrollViewer = FindScrollViewer(this);
        if (_scrollViewer != null)
        {
            _scrollViewer.ViewChanged += ScrollViewer_ViewChanged;
            _scrollViewer.SizeChanged += ScrollViewer_SizeChanged;
        }

        RecalculateAdaptiveWidth();
    }

    private void Root_Changed(XamlRoot sender, XamlRootChangedEventArgs args) => RecalculateAdaptiveWidth();

    private void Panel_SizeChanged(object sender, SizeChangedEventArgs e)
    {
        if (e.NewSize.Width != e.PreviousSize.Width)
            RecalculateAdaptiveWidth();
    }

    private void DetachScrollViewer()
    {
        if (_itemsPanel != null)
            _itemsPanel.SizeChanged -= Panel_SizeChanged;
        _itemsPanel = null;
        if (_attachedRoot != null)
            _attachedRoot.Changed -= Root_Changed;
        _attachedRoot = null;
        if (_scrollViewer != null)
        {
            _scrollViewer.ViewChanged -= ScrollViewer_ViewChanged;
            _scrollViewer.SizeChanged -= ScrollViewer_SizeChanged;
        }
        _scrollViewer = null;
    }

    private void ScrollViewer_ViewChanged(object? sender, ScrollViewerViewChangedEventArgs e)
        => RecalculateAdaptiveWidth();

    private void ScrollViewer_SizeChanged(object sender, SizeChangedEventArgs e)
        => RecalculateAdaptiveWidth();

    private static ScrollViewer? FindScrollViewer(DependencyObject root)
    {
        int count = VisualTreeHelper.GetChildrenCount(root);
        for (int i = 0; i < count; i++)
        {
            var child = VisualTreeHelper.GetChild(root, i);
            if (child is ScrollViewer scrollViewer)
                return scrollViewer;

            var descendant = FindScrollViewer(child);
            if (descendant != null)
                return descendant;
        }

        return null;
    }

    protected override void PrepareContainerForItemOverride(DependencyObject element, object item)
    {
        base.PrepareContainerForItemOverride(element, item);
        if (element is ContentControl content)
        {
            content.HorizontalContentAlignment = HorizontalAlignment.Stretch;
            content.VerticalContentAlignment = VerticalAlignment.Stretch;
        }
    }

}
