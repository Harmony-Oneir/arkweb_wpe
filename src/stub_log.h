// Журнал движка: hilog с меткой ArkWebWPE.
//   hilog | grep ArkWebWPE
#pragma once

#include <mutex>
#include <set>
#include <string>

#if defined(ARKWEB_HILOG_INNER)
// Сборка деревом (BUILD.gn): внутренний интерфейс hilog из дерева.
#include "hilog/log_c.h"
#define ARKWEB_LOG(level, fmt, ...) \
    HiLogPrint(LOG_CORE, level, 0xD004510, "ArkWebWPE", fmt, ##__VA_ARGS__)
#define ARKWEB_LOGI(fmt, ...) ARKWEB_LOG(LOG_INFO, fmt, ##__VA_ARGS__)
#define ARKWEB_LOGW(fmt, ...) ARKWEB_LOG(LOG_WARN, fmt, ##__VA_ARGS__)
#define ARKWEB_LOGE(fmt, ...) ARKWEB_LOG(LOG_ERROR, fmt, ##__VA_ARGS__)
#elif defined(__OHOS__)
#include <hilog/log.h>
#define ARKWEB_LOG(level, fmt, ...) \
    OH_LOG_Print(LOG_APP, level, 0xA5E0, "ArkWebWPE", fmt, ##__VA_ARGS__)
#define ARKWEB_LOGI(fmt, ...) ARKWEB_LOG(LOG_INFO, fmt, ##__VA_ARGS__)
#define ARKWEB_LOGW(fmt, ...) ARKWEB_LOG(LOG_WARN, fmt, ##__VA_ARGS__)
#define ARKWEB_LOGE(fmt, ...) ARKWEB_LOG(LOG_ERROR, fmt, ##__VA_ARGS__)
#else
#include <cstdio>
#define ARKWEB_PRINT(fmt, ...) std::fprintf(stderr, "ArkWebWPE: " fmt "\n", ##__VA_ARGS__)
#define ARKWEB_LOGI(fmt, ...) ARKWEB_PRINT(fmt, ##__VA_ARGS__)
#define ARKWEB_LOGW(fmt, ...) ARKWEB_PRINT(fmt, ##__VA_ARGS__)
#define ARKWEB_LOGE(fmt, ...) ARKWEB_PRINT(fmt, ##__VA_ARGS__)
#endif

namespace OHOS::NWeb {

// Сообщает о вызове незаполненного метода — по одному разу на метод.
inline void ArkWebStubCalled(const char* name)
{
    static std::mutex lock;
    static std::set<std::string> seen;
    {
        std::lock_guard<std::mutex> guard(lock);
        if (!seen.insert(name).second) {
            return;
        }
    }
    ARKWEB_LOGW("заглушка: %{public}s", name);
}

} // namespace OHOS::NWeb

#define ARKWEB_STUB(name) ::OHOS::NWeb::ArkWebStubCalled(name)
