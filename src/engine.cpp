// Пустой движок ArkWeb: всё — заглушки, кроме того, без чего ArkWeb не
// пойдёт дальше загрузки движка. Каждый вызов незаполненного метода
// виден в журнале (hilog | grep ArkWebWPE) — так видно, что и в каком
// порядке система вызывает.

#include <atomic>
#include <memory>
#include <string>

#include "nweb_stubs.h"

namespace OHOS::NWeb {
namespace {

constexpr const char* kVersion = "arkweb_wpe 0.1 (заглушки)";

// Уровень API ядра ArkWeb, который сообщаем системе. Система пишет его в
// журнал и сравнивает со своим (ARKWEB_CORE_API_LEVEL); пока — тот же
// уровень, что у системной стороны.
constexpr int kCoreApiLevel = 26;

class Preference : public NWebPreferenceStub {};

class Web : public NWebStub {
public:
    explicit Web(unsigned int id) : id_(id), preference_(std::make_shared<Preference>()) {}

    unsigned int GetWebId() override { return id_; }

    std::shared_ptr<NWebPreference> GetPreference() override { return preference_; }

    void SetNWebHandler(std::shared_ptr<NWebHandler> handler) override
    {
        ARKWEB_LOGI("вид %{public}u: получил NWebHandler", id_);
        handler_ = handler;
    }

    int Load(const std::string& url) override
    {
        ARKWEB_LOGI("вид %{public}u: Load %{public}s", id_, url.c_str());
        return 0;
    }

    void Resize(uint32_t width, uint32_t height, bool isKeyboard) override
    {
        ARKWEB_LOGI("вид %{public}u: Resize %{public}ux%{public}u", id_, width, height);
    }

private:
    unsigned int id_;
    std::shared_ptr<NWebPreference> preference_;
    std::shared_ptr<NWebHandler> handler_;
};

class Engine : public NWebEngineStub {
public:
    std::shared_ptr<NWeb> CreateNWeb(std::shared_ptr<NWebCreateInfo> info) override
    {
        unsigned int id = ++lastId_;
        if (info) {
            ARKWEB_LOGI("CreateNWeb: вид %{public}u, %{public}ux%{public}u", id, info->GetWidth(),
                info->GetHeight());
        } else {
            ARKWEB_LOGI("CreateNWeb: вид %{public}u, без описания", id);
        }
        return std::make_shared<Web>(id);
    }

    void InitializeWebEngine(std::shared_ptr<NWebEngineInitArgs> args) override
    {
        ARKWEB_LOGI("InitializeWebEngine");
        LogArgs(args);
    }

    void LibraryLoaded(std::shared_ptr<NWebEngineInitArgs> args, bool lazy) override
    {
        ARKWEB_LOGI("LibraryLoaded, lazy=%{public}d", lazy);
        LogArgs(args);
    }

    int GetArkWebCoreApiLevel() override { return kCoreApiLevel; }

    void SetArkWebRomApiLevel(int level) override
    {
        ARKWEB_LOGI("уровень API системной стороны: %{public}d", level);
    }

private:
    static void LogArgs(const std::shared_ptr<NWebEngineInitArgs>& args)
    {
        if (!args) {
            return;
        }
        for (const auto& arg : args->GetArgsToAdd()) {
            ARKWEB_LOGI("  довод: %{public}s", arg.c_str());
        }
    }

    std::atomic<unsigned int> lastId_ { 0 };
};

} // namespace

std::shared_ptr<NWebEngine> NWebEngine::GetInstance()
{
    static std::shared_ptr<NWebEngine> engine = [] {
        ARKWEB_LOGI("%{public}s: движок создан", kVersion);
        return std::make_shared<Engine>();
    }();
    return engine;
}

} // namespace OHOS::NWeb
