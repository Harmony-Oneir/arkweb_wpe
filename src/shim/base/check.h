// Замена base/check.h из Chromium: glue «webcore» берёт оттуда CHECK.
#pragma once
#include <cstdlib>
#define CHECK(cond) do { if (!(cond)) std::abort(); } while (0)
