# 游戏库与扫描

## 条目模型

[Item.cs](../Core/Item.cs) 定义 AppItem、序列化 DTO 和启动动作。Id 用于定位已有条目，ExePath 保存启动目标，Platform 表示平台归属。Pin、LaunchCount 和 SortOrder 分别影响固定状态、使用次数和库顺序。导出到 CLI 的字段由 ItemQuery 映射，状态名称为 normal、recycled 和 pending_deletion。

标题可以重复，调用方应优先使用 Id。平台游戏的去重通过 PlatformScan.Identity 生成身份，再由 PlatformService.Matches 处理平台的替代路径。普通路径使用 PathHashHelper 的归一化结果。

## 增改与并发

1. 新增条目通过 ItemService.CreateItem 建立模型，再通过 AddItem 或 AddItemAsync 保存。
2. 编辑界面保留打开时的 baseline 和用户修改后的 draft。
3. SaveDraftAsync 准备平台信息和图标，进入 ConfigService.MutateItems 后重新读取最新条目。
4. MergeDraft 按字段比较 baseline、draft 和 latest。用户未修改的字段保留最新值。双方修改同一字段且结果不同时报告冲突。
5. 检查唯一性并写回。写入成功后通知订阅方刷新。

例如编辑标题期间另一进程增加启动次数，保存标题时应保留最新次数。若两个编辑者分别改了标题且值不同，保存应失败并提示重新加载。

## 扫描与分类

[PlatformScan](../Core/PlatformScan.cs) 按请求范围逐个平台读取，记录 Completed、Failures 和 FailureCodes。取消请求向上传递。单个平台异常记录后继续处理其余平台。未完成的平台不能用空结果推断游戏已卸载。

[ScanService.Classify](../Core/ScanService.cs) 对扫描结果检查身份与替代路径，分为新增和已存在。ValidateGames 对库中条目执行验证。

| 情况 | 处理 |
| --- | --- |
| 平台完整读取且游戏仍存在 | 有效 |
| 平台完整读取且验证明确不存在 | 失效 |
| 平台缺失、停用、读取异常或不支持验证 | 未验证 |
| 本次没有请求的平台 | 不参与本次分类 |

扫描窗口默认不勾选待导入项目。点击设置齿轮后保存会重新扫描，取消保留原结果。导入通过 ImportGamesDetailed 再次检查身份，避免扫描与导入之间重复添加。

## 删除与恢复

普通删除将条目移入回收站。标记待删除后记录 DeletedAt，满 72 小时后由 AutoCleanExpired 清理。回收站条目用 RecycleId 区分。恢复时检查活动库冲突，批量恢复返回成功与跳过数量。

扫描中的失效删除会再次读取相关平台库。复核失败或无法确认时不删除。调用者根据 ScanActionResult.CompletedPaths 移除已处理项目，保留尚未处理的项目供用户查看。

## 扩展检查

新增字段时同步检查 AppItemDto、快照复制、MergeDraft、ItemQuery、归档导入导出和 CLI 编辑。改变身份规则时检查历史路径、重复导入及失效复核用例。平台契约见 [GamePlatform](GamePlatform.md)。

## 常见问题

### 扫描成功但出现未验证

先检查平台是否启用，以及扫描结果是否包含该平台的完成状态。平台缺失、超时、清单解析失败时，已有条目保留在库中。修复数据源后重新扫描，才可能得到明确的有效或失效结论。

### 为什么导入数量小于新增数量

扫描与导入之间，库可能已被其他操作修改。ImportGamesDetailed 在写入锁内再次比较身份，跳过已经存在的项目。调用方应使用 Changed 作为实际新增数量。

### 为什么不能直接删除失效项目

扫描结果可能已经过时。删除流程先重新读取相关平台数据，再确认候选条目。未能复核的项目保留，界面只移除 CompletedPaths 中已处理的项目。

