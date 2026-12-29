// Замена base/check.h из Chromium: glue «webcore» берёт оттуда CHECK.
// Перед падением — запись в журнал, чтобы было видно, что не прошло.
#pragma once
#include <cstdlib>
#include "stub_log.h"
#define CHECK(cond)                                                                       \
    do {                                                                                  \
        if (!(cond)) {                                                                    \
            ARKWEB_LOGE("CHECK не прошёл: %{public}s (%{public}s:%{public}d)", #cond,     \
                __FILE__, __LINE__);                                                      \
            std::abort();                                                                 \
        }                                                                                 \
    } while (0)
