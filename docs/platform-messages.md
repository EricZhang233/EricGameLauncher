# 平台标准错误与文案

[文档索引](README.md) · [接口参考](platform-api.md) · [配置目录](platform-configuration.md)

平台选择错误码和配置字段。公共层管理 [固定目录](../Core/PlatformMessages.cs)，[text.yaml](../text.yaml) 提供中英文文案。插件不声明显示文本、翻译、资源键、选项标签、枚举显示值或格式化参数。品牌名称在注册时声明一次。游戏名称、安装路径和协议属于业务数据。

## 平台名占位符

公共模板中唯一的平台专属占位符是 `<ptn>`。渲染时使用当前适配器的注册名称 Name 进行字面替换。调用方不能传入其他名称，也不能传任意替换字典。用户修改游戏标题、CLI 参数大小写和扫描清单中的平台字段均不会改变这里的名称。

以 `PlatformError.AccessDenied` 为例，Steam 和 Xbox 共用 `没有权限读取 <ptn> 游戏库。` 这条模板。配置项也适用同一规则，例如 `PlatformField.Roots` 的中文标签为 `<ptn> 游戏库目录`。

## 扫描和复核

```csharp
public override Task<PlatformRead> ScanAsync(CancellationToken token)
{
    token.ThrowIfCancellationRequested();
    if (!IsInstalled()) return Task.FromResult<PlatformRead>(PlatformError.NotInstalled);
    if (!CanReadVersion()) return Task.FromResult<PlatformRead>(PlatformError.UnsupportedVersion);
    return Task.FromResult<PlatformRead>(ReadGames(token));
}
```

示例中的 IsInstalled、CanReadVersion 和 ReadGames 由适配器实现。异步方法中可直接写 `return PlatformError.AccessDenied;` 或返回完整的游戏列表。空列表表示读取成功。同步清单解析方法可以抛出 `new PlatformException(PlatformError.ManifestCorrupted, ex)` 保留原始原因。调用方取消时继续传播取消异常。

| 标准错误 | 适用情况 |
| --- | --- |
| NotInstalled | 平台未安装。扫描正常跳过，列入 Unavailable，不作为故障提示。 |
| LibraryNotFound | 已确认安装，但本应存在的库、磁盘或文件缺失。 |
| AccessDenied | 权限不足。 |
| ManifestCorrupted | 清单内容损坏、不完整或无法解析。 |
| UnsupportedVersion | 插件确认版本不兼容。 |
| Timeout | 操作超过平台时限。 |
| LibraryUnavailable | 其他无法读取数据源的情况。 |
| ConfigurationUnavailable | 无法读取或迁移专属设置，暂时停用。 |
| InvalidConfiguration | 提交的选项未通过校验。 |
| Unknown | 无法归类的异常或未定义错误码。 |

底层会将常见文件、权限、格式和超时异常映射为上述错误。异常原文与内部路径仅用于诊断日志。扫描失败不会使该平台的已有项目进入失效组。自动化读取 `scanStatus.FailureCodes` 和平台探测的 `ErrorCode`。面向用户展示 `Failures` 和 `Error`，避免依赖某种语言的提示内容。

## 扩展公共目录

先复用现有 PlatformError 或 PlatformField。确实需要增加通用语义时，集中修改 Core 目录并在 text.yaml 同时补齐两种语言，更新配置和错误契约用例。新适配器选择已有字段时只需改自己的文件。没有专属设置的适配器无需实现 Fields。
