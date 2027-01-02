// Пустой движок ArkWeb: всё — заглушки, кроме того, без чего ArkWeb не
// пойдёт дальше загрузки движка. Каждый вызов незаполненного метода
// виден в журнале (hilog | grep ArkWebWPE) — так видно, что и в каком
// порядке система вызывает.

#include <atomic>
#include <cmath>
#include <algorithm>
#include <memory>
#include <map>
#include <mutex>
#include <functional>
#include <string>

#include "nweb_stubs.h"
#include "include/nweb_handler.h"
#include "include/nweb_find_callback.h"
#include "include/nweb_value_callback.h"
#include "include/nweb_web_message.h"
#include "wpe_adapter.h"

namespace OHOS::NWeb {
namespace {

constexpr const char* kVersion = "arkweb_wpe 0.1 (заглушки)";

// Уровень API ядра ArkWeb, который сообщаем системе. Система пишет его в
// журнал и сравнивает со своим (ARKWEB_CORE_API_LEVEL); пока — тот же
// уровень, что у системной стороны.
constexpr int kCoreApiLevel = 26;

class Preference : public NWebPreferenceStub {
public:
    // Called on the WPE thread when the view is created or destroyed.
    void Attach(ArkWpe* wpe)
    {
        wpe_ = wpe;
        if (wpe_) {
            ark_wpe_set_javascript(wpe_, javascript_);
            ark_wpe_set_user_agent(wpe_, userAgent_.c_str());
        }
    }

    void PutJavaScriptEnabled(bool flag) override
    {
        javascript_ = flag;
        ark_wpe_set_javascript(wpe_, flag);
    }

    void PutZoomingFunctionEnabled(bool enabled) override { zoomEnabled_ = enabled; }
    bool ZoomingfunctionEnabled() override { return zoomEnabled_; }

    bool IsJavaScriptAllowed() override { return javascript_; }

    void PutUserAgent(const std::string& ua) override
    {
        userAgent_ = ua;
        ark_wpe_set_user_agent(wpe_, userAgent_.c_str());
    }

    std::string UserAgent() override
    {
        const char* effective = ark_wpe_get_user_agent(wpe_);
        return effective ? effective : userAgent_;
    }

private:
    ArkWpe* wpe_ = nullptr;
    bool zoomEnabled_ = true;
    bool javascript_ = false;
    std::string userAgent_;
};

class Web : public NWebStub {
public:
    explicit Web(unsigned int id, std::function<void(unsigned int)> onDestroy)
        : id_(id), onDestroy_(std::move(onDestroy)), preference_(std::make_shared<Preference>()) {}

    ~Web() override
    {
        preference_->Attach(nullptr);
        ark_wpe_destroy(wpe_);
    }

    bool Initialize(const std::shared_ptr<NWebCreateInfo>& info)
    {
        wpe_ = ark_wpe_create([](void* data, int event, const char* uri) {
            auto self = std::static_pointer_cast<Web>(static_cast<Web*>(data)->shared_from_this());
            auto handler = self->handler_;
            if (!handler) {
                return;
            }
            std::string url = uri ? uri : "";
            if (event == 0) {
                handler->OnPageLoadBegin(url);
            } else if (event == 1) {
                handler->OnPageLoadEnd(0, url);
            }
        }, this);
        if (!wpe_) {
            return false;
        }
        ark_wpe_set_notify(wpe_, [](void* data, ArkWpeNotification kind, int value,
            const char* text, const char* uri) {
            auto self = std::static_pointer_cast<Web>(static_cast<Web*>(data)->shared_from_this());
            auto handler = self->handler_;
            if (!handler) {
                return;
            }
            switch (kind) {
                case ARK_WPE_LOAD_ERROR:
                    handler->OnPageLoadError(value, text ? text : "", uri ? uri : "");
                    break;
                case ARK_WPE_LOAD_PROGRESS:
                    handler->OnLoadingProgress(value);
                    break;
                case ARK_WPE_PAGE_TITLE:
                    handler->OnPageTitle(text ? text : "");
                    break;
            }
        });
        ark_wpe_set_find_callback(wpe_, [](void* data, int active, int count, int done) {
            auto self = std::static_pointer_cast<Web>(static_cast<Web*>(data)->shared_from_this());
            auto callback = self->findCallback_;
            if (callback)
                callback->OnFindResultReceived(active, count, done != 0);
        });
        preference_->Attach(wpe_);
        if (info) {
            frameCallback_ = info->GetOutputFrameCallback();
            if (frameCallback_) {
                ark_wpe_set_frame_callback(wpe_, [](void* data, const char* rgba, uint32_t width, uint32_t height) {
                    auto self = std::static_pointer_cast<Web>(static_cast<Web*>(data)->shared_from_this());
                    auto callback = self->frameCallback_;
                    if (callback) {
                        callback->Handle(rgba, width, height);
                    }
                }, this);
            }
            ark_wpe_resize(wpe_, info->GetWidth(), info->GetHeight());
        }
        return true;
    }

