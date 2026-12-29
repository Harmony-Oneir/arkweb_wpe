# Устройство ArkWeb

Всё — по дереву oneir, `base/web/webview`.

## Части

| Часть | Где в дереве | Что это | Наше дело |
|---|---|---|---|
| Компонент `Web` | `foundation/arkui/ace_engine/frameworks/core/components_ng/pattern/web` | показ страницы в окне приложения, касания, клавиатура, размер | не трогаем |
| NAPI `@ohos.web.webview` | `interfaces/kits/napi` → `libwebview_napi.z.so` | `WebviewController`, куки, хранилища, загрузки, `WebMessagePort` | добавить в образ |
| Загрузчик | `ohos_nweb` → `libarkweb_core_loader.so` | `NWebHelper` / `NWebAdapterHelper`: находит пакет движка, загружает, создаёт `NWeb` | добавить в образ |
| Утилиты | `arkweb_utils` → `libarkweb_utils.so` | пути к движку, выбор версии, песочница | добавить в образ |
| Адаптеры | `ohos_adapter` → `libnweb_ohos_adapter.so` | доступ движка к службам системы (звук, сеть, IME, дисплей…) | добавить в образ; нам почти не нужен — WPE зовёт службы сам |
| Настройки | `ohos_nweb` → `web_configs` | `web_config.xml` и пр. | добавить в образ |
| Glue | `ohos_interface/ohos_glue` | перевод C++ ↔ C через границу | половину «webcore» компилируем к себе |
| Интерфейсы | `ohos_interface/include/ohos_nweb/*.h` | `NWebEngine`, `NWeb`, `NWebHandler`, … | реализуем |
| Движок | `ArkWebCore.hap` → `libarkweb_engine.so` | у Huawei — Chromium, только arm64 | **пишем свой на WPE** |

## Как движок загружается

1. Приложение создаёт компонент `Web` или вызывает `@ohos.web.webview`.
2. `NWebHelper::LoadNWebSDK` (`ohos_nweb/src/nweb_helper.cpp`) через
   `arkweb_utils` выбирает путь к пакету движка (`web.engine.*` —
   системные параметры выбора версии).
3. glue «webview» (`ArkWebBridgeHelper::LoadLibFile`) делает
   `dlopen_ns(...)` для `libarkweb_engine.so` из
   `/data/storage/el1/bundle/arkwebcore/libs/x86_64/` — это каталог
   `libs/x86_64` пакета `/system/app/com.ohos.arkwebcore/ArkWebCore.hap`,
   подключённый в песочницу приложения.
4. glue проверяет совместимость (`ark_web_nweb_webcore_check_func_static`)
   и берёт таблицы функций из библиотеки.
5. `NWebEngine::GetInstance()` — точка входа движка; дальше
   `InitializeWebEngine`, `CreateNWeb` для каждого компонента `Web`.

## Вывод

Компонент `Web` создаёт поверхность у RenderService и передаёт её движку в
`NWebCreateInfo` (или `enhanceSurfaceInfo`). Движок рисует в неё кадры.
У нас: кадры WPE (EGL через Mesa zink, процессам нужен `NEED_OPENGL=1`) →
`OHNativeWindow` этой поверхности. Это та же задача, что площадка вывода
WPE (`oneir-wpe`, этап 7).

## Ввод

Компонент `Web` сам принимает события и передаёт их в `NWeb`:
`OnTouchPress/Move/Release`, `SendMouseEvent`, `SendMouseWheelEvent`,
`SendKeyEvent`, фокус. У нас → события WPEPlatform для `WebKitWebView`.
Метод ввода — через IMF OpenHarmony ↔ `WebKitInputMethodContext`.

## Процессы

Chromium в ArkWeb запускает процессы страниц через appspawn с особой
песочницей (`aafwk_render_scheduler_host_adapter`). WPE запускает
`WPEWebProcess` и `WPENetworkProcess` сам, из процесса приложения
(fork/exec). Для этого песочнице приложения нужно видеть:

- `/system/libexec/wpe-webkit-2.0` — путь вшит при сборке WPE;
- библиотеки WPE и их зависимости — пути пространства имён загрузчика;
- `/system/lib64/ndk` (там `libqos.so`, нужная Mesa);

и процессам нужны `NEED_OPENGL=1`, шрифты, удостоверения. Тот же вопрос
решается для браузера (`oneir-wpe`, этап 9).

## Проверено на стенде

- WPE WebKit 2.54 загружает HTTPS-страницу и выполняет JavaScript без окна
  (`oneir-wpe`, `./wpe.sh engine-smoke`).
- EGL 1.5 через Mesa zink на Intel HD 620 (`NEED_OPENGL=1`).
