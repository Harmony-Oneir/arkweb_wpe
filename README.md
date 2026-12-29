# arkweb_wpe

Движок ArkWeb для oneir (OpenHarmony 7.0, x86_64) на основе WPE WebKit.

Системный веб-компонент OpenHarmony — ArkWeb — рассчитан на движок Chromium
из `ArkWebCore.hap`. Для x86_64 такого движка нет, поэтому приложения с
компонентом `Web` и модулем `@ohos.web.webview` на oneir не работают
(например, заметки `com.ohos.note`).

Этот репозиторий — своя библиотека `libarkweb_engine.so`. Она выдаёт себя
за движок ArkWeb, а внутри работает на WPE WebKit, который собирается в
репозитории `oneir-wpe`. Системная сторона ArkWeb (NAPI, компонент `Web`,
загрузчик) не меняется: для неё движок выглядит как обычный ArkWeb.

## Как устроен ArkWeb

```
Приложение (ArkTS)
 ├─ компонент Web { src: … }          ArkUI: показ страницы, касания, клавиатура
 └─ import webview from '@ohos.web.webview'
                                      NAPI: WebviewController — loadUrl, runJavaScript,
                                      куки, загрузки, мост JS ↔ ArkTS
          │                       │
          ▼                       ▼
 libace (ArkUI, pattern Web)    libwebview_napi.z.so
          │                       │
          └──────────┬────────────┘
                     ▼
     libarkweb_core_loader.so          base/web/webview/ohos_nweb
     NWebHelper: находит движок, загружает, отдаёт объекты NWeb
                     │
                     ▼
     glue, половина «webview»          base/web/webview/ohos_interface/ohos_glue
     C++-интерфейсы → таблицы C-функций           …/ohos_nweb/bridge/webview
                     │   dlopen("libarkweb_engine.so")
 ════════════════════╪════════════════ граница: система ↑ / движок ↓
                     ▼
     glue, половина «webcore»          …/ohos_glue/ohos_nweb/bridge/webcore
     таблицы C-функций → C++-интерфейсы          (исходники открыты — компилируем)
                     │
                     ▼
     NWebEngine, NWeb, NWebPreference, …          ← ЭТОТ РЕПОЗИТОРИЙ
     base/web/webview/ohos_interface/include/ohos_nweb/*.h
                     │
                     ▼
     WPE WebKit (WebKitWebView, WebKitSettings, …)   ← oneir-wpe
```

Выше черты — системная сторона, её не трогаем (только добавляем в образ).
Ниже — движок: glue «webcore» компилируется из дерева как есть, а классы
`NWebEngine`, `NWeb` и остальные реализуются здесь поверх публичного
интерфейса WPE WebKit. Сам WPE WebKit не меняется.

Граница проходит по C-функциям, поэтому движок может быть собран своим
компилятором и со своей libc++ (clang 18, libc++ 18 из `oneir-wpe`), а
система — компилятором OpenHarmony (clang 15). Chromium в ArkWebCore
устроен так же.

## Где движок ищется

`base/web/webview/arkweb_utils/arkweb_utils.cpp` (x86_64 поддержан):

- пакет — `/system/app/com.ohos.arkwebcore/ArkWebCore.hap`;
- библиотека в песочнице приложения —
  `/data/storage/el1/bundle/arkwebcore/libs/x86_64/libarkweb_engine.so`.

## Устройство репозитория

```
build.sh               точка входа: сборка и проверка на стенде
CMakeLists.txt         libarkweb_engine.so и проверка arkweb_probe
scripts/build.sh       сборка в контейнере oneir-wpe
scripts/probe.sh       проверка на стенде через hdc
src/engine.cpp         наши NWebEngine, NWeb, NWebPreference
src/stub_log.h         журнал (hilog, метка ArkWebWPE)
src/shim/base/         замены base/check.h и base/logging.h из Chromium
tools/gen_stubs.py     заглушки интерфейсов из заголовков дерева
tools/probe.cpp        проверка библиотеки без системной стороны ArkWeb
docs/architecture.md   как ArkWeb находит и загружает движок, процессы, вывод
docs/interfaces.md     что реализовать: интерфейсы, число методов, на что ложится в WPE
docs/notes-minimum.md  что на самом деле нужно заметкам — набор для первой версии
build/                 всё порождённое (не в git)
```

## Сборка

Нужен собранный `oneir-wpe` (образ, `./wpe.sh toolchain`, `./wpe.sh libcxx`)
и дерево oneir. Пути берутся из `oneir-wpe/config.sh`; где лежит сам
oneir-wpe — переменная `WPE` (по умолчанию `/mnt/ohos/oneir-wpe`).

```sh
./build.sh          # → build/out/libarkweb_engine.so, build/out/arkweb_probe
./build.sh probe    # загрузить на стенд и проверить вызовы через glue
FRESH=1 ./build.sh  # заново породить glue из дерева
```

Что происходит:

1. **glue «webcore»** копируется из
   `base/web/webview/ohos_interface/ohos_glue` дерева, и `translator.py`
   порождает к нему cpptoc/ctocpp/capi — так же, как `prepare.sh develop`
   у Huawei для поставщика движка (`build/gen/glue`).
2. **Заглушки.** `tools/gen_stubs.py` читает заголовки `ohos_nweb/*.h`
   дерева и для каждого интерфейса пишет класс `<Имя>Stub`, где все
   обязательные методы есть: пишут в журнал своё имя (один раз) и
   возвращают пустое значение. Наши классы наследуются от заглушек и
   переопределяют только сделанное. Изменился интерфейс в дереве —
   новый метод сам появится заглушкой, сборка не сломается.
3. **cmake + ninja** цепочкой oneir-wpe: clang 18, libc++ 18 —
   статически и скрыто внутри библиотеки. Наружу видны только C-функции
   glue (`ark_web_engine_get_instance_static`,
   `ark_web_nweb_webcore_check_func_static`); из внешних зависимостей —
   только `libc.so` и `libhilog_ndk.z.so`.

Журнал движка на стенде: `hilog -x | grep ArkWebWPE`.

## Порядок работы

1. Описание устройства и интерфейсов — `docs/`. ✓
2. Какие вызовы `Web` и `@ohos.web.webview` делают заметки — `docs/notes-minimum.md`. ✓
3. Сборка пустой `libarkweb_engine.so`: glue «webcore» + заглушки. ✓
   Проверка на стенде без системной стороны — `./build.sh probe`.
3а. Системная сторона ArkWeb в образе oneir; ArkWeb находит и загружает
   наш движок (видно в hilog). ← следующий
4. `NWebEngine::CreateNWeb` → `WebKitWebView`, загрузка адреса, события
   загрузки в `NWebHandler`.
5. Вывод кадров в поверхность компонента `Web` и ввод — та же работа, что
   площадка вывода WPE (этап 7 в `oneir-wpe`).
6. Мост JS ↔ ArkTS (`javaScriptProxy`, `runJavaScript`), настройки, куки.
7. Заметки работают.

## Зависит от

- `oneir-wpe` — WPE WebKit и его зависимости (`stage/root/system`), цепочка
  сборки (clang 18, libc++ 18, sysroot), EGL через Mesa zink.
- Дерево oneir — заголовки `ohos_interface` и исходники glue из
  `base/web/webview`; системная сторона ArkWeb в образе.
