# 更新与发行组件

## 组件职责

| 组件 | 职责 |
| --- | --- |
| [UpdateService](../Core/Updater.cs) | 获取发行信息、选择版本和附件、检查更新 |
| [UpdateDownload](../Core/UpdateDownload.cs) | 流式下载，处理取消、总超时、空闲超时和长度检查 |
| [UpdatePackageIntegrity](../Core/UpdatePackageIntegrity.cs) | 校验更新包摘要 |
| [updater.main](../Components/updater.main/) | 独立更新进程，负责应用文件替换与重启 |
| [updater.cfgver](../Components/updater.cfgver/) | 配置版本和存储路径迁移 |

## 更新流程

1. 根据设置的更新通道获取发行信息，比较归一化后的版本。
2. 选择对应附件并读取摘要信息。缺少有效摘要时更新器停止执行。
3. 主程序启动更新器并接收进度。下载期间取消、超时、响应长度不符均应报告失败。
4. 更新器处理进程退出、文件替换及重启。配置与图标位于数据目录，需遵守安装与便携模式的路径约定。

手动修复使用同版本发行包。检查更新与安装更新的结果应分别呈现，网络请求失败不能视为已是最新版本。

## 配置迁移

[迁移服务](../Core/MigrationService.cs) 在启动时检查配置版本和历史存储位置。updater.cfgver 读取 migration_rules.yaml。新增位置追加到对应历史列表末尾。修改内容格式时同步版本、迁移规则和旧配置样例。

存储模式切换由 StorageMigration 记录迁移日志与备份。提交后写入模式标记。失败时按日志回滚，后续迁移也会处理残留日志。详见 [数据生命周期](DataLifecycle.md)。

## 安装与发布

安装器位于 [installer](../installer/)，安装登记和快捷方式由 AppInstallService、InstallRegistration、InstallShortcutService 协调。安装版固定使用系统数据，解压副本按可写条件支持便携模式。

版本来自 Version.cs。发行标签必须与其一致。GitHub 工作流构建并上传 Setup EXE。发布失败后的草稿恢复和预发布转正条件见 [构建与发布](../.github/BUILDING.md)。

修改更新流程时检查普通更新、同版本修复、下载失败、进程退出失败、安装版和便携版路径。自动覆盖范围见 [测试矩阵](../Test/COVERAGE.md)。

## 更新事务

[UpdateTransaction](../Components/updater.main/UpdateTransaction.cs) 在安装目录下准备暂存和备份目录。解压完成后读取上一版文件清单，确定需要替换或移除的文件。

1. 取得更新目录的独占使用权。
2. 将新文件解压到暂存目录，确认存在主程序。
3. 将旧文件移入备份目录，逐步记录 journal.json。
4. 安装新文件，更新文件清单。
5. 标记提交成功后清理备份。

失败时根据日志删除已安装的新文件并恢复备份。下次更新发现未完成的备份时先尝试恢复。恢复失败时应保留备份供排查。便携数据和 storage.mode 不属于应用载荷。

测试应覆盖解压失败、备份中断、文件替换失败、恢复失败和重复执行。相关检查见 [测试覆盖](../Test/COVERAGE.md)。

