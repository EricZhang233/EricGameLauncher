# 布局与界面资源

## 自适应网格

[LauncherAdaptiveGridView](../UI/LauncherAdaptiveGridView.cs) 根据可用宽度和 DesiredWidth 计算列数。可用宽度扣除内边距、边框、面板边距和滚动条占用。计算时按 RasterizationScale 向下取整并预留一个物理像素，减少临界宽度下的意外换行。

窗口大小、滚动视口、项目集合和 XamlRoot 改变时重新计算。控件卸载时解除事件订阅。修改列数算法时检查不同 DPI、窄窗口和滚动条出现与消失的情况。

[LauncherGridViewItem](../UI/LauncherGridViewItem.cs) 负责项目容器交互，激活事件由网格向 MainView 转发。

## 绑定转换

[Converters](../Core/Converters.cs) 提供图像路径、空值和布尔值等界面转换。图像转换使用路径和修改时间作为缓存键，避免替换文件后继续显示旧图。缓存采用弱引用，并在数量过大时清理。

转换器只负责展示。文件缺失时返回空值，业务层负责决定是否提取或修复图标。转换摘要可用于排查缺失图标。

## 嵌入资源

[EmbeddedXamlResources](../UI/EmbeddedXamlResources.cs) 为 WinUI 提供内嵌的 XBF 资源。项目构建目标负责资源编译和嵌入。新增 XAML 控件时确认资源进入程序集并在 Debug 和发行输出中可加载。

## 交互检查

检查键盘焦点、鼠标右键、长标题、不同语言、明暗主题和系统动画设置。弹窗关闭时取消后台操作并释放视图资源。UI 自动检查范围见 [测试覆盖](../Test/COVERAGE.md)。