    void OnTouchPress(int32_t id, double x, double y, bool) override
    {
        ark_wpe_touch(wpe_, ARK_WPE_TOUCH_DOWN, id, x, y);
    }

    void OnTouchMove(int32_t id, double x, double y, bool) override
    {
        ark_wpe_touch(wpe_, ARK_WPE_TOUCH_MOVE, id, x, y);
    }

    void OnTouchMove(const std::vector<std::shared_ptr<NWebTouchPointInfo>>& points, bool) override
    {
        for (const auto& point : points) {
            if (point) {
                ark_wpe_touch(wpe_, ARK_WPE_TOUCH_MOVE, point->GetId(), point->GetX(), point->GetY());
            }
        }
    }

    void OnTouchRelease(int32_t id, double x, double y, bool) override
    {
        ark_wpe_touch(wpe_, ARK_WPE_TOUCH_UP, id, x, y);
    }

    void OnTouchCancel() override { ark_wpe_touch_cancel(wpe_); }

    void SendMouseEvent(int x, int y, int button, int action, int count) override
    {
        ark_wpe_mouse(wpe_, x, y, button, action, count);
    }

    void SendMouseWheelEvent(double x, double y, double deltaX, double deltaY) override
    {
        ark_wpe_wheel(wpe_, x, y, deltaX, deltaY);
    }

    bool SendKeyEvent(int32_t keyCode, int32_t keyAction) override
    {
        return ark_wpe_key(wpe_, keyCode, keyAction) != 0;
    }

    void OnFocus(const FocusReason&) override
    {
        focusRequested_ = true;
        UpdateVisibility();
    }

    void OnBlur(const BlurReason&) override
    {
        focusRequested_ = false;
        SuspendInput();
        UpdateVisibility();
    }

    void OnPause() override
    {
        paused_ = true;
        SuspendInput();
        UpdateVisibility();
    }

    void OnContinue() override
    {
        paused_ = false;
        UpdateVisibility();
    }

    void OnOccluded() override
    {
        occluded_ = true;
        SuspendInput();
        UpdateVisibility();
    }

    void OnUnoccluded() override
    {
        occluded_ = false;
        UpdateVisibility();
    }

    void OnWebviewHide() override
    {
        hidden_ = true;
        SuspendInput();
        UpdateVisibility();
    }

    void OnWebviewShow() override
    {
        hidden_ = false;
        UpdateVisibility();
    }

    void OnDestroy() override
    {
        auto keepAlive = shared_from_this();
        preference_->Attach(nullptr);
        ark_wpe_destroy(wpe_);
        wpe_ = nullptr;
        frameCallback_.reset();
        handler_.reset();
        findCallback_.reset();
        if (onDestroy_) {
            auto callback = std::move(onDestroy_);
            callback(id_);
        }
    }

    unsigned int GetWebId() override { return id_; }

    std::shared_ptr<NWebPreference> GetPreference() override { return preference_; }

    void SetNWebHandler(std::shared_ptr<NWebHandler> handler) override
    {
        ARKWEB_LOGI("вид %{public}u: получил NWebHandler", id_);
        handler_ = handler;
    }

