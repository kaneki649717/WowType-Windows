# 上游归属与第三方许可

本仓衍生自 [Gloridust/WowType](https://github.com/Gloridust/WowType)，基准提交为 [`16e5327590e7bbd71d97974bc8b2baf8e766a64e`](https://github.com/Gloridust/WowType/tree/16e5327590e7bbd71d97974bc8b2baf8e766a64e)。[README.upstream.md](README.upstream.md) 原样保留其介绍和致谢；本次修改见 [WINDOWS_PORT_CHANGES.md](WINDOWS_PORT_CHANGES.md)。原作者、贡献者和数据提供者归属不变。

## 代码许可

上游 `core/Cargo.toml` 声明 `license = "MIT OR Apache-2.0"`，README 亦写明代码采用 MIT 或 Apache-2.0 双许可证，任选其一。基准提交根目录未附两者完整文本，本仓补充 [LICENSE-MIT](LICENSE-MIT)、[LICENSE-APACHE](LICENSE-APACHE) 配合原声明；不是替原作者另行授权，也不改已有文件的版权或不同许可标记。

代码双许可证不能套给安装包中所有数据、模型、SDK 或 Docker 组件。文件、依赖包、工具链及系统组件自带的许可和通知仍需保留；SDK / CRT 与专有模型还受提供方条款约束。

## 随包数据

以下沿用上游 README 与数据目录的来源声明，不对第三方材料重新授权。

| 材料 | 来源及上游标注许可 | 仓库保留文件 | Windows 包中对应文件 |
|---|---|---|---|
| 拼音词库、英文表 | [rime-ice](https://github.com/iDvel/rime-ice)，GPL-3.0 | `dist/data/LICENSE`、`SOURCE.txt`、`VERSION`、`DATA-MANIFEST`，以及转换脚本 | `data/DATA-LICENSE`、`DATA-SOURCE.txt`、`DATA-VERSION`、`DATA-MANIFEST` |
| 语料词频 | [Tatoeba](https://tatoeba.org)，CC BY 2.0 FR，Tatoeba contributors；只有统计词频，不含句子 | `dist/data/SOURCE.txt`、`data/tatoeba-freq.tsv` 及生成脚本；逐句作者可在来源站点查阅 | `data/DATA-SOURCE.txt` |
| 五笔 86 表 | [rime-wubi](https://github.com/rime/rime-wubi)，LGPL-3.0；来源及作者含 ibus-table / 极点五笔，详见原说明 | `dist/data/WUBI-LICENSE`、`WUBI-AUTHORS`、`WUBI-SOURCE.txt`；GPL 主文本在 `dist/data/LICENSE` | `data/DATA-WUBI-LICENSE`、`DATA-WUBI-AUTHORS`、`DATA-WUBI-SOURCE.txt`、`DATA-LICENSE` |
| 简繁表 | [OpenCC](https://github.com/BYVoid/OpenCC)，Apache-2.0 | `core/data/OPENCC-LICENSE`、`s2t.tsv` | `data/OPENCC-LICENSE`、`s2t.tsv` |
| `words.lm`、WowType 自训 `nnlm.bin` | 上游标注 CC BY-SA 4.0；训练来源为 [LCCC](https://huggingface.co/datasets/thu-coai/lccc)（MIT）和中文维基百科（CC BY-SA 4.0） | `dist/data/SOURCE.txt`、`DATA-MANIFEST`、`docs/DATA.md` 和训练脚本 | `data/words.lm`、`nnlm.bin`、`DATA-SOURCE.txt` |
| 编译的 Emoji 关键词 | [Unicode CLDR](https://cldr.unicode.org/)，Unicode License v3 | 上游 README、数据及生成资料中的 Unicode 来源声明 | 编译于程序，来源许可不变 |

表格中省略目录前缀的连续文件名与该单元格首个路径位于同一目录。数据来源版本、校验值及转换步骤详见 SOURCE / MANIFEST，不应只复制数据而丢弃这些说明。

## 可选资源与致谢

- [rime_wanxiang](https://github.com/amzxyz/rime_wanxiang) 可选词库为 CC BY 4.0，不随默认本体；下载时保留该包元数据和许可。
- 微信输入法的离线语音模型、`wtlocal`、腾讯 `nlrgpt2_nnlm.bin` 和第三方翻译 GGUF 不随本体分发，不属于本仓代码双许可证可以重新授权的材料。获取 / 导入 / 下载需遵守提供方许可。WowType 自训 `nnlm.bin` 与腾讯模型不是同一文件。
- [Fcitx5](https://github.com/fcitx/fcitx5)、macOS InputMethodKit、Windows TSF 等框架及 [voicekey](https://github.com/J3n5en/voicekey) 等上游致谢继续保留。上游把微信输入法列为体验设计参照，不表示官方关系。
- Rust / C++ 依赖、Linux 发行版、工具链和 SDK 分别受其自身许可约束，不能将整个 Docker 环境标为 MIT / Apache 双许可。`Cargo.lock` 及各依赖包的许可说明应保留。

源码、二进制及随附数据分别适用各自材料的许可。SHA-256 用于完整性校验，不是发布者签名。本说明不能替代各来源的完整条款。
