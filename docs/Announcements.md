# 公告与更新历史界面

## 数据来源

[ServerConfigManager](../Core/Config.cs) 获取服务端配置并维护公告已读记录。[Announcement](../Core/Announcement.cs) 保存公告 ID、语言文本、时间、位置和可见状态。公告内容根据当前语言选择，缺失时回退到其他可用文本。

## 展示状态

AnnouncementListState 比较新旧列表，内容变化时更新集合，并尽量保留原先展开的公告。已读状态按公告 ID 保存到系统缓存。界面使用 [AnnouncementFlyoutControl](../UI/AnnouncementFlyoutControl.xaml) 展示和展开公告。

位置可为 top、normal、bottom。未知位置按 normal 处理。修改公告内容时若需让用户重新阅读，应考虑现有 ID 已被标记已读。

## 更新历史

[UpdateHistoryOverlayControl](../UI/UpdateHistoryOverlayControl.xaml) 展示版本历史。HtmlViewBuilder 尝试使用 WebView2 渲染正文，初始化失败时提供纯文本回退。窗口取消时应释放已创建或仍在初始化的视图。

[HtmlViewBuilder](../UI/HtmlViewBuilder.cs) 根据主题设置页面，样式位于 [Foundation](../Core/Foundation.cs)。页面中的 HTTP 链接交给系统浏览器打开。修改样式时检查明暗主题、窄窗口和长正文。

## 验证场景

检查无公告、重复刷新、语言切换、已读持久化、网络失败和关闭历史窗口时的行为。CLI 公告命令使用相同的公告数据与已读服务。
