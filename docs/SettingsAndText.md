# 设置与本地化

## 设置来源

[AppSettings](../Core/Config.cs) 定义设置默认值及 YAML 字段名。设置保存于当前数据目录的 settings.yaml。平台配置位于 platforms 字段，各平台的公共开关和超时由 Core 管理。

| 设置类别 | 主要字段 |
| --- | --- |
| 启动行为 | launchMode、closeAfterLaunch、quickStart |
| 界面 | iconSize、window、language、appIconPath、appTitle |
| 更新 | updateChannel |
| 平台 | platforms |

读取配置后，服务层校验并规范化部分值。例如 iconSize 需要位于允许范围内。新增设置时同时检查默认值、旧配置缺失字段、GUI 控件和 CLI 的读取与写入。

## 修改路径

桌面设置通过 ConfigService 持久化。CLI 的 settings 命令通过同一服务读取和更新。平台设置通过 PlatformService 校验并保存。涉及快速启动的修改还需同步登录自启状态。

存储模式切换会迁移数据并重新加载配置。涉及多文件修改时参见 [数据生命周期](DataLifecycle.md)。

## 文案加载

[text.yaml](../text.yaml) 包含界面语言分区和 CLI 分区。[Text](../Core/Text.cs) 从程序集资源读取。界面通过 Text.T 查找当前语言，CLI 通过 Text.Cli 查找命令行文本。

language 为 system 时依据系统 UI 文化选择语言。当前实现将 zh-CN 映射到 Zh-CN，其他文化映射到 EN。切换语言触发 LanguageChanged，界面订阅方需重新设置动态文本。

## 新增文案

1. 在界面中确定稳定的资源键，分别补充 Zh-CN 和 EN。
2. 静态控件和动态消息使用同一键。包含格式化参数时保持两种语言的参数数量一致。
3. CLI 帮助和错误消息放入 CLI 分区。
4. 平台错误和配置标签通过公共目录扩展，插件只选择枚举字段。详见 [GamePlatform](GamePlatform.md#messages)。
5. 检查缺失键日志并切换两种语言验证长文本布局。

Text 在找不到键时返回键名。界面出现资源键时检查拼写、语言分区以及资源是否已编入程序集。
