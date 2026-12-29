// Проверка libarkweb_engine.so без системной стороны ArkWeb.
//
// Загружает библиотеку так же, как glue «webview» (dlopen + dlsym), и
// проходит путь через C-границу: получить движок, спросить уровень API,
// создать вид и спросить его номер. Так проверяется, что библиотека
// грузится на стенде, glue «webcore» собран верно и вызовы доходят до
// наших классов.
//
//   probe /путь/к/libarkweb_engine.so

#include <dlfcn.h>
#include <cstdio>

#include "ohos_nweb/capi/ark_web_engine_capi.h"
#include "ohos_nweb/capi/ark_web_nweb_capi.h"

using GetInstanceFunc = ark_web_engine_t* (*)();

static int fail(const char* what)
{
    std::printf("НЕТ: %s\n", what);
    return 1;
}

int main(int argc, char** argv)
{
    // Без буфера: если библиотека упадёт, напечатанное до падения не пропадёт.
    std::setvbuf(stdout, nullptr, _IONBF, 0);
    const char* path = argc > 1 ? argv[1] : "libarkweb_engine.so";

    void* lib = dlopen(path, RTLD_NOW | RTLD_LOCAL);
    if (!lib) {
        std::printf("НЕТ: dlopen %s: %s\n", path, dlerror());
        return 1;
    }
    std::printf("да: библиотека загружена\n");

    if (!dlsym(lib, "ark_web_nweb_webcore_check_func_static")) {
        return fail("нет ark_web_nweb_webcore_check_func_static");
    }
    std::printf("да: ark_web_nweb_webcore_check_func_static\n");

    auto getInstance = reinterpret_cast<GetInstanceFunc>(dlsym(lib, "ark_web_engine_get_instance_static"));
    if (!getInstance) {
        return fail("нет ark_web_engine_get_instance_static");
    }
    ark_web_engine_t* engine = getInstance();
    if (!engine) {
        return fail("движок не создан");
    }
    std::printf("да: движок получен\n");

    if (engine->get_ark_web_core_api_level) {
        std::printf("да: уровень API ядра %d\n", engine->get_ark_web_core_api_level(engine));
    }

    ark_web_nweb_t* web = engine->create_nweb ? engine->create_nweb(engine, nullptr) : nullptr;
    if (!web) {
        return fail("вид не создан");
    }
    std::printf("да: вид создан, номер %u\n", web->get_web_id ? web->get_web_id(web) : 0u);

    std::printf("ГОТОВО\n");
    return 0;
}
