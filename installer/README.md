<p align="right"><strong>简体中文</strong> · <a href=".github/readme_res/README.en.md">English</a></p>

# EricSoftInstaller

EricSoftInstaller 用一份 YAML 配置把 Windows 应用打包成单个 Setup EXE，支持图形和静默安装、原地升级、修复及卸载。完整安装会登记到 Windows 的已安装应用列表，并部署配套卸载器。安装包也可以开启只解压模式。

安装器采用原生 C++ / Win32 实现，提供 WinUI 3 风格界面。安装器本体使用 Windows 自带组件，运行时无需额外预装 WPF、.NET、Windows App SDK 或 VC++ Redistributable。应用载荷的运行要求由宿主项目决定。

## 接入和打包

1. 将源码放入宿主项目的 `installer` 目录，使构建脚本位于 `installer\build-setup.ps1`。保留构建脚本、配置、许可文件和 `native` 目录的相对位置。以下示例对应 `main` 分支，使用发行版时请参考对应标签的 README。[下载当前源码](https://github.com/EricZhang233/EricSoftInstaller/archive/refs/heads/main.zip) · [发行版本](https://github.com/EricZhang233/EricSoftInstaller/releases)
2. 在 `installer.yaml` 填写 `productName`、`productId` 和 `mainExecutable`。建议保留双语注释，直接在已有键下填写或替换值。列表或映射可将 `[]` 或 `{}` 换成缩进条目。应用升级时沿用同一 `productId`、主程序文件名和安装范围。 [配置模板](installer.yaml)
3. 准备能直接运行的应用目录或 ZIP。把主程序和 `companionExecutables` 中列出的辅助 EXE 放在载荷根目录。构建须使用 Windows 上的 PowerShell 7.3 或更新版本，并安装 Visual Studio C++ 工具和 Windows SDK。`architecture` 选择 x64、x86 或 ARM64，工具链和载荷须与目标架构兼容。

以下示例的主程序位于 `dist\app\SampleApp.exe`。`publisher` 和 `version` 是可选项，后续示例沿用这里的产品信息。

```yaml
productName: 'Sample App'
productId: 'Example.SampleApp'
mainExecutable: 'SampleApp.exe'
publisher: 'Example Software'
version: '1.2.3'
```

在宿主项目根目录执行以下命令，生成 `dist\SampleApp_Setup_1.2.3.exe`。

```powershell
pwsh -NoProfile -File .\installer\build-setup.ps1 -Config .\installer\installer.yaml -PayloadPath .\dist\app
```

| 构建参数 | 用途 |
| --- | --- |
| `-PayloadPath` | 正式构建必填。传应用目录或 ZIP。 |
| `-Config` | 传 YAML 路径，默认读取当前工作目录的 `installer.yaml`。 |
| `-DestinationPath` | 指定输出 EXE。传入载荷时，输出路径须在载荷之外。Setup 默认在载荷旁生成 `<主程序文件名去掉扩展名>_Setup_<版本>.exe`，`version` 留空时省略版本后缀。 |
| `-SignCertificateThumbprint` | 用 40 个十六进制字符的证书指纹选择 `Cert:\CurrentUser\My` 中的签名证书。Setup 构建先签内嵌卸载器，再签成品。Demo 构建签预览 EXE。两种构建都会验签。 |
| `-TimestampUrl` | Authenticode RFC 3161 时间戳服务。 |
| `-VerifyRecovery` | 构建当前用户安装包时运行原生生命周期和中断恢复测试。 |
| `-DemoMode` | 构建独立页面预览程序。默认文件名使用 `_Demo`，并沿用 Setup 的版本后缀规则。省略 `-PayloadPath` 时输出到当前目录。 |

构建参数中的相对路径以当前工作目录为基准。`-PayloadPath` 和 `-DestinationPath` 可使用路径占位符，`-Config` 接收实际的 YAML 路径。YAML 内的 `icon`、`homeFile`、`eulaFile` 和 `customFile` 使用配置文件所在目录下的相对路径。

正式构建会检查主程序、`companionExecutables` 和 `requiredPayloadFiles` 是否存在。载荷命中 `excludedPayloadPatterns` 时构建失败，可先在应用的打包步骤清理匹配项。载荷上限为 100,000 个 ZIP 条目、单文件 4 GiB、解压后总计 8 GiB。

Setup 使用 Windows 压缩 API 解包。构建脚本会校验 YamlDotNet 依赖包的摘要。离线构建时，将 `yamldotnet.18.1.2.nupkg` 放在 NuGet 缓存下的 `yamldotnet\18.1.2\` 中。缓存根目录取 `$env:NUGET_PACKAGES`，默认是用户目录下的 `.nuget\packages\`。YamlDotNet 只在构建时解析配置。[YamlDotNet 18.1.2](https://www.nuget.org/packages/YamlDotNet/18.1.2)

构建签名需要 Windows SDK 的 SignTool 和可访问的证书私钥。构建会把签名证书的 SHA-256 指纹加入安装器的信任列表。用 `trustedPublisherSha256` 指定额外的证书时，每项填写 64 个十六进制字符。Setup 请求自动提权前会检查签名和证书指纹。测试未签名的整机安装包时，从已提升权限的终端启动。

## 版本

`version` 是应用对外版本，用于 Setup 和卸载器的版本资源、Windows 已安装应用登记和升级比较。可留空或直接填写 `'1.2.3'`、`'1.2.3.4'`。每段数字为 0–65535。也可从宿主项目的版本文件读取。

```yaml
version:
  file: '../src/Version.cpp'
  field: Version
```

在宿主项目的 `src/Version.cpp` 中使用数字版本字符串。

```cpp
constexpr char Version[] = "1.2.3";
```

也支持 `.cs` 中的 `const string`，或 `.csproj` 和 `.props` 中的 XML 属性。省略 `field` 时读取 `Version`。所选字段须有且仅有一条符合格式的声明。

```yaml
version:
  file: '../dist/app/{mainExecutable}'
```

`.exe` 优先读取数字产品版本，无法取得时读取数字文件版本。可用 `field: ProductVersion` 或 `field: FileVersion` 指定字段。以上相对路径以 `installer.yaml` 所在目录为基准，构建读到的应用版本可通过 `{version}` 引用。

ESI 的发行版本由 `esi::Version` 管理。发行标签使用 `v<版本>`，例如 `v1.0.0`。构建时将此版本写入 Setup、卸载器和 Demo 的 `ESIVersion` 资源字段，安装和卸载日志也会记录该版本。 [引擎版本源码](esi-version.cpp)

## 路径、范围与数据

`defaultInstallSubdirectory` 以花括号内的模式决定安装范围，默认使用 `{AppData}`。模式后可直接接 `\` 和子路径，YAML 中请用单引号包住整个值。仅填写模式时，`<应用目录名>` 来自 `installDirectoryName`，留空则取 `productId`。

| 模式 | 只写模式时的默认目录 | 登记和快捷方式 |
| --- | --- | --- |
| `{AppData}` | `%LocalAppData%\<应用目录名>` | 当前用户的 `HKCU`、桌面和开始菜单 |
| `{UserPrograms}` | `%LocalAppData%\Programs\<应用目录名>` | 当前用户的 `HKCU`、桌面和开始菜单 |
| `{ProgramFiles}` | 对应架构的 `Program Files\<应用目录名>` | `HKLM`、公共桌面和公共开始菜单 |

`'{AppData}\Sample App'` 对应 `%LocalAppData%\Sample App`，`'{UserPrograms}\Sample App'` 对应 `%LocalAppData%\Programs\Sample App`。首次安装和解压时，`appendInstallDirectoryName` 默认开启。若 `installDirectoryName` 为 `Sample App`，选择 `C:\Apps` 后使用 `C:\Apps\Sample App`。选中的目标已以 `Sample App` 结尾，或就是配置的完整默认目录时，直接使用该路径。需要把手选路径或 `--directory` 的值用作最终目录时，将 `appendInstallDirectoryName` 设为 `false`。

路径占位符在打包时展开。可引用 `{publisher}`、`{productName}`（也可写 `{product}`）、`{productId}`、`{version}`、`{architecture}`、`{mainExecutable}`、`{uninstallerName}`、`{installDirectoryName}`、`{shortcutName}` 和 `{appUserModelId}`。引用的值须是有效的单段 Windows 路径名，例如引用 `{publisher}` 前须填写发布者名称。可互相引用的名称包括 `mainExecutable`、`uninstallerName`、`installDirectoryName`、`shortcutName` 和 `appUserModelId`，循环引用会导致构建失败。

文件、目录、注册表位置、载荷路径匹配规则和命令参数中的路径均可使用占位符。`excludedPayloadPatterns` 会把属性值按字面匹配，例如发布者名称里的方括号会按原字符匹配。单字符串的命令参数中，含空格的路径须用双引号包住。WinGet 清单脚本的安装包输入和清单输出路径也支持这些占位符。更新清单发布脚本可传 `-Config` 读取完整的产品属性。

```yaml
defaultInstallSubdirectory: '{AppData}\{publisher}\{productName}'
```

将这行加入前面的示例配置后，默认安装位置为 `%LocalAppData%\Example Software\Sample App`。

整机安装默认使用 Program Files，用户可选择其他卷或自定义目录。已登记的升级、修复和卸载沿用登记目录。更新包应沿用同一 `productId`、主程序文件名及安装范围。整机安装、升级和卸载需要管理员权限，静默调用也可能触发 UAC。 [Windows 安装上下文](https://learn.microsoft.com/en-us/windows/win32/msi/installation-context)

- **应用数据**由宿主创建。用 `dataLocations` 列出卸载时可清理的应用数据，默认是空列表。
- **安装目录内的数据**可通过 `protectedPaths` 声明需要保留的顶层文件或目录。载荷包含这些名称时构建失败。部署时，如果新载荷的文件路径与已有的非安装器管理文件冲突，安装或升级会停止并保留已有文件。

在确认页取消勾选「保留数据」或传入 `--remove-data` 时，卸载器会清理 `dataLocations`。目录项连同其内容一起清理，文件项删除指定文件。注册表路径须位于 `HKCU\Software` 或 `HKLM\Software` 下的应用专用键，可用 `value` 仅删除某个值。文件路径支持 `%ProgramData%`、`%LocalAppData%` 和 `%AppData%`，其中用户路径与 `HKCU` 按发起操作的用户解析。注册表可用 `view: 32` 或 `view: 64` 选择视图，省略时使用卸载器进程的默认视图。

按应用实际写入的位置填写。待清理的文件和目录须位于安装目录之外。以下配置假定示例应用将数据和缓存保存在 `%LocalAppData%\Example.SampleApp.Data`，并在 `Preferences` 键下写入 `RetrySeconds`。

```yaml
dataLocations:
  - type: directory
    path: '%LocalAppData%\{productId}.Data\data'
  - type: file
    path: '%LocalAppData%\{productId}.Data\cache.bin'
  - type: registry
    path: 'HKCU\Software\{publisher}\{productName}\Preferences'
    value: 'RetrySeconds'
```

## 调用 Setup

| 参数 | 用途 |
| --- | --- |
| `--quiet` | 静默执行。此范围内已有安装时，普通安装调用会转为升级并沿用登记目录。 |
| `--unattended` | 静默执行。操作需要提权时直接返回 740。 |
| `--log <路径>` | 将当前执行上下文的日志追加到指定文件。 |
| `--in-use <策略>` | 静默占用策略。支持 `force`、`close`、`fail` 和 `restart`。 |
| `--directory <路径>` | 指定安装或解压目标。与 `--update` 一起使用时，路径须匹配已登记的完整目录。 |
| `--update` | 静默升级同产品的已登记安装。缺少登记或路径不匹配时失败。 |
| `--repair` | 静默使用同版本 Setup 恢复文件和已登记的快捷方式，沿用组件选择和数据。 |
| `--restart-after-install` | 可与 `--quiet`、`--unattended` 或 `--update` 一起使用，在静默安装或升级成功后启动主程序。 |
| `--components <ID,...>` | 指定可选组件。用 `none` 只部署必需文件。 |
| `--uninstall --keep-data` 或 `--uninstall --remove-data` | 从 Setup 启动已登记的卸载器，等清理结束并返回退出码。 |
| `--sha256 <摘要>` | 在部署前校验整个 Setup EXE。摘要为 64 个十六进制字符，可带 `sha256:` 前缀。 |
| `--desktop` / `--no-desktop` | 新安装时指定是否创建桌面快捷方式。 |
| `--start-menu` / `--no-start-menu` | 新安装时指定是否创建开始菜单快捷方式。 |
| `--startup` / `--no-startup` | 设置是否注册登录自启，受 `startupScope` 和 `startupMode` 约束。 |
| `--extract` | 只解压载荷文件，可配合 `--quiet` 执行。 |
| `--help` | 在控制台显示帮助。 |

首次图形安装时，桌面和开始菜单快捷方式的初始值分别由 `defaultDesktopShortcut` 和 `defaultStartMenuShortcut` 决定。升级保留原有的开始菜单选项，并根据桌面快捷方式是否仍存在决定是否创建桌面快捷方式。修复按登记恢复快捷方式。

静默占用策略 `force` 是默认值。升级时会先请求应用退出，必要时结束确认可终止的占用进程。`close` 只请求正常退出，`fail` 直接返回占用错误，`restart` 在检测到占用时返回 1604，由调用方重启 Windows 后重试。

静默调用可通过进程退出码获取结果。`0` 表示成功，`1` 表示其他失败，`2` 表示 Setup SHA-256 格式错误或不匹配。常见的细分退出码包括 `32` 文件占用、`87` 参数无效、`112` 空间不足、`740` 需要管理员权限、`1223` 取消、`1604` 重启后重试，以及 `1605` 由 Setup 发起卸载时找不到对应安装登记。

### 登录自启

| `startupScope` | 注册范围 |
| --- | --- |
| `user` | 当前用户登录时启动，写入 `HKCU`。 |
| `system` | 任意用户登录时启动，写入 `HKLM` 的本机注册表视图。 |
| `off` | 默认关闭自启并隐藏复选框。 |

| `startupMode` | 选择 `user` 或 `system` 后的勾选规则 |
| --- | --- |
| `unchecked` | 默认值。复选框初始不勾选，可开启。 |
| `checked` | 默认勾选，可关闭。 |
| `required` | 强制勾选，禁止通过 `--no-startup` 关闭。 |

`startupExecutable` 可用部署目录内的相对路径、`{installDir}\...` 或外部应用的绝对 EXE 路径。省略目标或路径无效时隐藏复选框。将每个参数单独写入 `startupArguments`。其中的 `{installDir}` 会替换为最终部署目录，包含空格的参数也按单个参数传递。

展开后的自启命令须符合 Windows Run 项的 260 字符限制。[Microsoft Run 注册表项](https://learn.microsoft.com/windows/win32/setupapi/run-and-runonce-registry-keys)

以下示例假定 `SampleApp.exe` 支持 `--background` 和 `--settings <文件>`。

```yaml
startupScope: user
startupMode: checked
startupExecutable: '{mainExecutable}'
startupArguments:
  - '--background'
  - '--settings'
  - '{installDir}\settings.json'
```

载荷部署完成后，安装器向对应注册表根项下的 `Software\Microsoft\Windows\CurrentVersion\Run` 写入命令，值名取自 `startupValueName`。`system` 需要系统注册表写入权限，自启程序和安装事务目录须受文件权限保护。可选模式从实际注册表读取状态，升级时保留启用状态并按配置迁移。切到 `off` 或卸载时会清理安装器可识别的自启项。

### 版本变更与解压

安装包的 `allowSameVersion` 默认是 `true`，允许覆盖安装相同版本。`allowDowngrade` 默认是 `false`，禁止较低版本覆盖较高版本。两项均接受 `true` 或 `false`，省略、留空或格式无效时采用默认值。「版本变更」页并排显示已安装版本和目标版本。版本规则禁止继续时，界面会显示原因并禁用继续按钮，静默调用返回 `1`。

Setup 按数字逐段比较应用版本和 Windows 登记的版本。三段版本的第四段视为 `0`，例如 `1.2.3` 与 `1.2.3.0` 视为同一版本。首次安装或缺少可比较的应用版本时跳过比较。

`allowExtract` 控制图形界面、帮助和 CLI 的解压能力，默认开启。设为 `false` 后，传入 `--extract` 返回 `1`。解压只释放应用载荷，须选择独立目录，已有安装目录会被拒绝。重新解压到独立目录时，同名载荷文件会被替换。

## 组件、前置依赖和系统集成

安装会按载荷和受管理文件的备份大小检查可用空间。`minimumWindowsBuild` 可进一步限定最低系统版本。

`components` 每项声明 `id`、载荷根部的独立 `directory`、可选 `label` 和 `default`。`label` 默认使用组件 ID，`default` 默认是 `true`。启用组件选择后，升级沿用仍存在的已保存选项，也可通过图形向导或 `--components` 修改。取消选择会删除对应的受管理文件。

`prerequisites` 每项需要 `name` 和 `registryKey`，键位于 `HKLM\Software`。可用 `registryValue` 检查指定值是否存在。配置 `package` 时填写载荷内的 EXE 路径及其 `sha256`，并按需指定 `arguments`。检测到缺失的依赖且提供了安装包时，Setup 按配置顺序校验并执行安装包，重新检测成功后再部署应用。卸载保留这些依赖。

`fileAssociations` 将应用添加到指定扩展名的「打开方式」，`protocols` 注册指定的 URL scheme。文件或 URL 会作为参数传给主程序。 `registryValues` 写入 `Software\<productId>` 命名空间，每项指定相对 `key`、`name` 和字符串 `value`。

`services` 适用于整机安装。每项声明 `id`、部署目录内的 `executable`，可选 `arguments` 和 `start`（`manual` 或 `automatic`）。服务以 LocalService 运行，名称为 `<productId>.<id>`。注册服务前会检查可执行文件及其目录的访问权限，防止普通用户替换服务程序。自定义目录适用同一检查。

## 原生自定义页面

`homeFile`、`eulaFile` 和 `customFile` 接受相对于 `installer.yaml` 的 `.cpp` 文件路径。构建时将源码编译进 Setup 或 Demo EXE。路径留空、文件缺失或扩展名不匹配时使用标准流程。提供源码时，编译或入口定义有误会报告构建错误。

### 首页内容区

`homeFile` 包含 [InstallerPage.h](native/setup/InstallerPage.h)，并定义 `void setup::DrawHomePage(const setup::InstallerHomeContext&)`。在 `context.content` 中创建 Win32 控件，可读取 `context.dpi` 调整尺寸，并使用 `context.font`。标题、版本和底部操作由安装器绘制，首页只需要绘制回调。留空时显示原有的欢迎或已安装提示。

`showHomeIcon` 默认开启。设为 `false` 时隐藏 Setup 首页标题右侧的 ICO，`icon` 仍作为 EXE 和窗口图标使用。Setup、卸载器和 Demo 共用 `icon`。留空、缺失或格式无效时，优先嵌入 Windows Installer（`msiexec.exe`）的完整图标资源组，保留系统提供的尺寸和色深。

### EULA 和 Custom

- `eulaFile` 定义 `setup::EulaPage`，在图形安装、升级或解压的第二页显示。确认方式由页面源码决定，使用标准「下一步」。
- `customFile` 定义 `setup::CustomPage`。图形安装或升级成功后先显示结果，点击「下一步」进入 Custom。设 `showCustomAfterExtract: true` 时，图形解压成功后也可以从结果页进入 Custom。完成后返回结果页，安装或升级可打开应用和目录，解压可打开目录。

源文件包含 `InstallerPage.h`，各自定义一个 `const setup::InstallerPage` 对象。构造参数依次为 `draw`、`canContinue`、可选的 `onContinue` 和可选的 `title`。这些入口和首页绘制函数可以定义在同一个源文件中。

| 回调 | 行为 |
| --- | --- |
| `draw` | 在 `context.content` 中创建和布局 Win32 控件。用 `GetClientRect` 取得可用区域，可使用 `context.dpi` 和 `context.font` 沿用安装器缩放和字体。 |
| `canContinue` | 根据页面状态返回是否允许「下一步」。页面创建后、收到控件通知时和翻页前都会调用。返回 `false` 会禁用按钮。 |
| `onContinue` | 可选。`canContinue` 返回 `true` 且用户点击「下一步」后执行，可保存用户选择。 |
| `title` | 可选。由 C++ 返回页面标题 `const wchar_t*`。省略回调或返回空值、空字符串或纯空白时，使用本地化预置标题。 |

EULA 的预置标题是「最终用户许可协议」，Custom 的预置标题是「自定义页面」。可在 `text` 的语言区覆盖 `Installer_EulaTitle` 和 `Installer_CustomTitle`。Setup 和 Demo 使用相同规则。

页面代码主动改变控件状态后，可调用 `context.RefreshNavigation()` 请求重新判断。返回或系统外观变化可能重建页面，需要保留的输入应存放在控件之外。`context.installDirectory` 在回调期间有效，EULA 页显示时可能还未选定最终路径，Custom 页接收已经部署的目标路径。静默调用跳过两页。

## 接入应用内更新

宿主负责发现版本、下载 Setup EXE 并在启动前验证摘要。以下示例假定 `$setupPath` 是下载好的 Setup 完整路径，`$expectedSha256` 来自已经验证签名的更新清单。`--update` 根据同一 `productId` 和安装范围查找登记路径。宿主保存状态并启动 Setup 后应立即有序退出，避免占用待替换的文件。

```powershell
if ((Get-FileHash -LiteralPath $setupPath -Algorithm SHA256).Hash -ne $expectedSha256) {
    throw 'Setup SHA-256 mismatch.'
}
Start-Process -FilePath $setupPath -ArgumentList @(
    '--unattended', '--update', '--in-use', 'close',
    '--sha256', $expectedSha256, '--restart-after-install'
)
```

`--sha256` 让 Setup 在部署前再次验证整个 EXE。宿主需要在成功后打开主程序时传入 `--restart-after-install`，这项选择由每次调用决定。启动失败会写入日志，安装结果仍为成功。整机更新使用示例中的 `--unattended` 时，调用进程必须已经具备所需权限。需要允许 Setup 发起 UAC 时，将 `--unattended` 改为 `--quiet`。

静默升级采用 `close` 或 `force` 时，Setup 会请求安装目录中的主程序退出，并等待配置的辅助程序结束。主程序可以实现 `shutdownPipeName` 和 `shutdownPipeCommand` 对应的管道协议，接收 UTF-8 关停命令。Setup 也会向主窗口发送关闭请求。

`Update.ps1` 可为已签名的 Setup 生成 JSON 更新清单和分离的 `.p7s` 签名。消费端始终验证清单签名和产品标识，传入 `-Apply` 且找到新版时才下载 Setup、校验其签名、版本和 SHA-256，并执行升级。`New-WinGetManifest.ps1` 用发布者、Setup 版本、HTTPS 下载地址及应用自己的许可证生成单文件 WinGet 清单。

## 卸载

在 Windows 的已安装应用列表启动卸载，也可直接运行安装目录内的 `uninstallerName`（默认 `Uninstall.exe`）。直接发起静默卸载时，选择 `--keep-data` 或 `--remove-data`。`defaultKeepData` 控制图形卸载选项的初始值，也用于登记给 Windows 的静默卸载命令。

配置多条 `dataLocations` 时，确认页和结果页都从「应用数据位置」标题下一行列出全部位置。卸载结果同时显示程序目录和应用数据位置，保留或删除数据时均显示两项。空列表显示「未配置」。

自动化可在宿主项目根目录用相同产品和安装范围的 Setup 发起卸载，并等待卸载工作进程的结果。

```powershell
$setup = Start-Process -FilePath '.\dist\SampleApp_Setup_1.2.3.exe' -PassThru -ArgumentList @(
    '--uninstall', '--keep-data', '--unattended'
)
$setup.WaitForExit()
if ($setup.ExitCode -ne 0) {
    throw "Uninstall failed with exit code $($setup.ExitCode)."
}
```

需清理应用数据时改传 `--remove-data`。直接启动已安装的卸载器时，原进程交接给工作进程后就会退出。

## 安装后与卸载后动作

在 `installer.yaml` 中分别配置 `postInstallCommand` / `postInstallMode` 和 `postUninstallCommand` / `postUninstallMode`。安装后动作适用于安装和升级。两种动作都在对应操作成功后异步启动，启动失败会写入日志，操作结果仍为成功。

| 模式 | 图形确认页 | 静默执行 |
| --- | --- | --- |
| `disabled` | 隐藏复选框 | 跳过动作 |
| `unchecked` | 默认不勾选，可更改 | 跳过动作 |
| `checked` | 默认勾选，可更改 | 执行动作 |
| `required` | 始终勾选，无法更改 | 执行动作 |

命令留空或省略时禁用该动作。配置命令并省略模式时使用 `required`，兼容仅配置 `postUninstallCommand` 的旧安装包。可在 `text` 的语言区分别设置两个复选框的显示名称，留空时使用内置名称。

```yaml
postInstallCommand: '"{installDir}\{mainExecutable}" --welcome'
postInstallMode: checked
postUninstallCommand: '"C:\Program Files\Example Software\Maintenance\Cleanup.exe"'
postUninstallMode: unchecked
text:
  zh-CN:
    Installer_PostInstallFriendlyName: "打开欢迎指南"
    Installer_PostUninstallFriendlyName: "运行维护工具"
  en:
    Installer_PostInstallFriendlyName: "Open the welcome guide"
    Installer_PostUninstallFriendlyName: "Run the maintenance tool"
```

命令支持 Windows 系统目录中的程序名、可执行文件的绝对路径和 `{installDir}\...`。可执行文件路径中的环境变量会展开，路径和参数中的 `{installDir}` 使用实际安装目录。卸载后命令应指向清理完成后仍存在的程序。安装后动作继承发起安装的 Setup 的权限，卸载后动作继承卸载工作进程的权限。两者都从可执行文件所在目录启动。

安装确认页的快捷方式、自启和安装后动作与卸载确认页的保留数据、卸载后动作，均按可用宽度排列。当前行放不下时整项换行。

## 文件占用处理

图形升级或卸载检测到占用时，会把程序和文件路径合并显示在一个可滚动的「占用项」列表中。选择「取消」可中止操作，「重试」会重新扫描，适合手动结束程序后使用。「解除占用并继续」会对确认可结束的进程按 PID 执行 `taskkill /F`，然后重新检查。需要管理员权限时会出现 Windows UAC 提示。没有占用时会跳过该页。

静默升级和卸载按 `--in-use` 指定的策略处理占用。待替换或删除的文件发生共享冲突时，安装器通过 Windows Restart Manager 确认占用进程。

## 安装包信息

在安装器或卸载器首页，点击左下角的圆形 `i` 打开信息页。再次点击返回首页。

| 区域 | 内容 |
| --- | --- |
| Installer 内部信息 | EricSoftInstaller 的说明、内部版本和项目主页。 |
| App 信息 | 应用名称、产品标识、对外版本、发布者、架构和主程序。 |
| App 安装配置 | 安装范围、目录、快捷方式、自启、系统集成、安装后命令和勾选规则。 |
| App 卸载配置 | 卸载程序、默认保留数据选项、数据位置、受保护的路径、卸载后命令和勾选规则。 |

已安装的应用优先显示登记目录。尚未安装时，信息页使用包内的目录配置。省略目录配置时，目录行显示默认值，依赖实际部署目录的字段保留 `{installDir}`。

## 语言、日志与恢复

安装器和卸载器的内置文案来自 [text.yaml](text.yaml)。宿主可在 `installer.yaml` 的 `text` 中按语言覆盖所需文案。省略的字段使用内置文案，可隐藏的字段显式留空时不显示。文案先匹配 Windows 界面语言和同语种，再使用英语。`{product}` 和 `{publisher}` 会替换为产品信息。

普通进程的日志位于系统临时目录的 `<tempSubdirectory>\setup\<进程 ID>.log`。管理员进程默认写入 `Program Files\EricSoftInstaller-Logs\<产品 ID>`。跨提权时按各执行上下文分别查看日志。

安装、升级或卸载中断后，重新运行同产品、同安装范围的 Setup，或重新运行仍可用的卸载器。检测到中断事务时会先回滚未提交的更改，或完成已提交操作的清理。恢复后应用仍在且需要卸载时，重新发起卸载。排查恢复失败时保留安装目录和日志。

## 交付前验证

- 用 [Demo 页面预览](#demo-页面预览) 逐页检查当前配置的布局、翻译和控件状态。
- 用默认快捷方式设置和当前用户安装范围构建，并在命令末尾加 `-VerifyRecovery`，运行原生安装生命周期和异常中断恢复测试。测试使用临时目录和隔离的当前用户注册表分支。
- 在目标 Windows 版本和架构上，用实际载荷测试首次安装、升级、卸载、快捷方式和已安装应用登记。用自定义目录重复验证整机生命周期。整机卸载的工作进程使用受保护的临时目录。交付前用标准账户验证 UAC、共享快捷方式和 `HKLM` 登记。
- 验证路径补全开关、解压模式、同版本安装和降级规则。启用 C++ 页面时，检查允许继续及拒绝继续两种状态。
- 验证应用关停和可选重启，并分别传入正确、错误的 SHA-256。若对 Setup 做了签名或其他后处理，对最终 EXE 重新生成摘要并复跑部署。
- 在专用测试目录中验证卸载时保留和删除数据的结果，并检查两种动作在图形和静默模式中的勾选行为。

### Demo 页面预览

用与正式安装包相同的 YAML 构建独立预览 EXE。Demo 使用配置中的产品信息、图标、翻译、组件、数据位置、动作名称和原生自定义页面。构建时可以省略 `-PayloadPath`，生成的 Demo 只包含预览程序和资源。如果 `version` 从文件读取，仍需提供配置引用的文件。

```powershell
pwsh -NoProfile -File .\installer\build-setup.ps1 -DemoMode -Config .\installer\installer.yaml
```

打开生成的 Demo EXE 后，从左上角的浮窗选择初次安装、升级、同版本安装、降级、只解压或卸载。勾选「使用导航按钮翻页」时，用浮窗的「上一页」「下一页」遍历所选模式。取消勾选后，可用安装器本身的按钮和选项体验向导流程。切换选项或模式都会回到所选模式的首页，并恢复默认选择。拖动浮窗标题栏可以整组移动导航控件。

Demo 使用模拟的安装记录、占用报告和执行结果，覆盖首页、安装包信息、EULA、目录、组件、确认、进度、占用、结果、Custom 和结束页面。进度和结果包括进行中、正在取消、成功、失败和已取消。同版本和降级确认页按真实配置显示是否允许继续。未配置 EULA 或 Custom 时，对应页会显示提示。

交互模式模拟进度、占用处理和结果。关闭结果页可返回模拟流程的首页。Demo 的内置操作只更新界面状态，打开目录、打开应用和项目链接按钮均仅供预览。自定义页的「下一步」使用模拟状态，`canContinue` 和 `onContinue` 由正式 Setup 调用。宿主可用 `SETUP_DEMO` 将自定义控件的事件处理限制在本地界面。Demo 只通过构建开关选择。

## 许可证

安装器模板采用 MIT 许可证。复制或修改模板时请保留版权声明和许可证文本。构建脚本会把模板的许可证嵌入 Setup、卸载器和 Demo。[MIT 许可证](LICENSE)

使用MIT仅为了让闭源应用也能接入此安装器，请尽量不要二改此Installer，如有功能建议或需求，我们期待您的反馈和Issue。我们需要您的共建以让此项目更好。[提交 Issue](https://github.com/EricZhang233/EricSoftInstaller/issues)

如果修改了安装器，欢迎将全部改动通过 Pull Request 同步到上游仓库。 [提交 Pull Request](https://github.com/EricZhang233/EricSoftInstaller/pulls)
