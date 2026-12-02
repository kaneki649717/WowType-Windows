#pragma once

// 一个进程一份的东西：引擎（词库、语言模型、学习数据）、设置、翻译器。和 macOS 的 AppState 对应。
//
// TSF 的文本服务是装进每个应用进程里的 DLL，一个界面线程一个实例（资源管理器每个窗口一个线程）。
// 引擎一个进程只载一份，几个线程共用：用 mutex() 把对引擎和会话的调用串起来（核心不承诺同一个引擎句柄
// 能在几个线程里同时用，见 docs/ABI.md「线程」）。
//
// 数据放在哪：
//   安装目录（DLL 旁边的 data\）  lexicon.tsv、english.txt、words.lm、s2t.tsv、wubi86.tsv、nnlm.bin（安装包带的）
//   %LOCALAPPDATA%\WowType\        wowtype.conf、learning.v1.json（学习主存储）、user.tsv/history.tsv（兼容导出）、
//                                   custom.tsv、emoji-recent.txt、translate.key、
//                                   words.domain.lm、wetype\nlrgpt2_nnlm.bin、models\、llama\、wowtype.log
//   （测试时 WOWTYPE_DATA_DIR 可以换数据目录，和 macOS 一样）

#include <windows.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <optional>
#include <string>
#include <thread>

#include "../common/config.h"
#include "../common/voice.h"
#include "wowtype_core.h"

namespace wowtype::tsf {

class EngineHost {
public:
    static EngineHost &instance();

    /// 调引擎、会话前拿着（递归锁：同一线程里的回调可以再拿）。
    std::recursive_mutex &mutex() { return mutex_; }

    /// 第一次用时在后台载入词库（几十 MB，不卡住应用）；载入好之前 engine() 是 nullptr。
    void ensureLoading();
    WowtypeEngineHandle *engine() const { return engine_.load(); }

    /// 看看设置文件、自定义词改了没有，并只在内存里接收核心后台合并的学习结果；学习文件不在这里读写。
    void checkForChanges();
    const Config &config() const { return config_; }
    uint64_t configGeneration() const { return configGeneration_; }

    /// 语音输入（一个进程一个，麦克风也只开一个）：模型放在数据目录的 wtlocal\。
    VoiceInput &voice() { return voice_; }
    std::wstring voiceModelDir() const { return dataDir() + L"\\wtlocal"; }

    /// 互译的翻译器（设置里第一次打开 Translate 时建，之后一直留着，所有输入框共用）。
    WowtypeTranslator *translator() const { return translator_; }

    /// 上屏、忘词后只通知核心后台存储；quiet/max-delay、跨进程合并和失败重试由核心 worker 负责。
    void didCommit();
    void didForget();
    /// 只请求后台保存，不等待磁盘；TSF 停用时也不 join 或同步 flush。
    /// 宿主立即崩溃、强杀或断电时，最后尚未落盘的学习仍可能丢失。
    void save();

    /// 检查更新（设置里 CheckUpdate 开着时，和 macOS 一样）：切到输入法时最多一小时看一次，上次查过一天了才在后台
    /// 问 GitHub，结果记在数据目录的 update-state（设置窗口也读写它）。
    void checkUpdateIfDue();
    /// 发布页上有比现在装的新的版本：返回版本号（任务栏菜单多一项「有新版本…」）。
    std::optional<std::string> availableUpdate();

    /// 剪贴板历史（设置里 ClipboardHistory 开着时）：看一眼系统剪贴板，有新的交给核心。
    void sampleClipboard();

    /// 打字统计（设置里 TypingStats 开着时，默认关）：只在本机按天记计数，不记打的内容。
    /// code 是扫描码（扩展键或上 0xE000）；密码框里的不算。统计关着时什么都不做。
    void recordKey(uint32_t code, bool sensitive);
    void recordCommit(const std::string &text, const std::string &source, const std::string &scheme, int index,
                      bool sensitive);
    /// 把攒着的统计交给核心的写文件线程（失焦时），不等它写。
    void flushStats();

    std::wstring dataDir() const;
    std::wstring configPath() const { return dataDir() + L"\\wowtype.conf"; }
    /// 安装包里的数据文件；不在是空串。
    std::wstring resource(const wchar_t *name) const;

private:
    EngineHost() = default;
    void loadConfig();
    void applyEngineSettings(WowtypeEngineHandle *engine);
    void applyTranslateSettings();
    bool startLearning(WowtypeEngineHandle *engine);
    void logLearningError(const wchar_t *operation);
    WowtypeEngineHandle *makeEngine();
    std::wstring lexiconPath() const;

    std::recursive_mutex mutex_;
    std::atomic<WowtypeEngineHandle *> engine_{nullptr};
    bool loading_ = false;
    Config config_;
    uint64_t configGeneration_ = 0;
    FILETIME configStamp_{};
    FILETIME customStamp_{};
    bool conversionLoaded_ = false;
    bool wubiLoaded_ = false;
    WowtypeTranslator *translator_ = nullptr;
    WowtypeStats *stats_ = nullptr;
    VoiceInput voice_;
    std::string learningDataDir_;
    bool learningStarted_ = false;
    ULONGLONG nextLearningStart_ = 0;
    ULONGLONG nextLearningErrorLog_ = 0;
    bool updateChecking_ = false;
    ULONGLONG nextUpdateLook_ = 0;
    DWORD clipboardSequence_ = 0;
    std::string lastClipboard_;
};

/// 文件的修改时间；不在时全 0。
FILETIME fileStamp(const std::wstring &path);
bool fileExists(const std::wstring &path);

} // namespace wowtype::tsf