    void ExecuteJavaScript(const std::string& code) override
    {
        ark_wpe_execute_javascript(wpe_, code.c_str(), nullptr, nullptr);
    }

    void ExecuteJavaScript(const std::string& code, std::shared_ptr<NWebMessageValueCallback> callback, bool) override
    {
        if (!callback) {
            ExecuteJavaScript(code);
            return;
        }
        using Callback = std::shared_ptr<NWebMessageValueCallback>;
        auto* request = new Callback(std::move(callback));
        ark_wpe_execute_javascript(wpe_, code.c_str(), [](void* data, const char* json, const char* error) {
            std::unique_ptr<Callback> callback(static_cast<Callback*>(data));
            if (error) {
                auto message = std::make_shared<NWebMessage>(NWebValue::Type::ERROR);
                message->SetErrName("JavaScriptError");
                message->SetErrMsg(error);
                (*callback)->OnReceiveValue(message);
            } else {
                auto message = std::make_shared<NWebMessage>(NWebValue::Type::STRING);
                message->SetString(json ? json : "null");
                (*callback)->OnReceiveValue(message);
            }
        }, request);
    }

    void PutFindCallback(std::shared_ptr<NWebFindCallback> callback) override
    {
        findCallback_ = std::move(callback);
    }

    void FindAllAsync(const std::string& search) override
    {
        ark_wpe_find_all(wpe_, search.c_str());
    }

    void ClearMatches() override { ark_wpe_find_clear(wpe_); }

    void FindNext(const bool forward) override
    {
        ark_wpe_find_next(wpe_, forward);
    }

    int Zoom(float factor) override
    {
        if (!wpe_ || !preference_->ZoomingfunctionEnabled() || !std::isfinite(factor)
            || factor < 0.01f || factor > 100.0f)
            return -1;
        ark_wpe_set_zoom(wpe_, factor);
        return 0;
    }

    int ZoomIn() override
    {
        double current = ark_wpe_get_zoom(wpe_);
        return Zoom(static_cast<float>(std::min(100.0, current * 1.2)));
    }

    int ZoomOut() override
    {
        double current = ark_wpe_get_zoom(wpe_);
        return Zoom(static_cast<float>(std::max(0.01, current / 1.2)));
    }

    void ScrollTo(float x, float y) override
    {
        ark_wpe_scroll(wpe_, ARK_WPE_SCROLL_TO, x, y, 0);
    }

    void ScrollBy(float deltaX, float deltaY) override
    {
        ark_wpe_scroll(wpe_, ARK_WPE_SCROLL_BY, deltaX, deltaY, 0);
    }

    void PageUp(bool top) override
    {
        ark_wpe_scroll(wpe_, ARK_WPE_PAGE_UP, 0, 0, top);
    }

    void PageDown(bool bottom) override
    {
        ark_wpe_scroll(wpe_, ARK_WPE_PAGE_DOWN, 0, 0, bottom);
    }

    void Stop() override { ark_wpe_stop(wpe_); }

    std::string GetUrl() override
    {
        const char* uri = ark_wpe_get_uri(wpe_);
        return uri ? uri : "";
    }

    std::string Title() override
    {
        const char* title = ark_wpe_get_title(wpe_);
        return title ? title : "";
    }

    void NavigateForward() override { ark_wpe_go_forward(wpe_); }
    bool IsNavigateForwardAllowed() override { return ark_wpe_can_go_forward(wpe_) != 0; }
    bool CanNavigateBackOrForward(int steps) override { return ark_wpe_can_go_steps(wpe_, steps) != 0; }
    void NavigateBackOrForward(int steps) override { ark_wpe_go_steps(wpe_, steps); }

    void Reload() override { ark_wpe_reload(wpe_); }
    void OnNavigateBack() override { NavigateBack(); }
    void NavigateBack() override { ark_wpe_go_back(wpe_); }
    bool IsNavigatebackwardAllowed() override { return ark_wpe_can_go_back(wpe_) != 0; }

