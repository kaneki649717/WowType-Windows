# Windows 功能差异与构建边界

本仓基于 [Gloridust/WowType](https://github.com/Gloridust/WowType) 提交 [`16e5327590e7bbd71d97974bc8b2baf8e766a64e`](https://github.com/Gloridust/WowType/tree/16e5327590e7bbd71d97974bc8b2baf8e766a64e)。上游已有跨平台 Rust 核心、Linux/macOS 外壳和 Windows TSF 预览，本仓针对已有 Windows 实现完善加固，原作者和第三方归属不变。

## 构建与交付

- Linux Docker 内配置 Rust MSVC 目标、cargo-xwin、clang-cl/lld-link、Windows SDK/CRT、CMake/Ninja 和 NSIS，生成 x64 原生 DLL/EXE。
- CMake 支持交叉工具链和核心导入库路径；保留 Linux、macOS 源码及原 Windows 构建目标。
- 交付脚本检查必需资源、载荷路径、链接、SHA-256、AMD64、系统导入、资源与导出；ABI 1.22 的154个导出与 C header 精确匹配。
- 安装/卸载支持配置保留、载荷与注册验收、诊断和失败处理。

## TSF 与候选界面

- 异步编辑绑定上下文、激活代次和焦点会话，处理失败、取消和失效批次，避免延迟操作串入其他输入框。
- 加固同步回调重入、锁顺序、敏感输入状态和布局生命周期，减少焦点切换时的多余同步读取。
- 加强 UTF-8/UTF-16 代理对与码点边界、扫描码、扩展键和重复状态；使用线程 DPI 作用域及当前视图锚点定位，不全局改变宿主 DPI 模式。
- 候选配色使用 `SettingsTheme`/`SettingsAccent`；调整留白、对齐和页签显示，按状态更新渲染，提供显示、隐藏及提交的透明度/位移动画。
- 新增 `CandidateSpacing`、`CandidateTextFontSize`、`CandidateNumberFontSize`、`CandidateCornerRadius`、`CandidateNumberDot`；外框和高亮同步圆角，正文/序号/备注各按自己的槽位适配。

## 个人学习

完整精确拼音下，有效热度至少0.5的字词按30天半衰热度提前，精确手动自定义词优先；截断前召回个人精确词。简拼、纠错、模糊、补全等仍按原规则，不保证所有输入都按次数排序。

同轮完整拼音分段组成的不超过四字姓名，在30天内第二次有效确认后学习，不拼接跨输入框或分开上屏的文字。

`learning.v1.json` 以系统文件锁、增量与提交去重合并跨进程学习，后台自动保存和重试；撤销只退自己的增量，忘词屏障阻止旧事件复活。不存在权威文件时严格迁移旧TSV，之后TSV仅作兼容导出。每目录最多64个活动客户端、状态32MiB、每客户端3072条撤销账本；崩溃、强杀、断电或立即退出仍可能丢失未提交内容。不要让旧、新DLL同时写同一学习目录。

## 其他适配

模型和可选词库安装增加 staging、校验与安全替换；剪贴板写失败保留待重试内容；加固本地翻译子进程生命周期。语音、翻译、同步和更新本身并非本仓从零新增。专有语音/整句模型及第三方翻译GGUF不随本体分发。

## 验证边界与许可

测试入口包括 Rust workspace、Windows portable 契约、Linux配置契约、C ABI、MSVC交叉编译和PE/安装载荷静态检查。它们不能替代 Windows TSF/COM/DirectWrite/WASAPI、Win+R/Search、多屏DPI、动画和麦克风的实机验收，也不能证明缺失的私有模型或在线服务已经验证。二进制未签名。

构建方法见 [README](README.md)，配置见 [docs/CONFIG.md](docs/CONFIG.md)，Windows约束见 [docs/WINDOWS.md](docs/WINDOWS.md)。代码沿用上游 MIT OR Apache-2.0，数据及模型适用各自许可，见 [THIRD_PARTY_NOTICES.md](THIRD_PARTY_NOTICES.md)。
