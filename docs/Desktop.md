# 桌面界面与交互

## 窗口结构

[MainWindow](../MainWindow.xaml.cs) 负责窗口生命周期。[MainView](../UI/MainView.xaml.cs) 协调游戏网格、菜单、扫描和设置。UI 目录按功能拆分控件的 XAML 与代码后置文件。跨控件共享的业务操作通过 Core 服务执行。

| 控件 | 负责范围 |
| --- | --- |
| PropertyPanelControl | 新增和编辑条目的草稿、输入与图标 |
| ScannerDialogControl | 扫描加载、结果分组、选择、导入和失效清理 |
| SearchFlyoutControl | 搜索输入与结果交互 |
| SettingsFlyoutControl | 应用设置入口 |
| RecycleBinFlyoutControl | 回收站项目操作 |
| NotificationCenterControl | 操作通知 |
| LauncherAdaptiveGridView | 游戏网格布局 |

## 编辑条目

打开属性面板时建立草稿。用户输入只修改草稿，保存经 PropertySaveController 调用 ItemService。PropertyDraftSession 跟踪异步图标提取和未提交资源。切换项目或关闭面板会推进会话代次，旧请求返回后不得覆盖新草稿。

保存冲突时保留错误提示，用户需要重新加载或处理修改。关闭应用时 ExitSaveController 在保存失败后处理继续停留、重试和放弃三种选择。

## 扫描窗口

MainView 创建扫描控件并绑定导入、删除和设置事件。扫描任务使用独立取消令牌。窗口关闭时取消扫描，避免后台结果写入已关闭的控件。

平台设置由 MainView.Platforms 在扫描窗口内切换显示。保存后重新扫描；取消恢复原内容。修改设置时检查探测中的按钮状态、关闭窗口以及扫描尚未完成的情况。

## 新增界面功能

1. 在对应控件中定义布局，复用主题资源以适应明暗主题。
2. 可见文案加入 text.yaml 的中英文分区，通过 Text 加载。
3. 将业务操作放入 Core，界面负责输入、进度、错误提示和刷新。
4. 对异步操作传递取消令牌，检查窗口生命周期与请求代次。
5. 自定义动画开始前读取 UISettings.AnimationsEnabled。关闭动画时直接完成目标状态和清理。

## 本地检查

检查最小窗口宽度、显示缩放、键盘焦点、长标题和两种语言。对弹窗分别验证保存、取消、错误和重复操作。普通 Debug 构建不自动执行测试。