    int LoadWithData(const std::string& data, const std::string& mimeType,
        const std::string& encoding) override
    {
        return LoadWithDataAndBaseUrl("", data, mimeType, encoding, "");
    }

    int LoadWithDataAndBaseUrl(const std::string& baseUrl, const std::string& data,
        const std::string& mimeType, const std::string& encoding, const std::string& historyUrl) override
    {
        return ark_wpe_load_data(wpe_, data.data(), data.size(), mimeType.c_str(),
            encoding.c_str(), baseUrl.c_str(), historyUrl.c_str());
    }

    int Load(const std::string& url) override
    {
        if (!wpe_) {
            return -1;
        }
        ark_wpe_load(wpe_, url.c_str());
        return 0;
    }

    void Resize(uint32_t width, uint32_t height, bool isKeyboard) override
    {
        ark_wpe_resize(wpe_, width, height);
    }

private:
    void SuspendInput()
    {
        ark_wpe_reset_input(wpe_);
        ark_wpe_touch_cancel(wpe_);
    }

    void UpdateVisibility()
    {
        bool visible = !paused_ && !occluded_ && !hidden_;
        if (focusApplied_ && (!visible || !focusRequested_)) {
            ark_wpe_focus(wpe_, 0);
            focusApplied_ = false;
        }
        ark_wpe_visible(wpe_, visible);
        if (visible && focusRequested_ && !focusApplied_)
            focusApplied_ = ark_wpe_focus(wpe_, 1) != 0;
    }

    bool paused_ = false;
    bool occluded_ = false;
    bool hidden_ = false;
    bool focusRequested_ = false;
    bool focusApplied_ = false;
    std::shared_ptr<NWebOutputFrameCallback> frameCallback_;
    ArkWpe* wpe_ = nullptr;
    unsigned int id_;
    std::function<void(unsigned int)> onDestroy_;
    std::shared_ptr<Preference> preference_;
    std::shared_ptr<NWebHandler> handler_;
    std::shared_ptr<NWebFindCallback> findCallback_;
};

class Engine : public NWebEngineStub {
public:
    std::shared_ptr<NWebDataBase> GetDataBase() override
    {
        static auto manager = std::make_shared<NWebDataBaseStub>();
        return manager;
    }

    std::shared_ptr<NWebWebStorage> GetWebStorage() override
    {
        static auto manager = std::make_shared<NWebWebStorageStub>();
        return manager;
    }

    std::shared_ptr<NWebCookieManager> GetCookieManager() override
    {
        static auto manager = std::make_shared<NWebCookieManagerStub>();
        return manager;
    }

    std::shared_ptr<NWebDownloadManager> GetDownloadManager() override
    {
        static auto manager = std::make_shared<NWebDownloadManagerStub>();
        return manager;
    }

    std::shared_ptr<NWeb> CreateNWeb(std::shared_ptr<NWebCreateInfo> info) override
    {
        unsigned int id = ++lastId_;
        if (info) {
            ARKWEB_LOGI("CreateNWeb: вид %{public}u, %{public}ux%{public}u", id, info->GetWidth(),
                info->GetHeight());
        } else {
            ARKWEB_LOGI("CreateNWeb: вид %{public}u, без описания", id);
        }
        auto web = std::make_shared<Web>(id, [this](unsigned int destroyedId) {
            std::lock_guard<std::mutex> lock(websMutex_);
            webs_.erase(destroyedId);
        });
        if (!web->Initialize(info)) {
            ARKWEB_LOGI("WPE display unavailable");
            return nullptr;
        }
        {
            std::lock_guard<std::mutex> lock(websMutex_);
            webs_.emplace(id, web);
        }
        return web;
    }

    std::shared_ptr<NWeb> GetNWeb(int32_t id) override
    {
        std::lock_guard<std::mutex> lock(websMutex_);
        auto it = webs_.find(id);
        return it == webs_.end() ? nullptr : it->second;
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

    std::mutex websMutex_;
    std::map<int32_t, std::shared_ptr<Web>> webs_;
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
