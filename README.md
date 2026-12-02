# WowType Windows

基于 [Gloridust/WowType](https://github.com/Gloridust/WowType) 的 Windows 10/11 x64 原生输入法完善版。上游已经采用 Rust `core` / `voice` 与平台外壳架构，并包含 Windows TSF 预览；本仓在此基础上完善 Windows 构建、安装、界面和兼容性，保留 Linux Fcitx5 与 macOS IMK 源码。

基于上游提交 [`16e5327590e7bbd71d97974bc8b2baf8e766a64e`](https://github.com/Gloridust/WowType/tree/16e5327590e7bbd71d97974bc8b2baf8e766a64e)。原作者、贡献者与第三方数据的归属不变。原版介绍见 [README.upstream.md](README.upstream.md)，功能差异见 [WINDOWS_PORT_CHANGES.md](WINDOWS_PORT_CHANGES.md)。本仓不是上游官方发布。

## 安装

从 [Releases](https://github.com/kaneki649717/WowType-Windows/releases) 下载 Windows x64 安装器，核对发布说明中的 SHA-256 后运行。程序使用 MSVC ABI 和静态 CRT，不依赖 WSL，不要求另装 Visual C++ 运行库；当前二进制未签名。

安装后用 `Win + 空格` 切换到 WowType，输入 `nihao` 并按空格应上屏“你好”。设置程序为安装目录内的 `wowtype-settings.exe`，配置为 `%LOCALAPPDATA%\WowType\wowtype.conf`。详见 [配置](docs/CONFIG.md) 和 [Windows 说明](docs/WINDOWS.md)。

覆盖安装不能强制替换应用已经加载的 DLL。先保存工作并正常退出使用旧版 WowType 的应用，再在新开的应用中验证；不要让旧、新 DLL 同时写入同一学习目录。文件锁和安装失败按安装器诊断处理。

## Windows 改进

- TSF 异步编辑按上下文和代次隔离，补充失败、焦点及布局生命周期守卫。
- 加固 Unicode、扫描码、扩展键、DPI、候选定位和不抢焦点行为。
- 候选配色跟随主题和强调色，改善留白、对齐及动画；增加候选间距、正文/序号独立字号、同步圆角和序号句点开关。
- 文字按独立槽位适配，避免相邻候选把整排字号拉小。
- 精确拼音下按个人热度提升字词，支持合规的姓名确认、跨进程增量学习、后台保存、撤销及忘词屏障。
- 提供原生安装/卸载、载荷校验和诊断工具。

语音、翻译、剪贴板同步等能力已有上游实现。可选语音模型、腾讯整句模型和翻译 GGUF 不随本体分发，需按提供方许可另行获取。

## Docker 构建

在用于存放项目的父目录运行以下命令；已有 `WowType` 源码目录时跳过 clone：

```powershell
git clone https://github.com/kaneki649717/WowType-Windows.git WowType
docker build -t wowtype-cross -f .\WowType\windows\Dockerfile.cross .\WowType
docker run --rm --init --mount type=bind,source=$((Get-Location).Path),target=/workspace wowtype-cross bash /workspace/WowType/windows/build-docker.sh
```

入口为 [Dockerfile.cross](windows/Dockerfile.cross) 和 [build-docker.sh](windows/build-docker.sh)，包含 Rust/cargo-xwin、clang-cl/lld-link、Windows SDK/CRT、CMake/Ninja 和 NSIS。发布产物输出到挂载目录的 `dist/windows`。

Linux 测试、portable 契约、交叉编译与 PE 静态检查不能代替真实 Windows 验收。TSF/COM、DirectWrite、WASAPI、Windows Search/Win+R、多屏 DPI、动画和麦克风需要在 Windows 实机测试；不能仅凭编译成功保证所有应用兼容。可选模型或在线服务缺失时，相应推理和服务测试不构成已验证证据。

## 许可证

代码沿用上游 **MIT OR Apache-2.0** 双许可证，见 [LICENSE-MIT](LICENSE-MIT) 和 [LICENSE-APACHE](LICENSE-APACHE)。词库、模型与第三方材料不统一适用代码双许可：rime-ice 为 GPL-3.0、五笔为 LGPL-3.0、自训语言模型为 CC BY-SA 4.0，其他来源及许可见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
