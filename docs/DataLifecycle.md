# 数据与配置生命周期

## 文件与目录

| 文件 | 内容 | 位置 |
| --- | --- | --- |
| settings.yaml | 语言、窗口、启动偏好、平台设置 | 当前数据目录 |
| items.yaml | 活动库、回收站、配置版本 | 当前数据目录 |
| ico/ | 条目和应用图标 | 当前数据目录 |
| storage.mode | system 或 portable 模式标记 | EXE 同级，可不存在 |
| log/ | 应用与更新器日志 | 系统缓存目录 |

[迁移规则](../Components/updater.cfgver/migration_rules.yaml)定义系统目录和缓存目录的历史位置。当前系统数据目录为 %ProgramData%\EricSoft\EricGameLauncher，便携目录为程序目录下的 Data。缓存与便携数据分开存放。

## 启动时选择存储模式

[StoragePolicy](../Core/StoragePolicy.cs) 判断安装登记、受保护目录和目录可写性。安装版或无法使用便携目录的副本锁定系统模式。其他副本读取 storage.mode，未设置时检查历史便携目录中是否已有配置。无便携配置时使用系统模式。

[ConfigService.Initialize](../Core/Config.cs) 确定目录后加载设置和条目，加载语言并清理可回收图标。调试模式通过 -debug 使用当前工作目录中的独立数据，运行前确认工作目录。

## 并发与写入

[ConfigPersistence](../Core/Persistence.cs) 使用进程内 Gate 和按目录命名的互斥量协调访问。Enter 默认最多等待 20 秒，并在进入时检查归档导入恢复。无法获得锁或读取文件失败时向调用方报告错误。

MutateItems 的执行顺序如下。

1. 进入锁并读取磁盘上的最新 items.yaml。
2. 将活动库和回收站转换为条目对象，执行传入的修改。
3. 检查活动 Id 和回收站 RecycleId，规范化活动条目的状态。
4. 数据发生变化时，通过 AtomicFile 写临时文件并刷新。已有文件通过替换操作生成备份。
5. 更新内存数据，退出锁后发送 DataChanged 通知。

缺失文件可初始化为空对象。空白、无法解析、版本不匹配或身份重复的已有文件会导致读取失败。排查时先保留原文件与备份，避免用空库覆盖。

## 编辑冲突

编辑面板保留 baseline 和 draft。SaveDraftAsync 在持锁读取最新条目后调用 MergeDraft，逐字段比较三份数据。未修改字段使用最新值，单方修改使用修改值，双方修改成不同值时抛出冲突。保存前还会检查重复路径。

例如打开面板时标题为 A，用户改成 B，同时另一进程改成 C。保存将报告冲突。另一进程仅增加启动次数时，标题修改可以保存，最新启动次数会保留。

## 存储模式切换

[StorageMigration](../Core/StorageMigration.cs) 按固定顺序锁住源和目标目录，避免两个切换操作互相等待。迁移先建立目标备份目录和 journal.json，再逐项复制设置、条目和图标。每次写入前记录目标是否原本存在。

全部复制成功后标记提交并更新模式文件。失败时按日志逆序恢复目标。下次迁移会检查残留备份，回滚未提交的操作或补写已提交的模式标记。

新增历史位置时，只在 migration_rules.yaml 的对应列表末尾追加路径。配置内容升级由 updater.cfgver 执行，主程序通过 MigrationService 调用并重新加载。

## 备份与恢复

[ConfigurationArchive](../Core/ConfigurationArchive.cs) 负责 ZIP 归档读取、导出和导入。导入可选择 settings、items，模式为 Replace 或 Merge。先调用 Preview 获取目标目录与指纹，再使用该计划执行 Import。

- Replace 使用选中的归档内容替换目标部分。
- Merge 保留已有设置并补充缺失项，游戏库按身份处理重复条目。
- 导入前再次检查指纹。目标已变化时重新预览。
- 图标随归档处理。缺失图标数量记录在归档信息中。
- 导入使用事务记录和备份，恢复过程由持久化入口触发。

开发新字段时同步检查 DTO、序列化默认值、归档合并、CLI 设置及旧版本迁移。回归场景应包括损坏文件、并发写入、迁移中断和导入期间目标变化。

## 启动目录迁移

[StartupStorageMigration](../Components/updater.cfgver/StartupStorageMigration.cs) 在当前目录不可用时检查历史位置。迁移期间按顺序获取历史目录的互斥量，避免其他进程同时写入。

旧目录通过版本与文档检查后，先复制配置、备份及图标到暂存目录。暂存内容验证通过并写入就绪标记后再提升为正式目录。启动时发现已准备的暂存内容，可以继续完成提升。提升前已有目标目录时保留旧目录备份。

[MigrationRules](../Components/updater.cfgver/MigrationRules.cs) 从当前版本逐步应用规则直至目标版本。每条规则声明 from、to 和 transformations。缺少规则、版本倒退或未知变换会使迁移失败。新增格式时补充旧版本样例和对应迁移测试。

