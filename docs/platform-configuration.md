# 平台配置开发

[索引](README.md) · [用户配置](platform-settings.md) · [类型定义](../Core/PlatformOptions.cs)

插件只在 Fields 中选择 [PlatformField](../Core/PlatformMessages.cs) 成员。配置键、类型、默认值、可选值和范围由 Core 的固定目录提供。配置标签、下拉项及提示来自 [text.yaml](../text.yaml)。GUI 和 CLI 使用相同的配置声明。enabled、timeout 由公共层提供。CLI 通过 `platforms --list --json` 返回 Schema、Options 和 Version。

| PlatformOptionType | 控件 | 存储和校验 |
| --- | --- | --- |
| Boolean | 复选框 | true 或 false |
| Integer | 数值框 | 32 位整数，支持闭区间上下限 |
| Number | 数值框 | 有限双精度数，使用小数点，拒绝 NaN 和无穷大 |
| Text | 文本框 | 字符串，禁止空字符 |
| Choice | 下拉框 | 保存稳定的 Value，按大小写精确匹配 |
| File | 文本框及文件选择器 | 空值或绝对文件路径 |
| Folder | 文本框及目录选择器 | 空值或绝对目录路径 |
| Folders | 可重复追加的目录选择器 | 分号分隔的绝对路径，去除重复路径并保持顺序。路径本身不能包含分号。 |

目录和文件校验不要求当前在线。读取时仍要检查存在性及权限。仅保存非敏感选项。不要将口令、令牌或密钥放入 Fields，CLI 会显示配置值。

## 声明示例

仅选择平台确实需要的字段。没有专属设置时省略 Fields。当前五个内置平台都不需要专属设置。

| PlatformField | 配置键 | 默认值及约束 |
| --- | --- | --- |
| IncludeAddons | include | false |
| Depth | depth | 2，整数 1 到 10 |
| Scale | scale | 1，数值 0 到 2 |
| Profile | profile | 空文本 |
| Mode | mode | auto，可选 auto、local |
| Manifest | manifest | 空文件路径 |
| Client | client | 空目录路径 |
| Roots | roots | 空目录列表 |

```csharp
public override IReadOnlyList<PlatformField> Fields => [PlatformField.Roots, PlatformField.Profile];

public override bool AcceptOption(PlatformField field, string value) =>
    field != PlatformField.Profile || value.Length <= 64;
```

通过 `Context.GetFolders(PlatformField.Roots)` 等方法读取配置。初始化时可以读取配置，Fields、Migrate 和 AcceptOption 不能递归读取 Context。若缺少某个通用字段，先完善 Core 目录与公共文本资源，再由插件选择该字段。详见[标准错误与文案](platform-messages.md)。

## 版本迁移

原有无版本字段的配置按版本 1 读取。新增带默认值的字段可直接补齐。重命名或移除字段时提高 SettingsVersion，并实现每个中间版本的转换。迁移允许输入为空，应保证缺少旧键时也能完成。

```csharp
public override int SettingsVersion => 2;

public override void Migrate(int fromVersion, Dictionary<string, string> values)
{
    if (fromVersion != 1) throw new InvalidDataException();
    values.Remove(PlatformFields.RetiredShortcutsKey);
}
```

读取在副本上迁移。缺失的选项填入默认值，多余的键视为不兼容。高于当前支持版本的配置、字段校验失败或迁移异常都会停用该平台并保留原始数据。成功迁移的结果在修改并保存该平台设置时写回。重置会用当前版本默认值替换该平台配置，其他平台不变。GUI 的重置在点击保存后生效，CLI 的重置立即保存。
