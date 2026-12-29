# Что реализовать в libarkweb_engine.so

Интерфейсы — `base/web/webview/ohos_interface/include/ohos_nweb/*.h`.
Числа — по классу, `tools/gen_stubs.py` считает их при сборке.
«Обязательных» — чисто виртуальных методов (`= 0`): их надо реализовать,
остальные имеют реализацию по умолчанию. Для начала большинство можно
сделать заглушками; что нужно сразу — определит разбор заметок.

## 1. Ядро

| Интерфейс | Всего методов | Обязательных | В WPE |
|---|---|---|---|
| `NWebEngine` | 54 | 23 | `WebKitWebContext`, `WebKitNetworkSession`: создание вида, инициализация, user agent, отладка |
| `NWeb` | 287 | 155 | `WebKitWebView`: загрузка, навигация, JavaScript, масштаб, поиск, снимки, ввод, размер |
| `NWebPreference` | 110 | 89 | `WebKitSettings` |

## 2. Обратные вызовы движок → приложение

`NWebHandler` (~160 методов) реализует система, движок его вызывает. Нужное в первую очередь:

| Событие | Из WPE |
|---|---|
| `OnPageLoadStart`, `OnPageLoadEnd`, `OnLoadingProgress` | `load-changed`, `notify::estimated-load-progress` |
| `OnPageTitle` | `notify::title` |
| `OnPageLoadError`, `OnHttpError` | `load-failed`, ответ ресурса |
| `OnAlert`, `OnConfirm`, `OnPrompt` | `script-dialog` |
| `OnConsoleMessage` | сообщения консоли (через расширение процесса страниц или `console-message`) |
| `OnPermissionRequest`, `OnGeolocationShow` | `permission-request` |
| `OnFileSelectorShow` | `run-file-chooser` |
| `OnContextMenu` | `context-menu` |
| `OnRenderExited` | `web-process-terminated` |
| `OnDownloadStart` | `WebKitNetworkSession::download-started` |

## 3. Хранилища и данные

| Интерфейс | Обязательных | В WPE |
|---|---|---|
| `NWebCookieManager` | 29 | `WebKitCookieManager` |
| `NWebWebStorage` | 14 | `WebKitWebsiteDataManager` |
| `NWebDataBase` (пароли HTTP-входа) | 10 | своё хранилище |
| `NWebDownloadManager` + C-API загрузок (`WebDownloader_*`) | 4 | `WebKitDownload` |
| `NWebHistoryList`, элемент | 7 | `WebKitBackForwardList` |
| `NWebHitTestResult` | 4 | `WebKitHitTestResult` |
| `NWebUrlResourceRequest` / `Response` / `Error` | ~35 | `WebKitURIRequest` / `Response`, `GError` |

## 4. Мост JavaScript ↔ ArkTS

| Возможность | В WPE |
|---|---|
| `javaScriptProxy` / `RegisterArkJSfunction` — методы ArkTS, вызываемые со страницы | `WebKitUserContentManager`: обработчик сообщений + внедрённый сценарий, создающий объект на странице |
| `RunJavaScript` | `webkit_web_view_evaluate_javascript` |
| `WebMessagePort` (`postMessage` приложение ↔ страница) | эмуляция поверх сообщений |
| `NWebValue` ↔ значения JS | `JSCValue` / JSON |

## 5. Вывод и ввод

| Что | В WPE / системе |
|---|---|
| Кадры в поверхность из `NWebCreateInfo` | EGL (zink) → `OHNativeWindow` — общее с площадкой вывода (`oneir-wpe`, этап 7) |
| `Resize`, `OnPause`, `OnContinue`, `OnOccluded` | размер и видимость вида WPEPlatform |
| `OnTouchPress/Move/Release` | события касания WPEPlatform |
| `SendMouseEvent`, `SendMouseWheelEvent` | события мыши и колеса |
| `SendKeyEvent` | события клавиатуры (xkbcommon) |
| IME | `WebKitInputMethodContext` ↔ IMF OpenHarmony |

## 6. Процессы и песочница

См. `architecture.md`, раздел «Процессы».

## Чего в WPE нет напрямую

- **Перехват любых HTTP-запросов** (`OnHandleInterceptRequest` — подменить
  ответ на запрос страницы). В WebKit — только для своих схем адресов. Для
  http(s): своя схема, расширение процесса страниц или правка WebKit.
- **Встраивание нативных компонентов** в страницу (native embed), PDF,
  рекламный фильтр, «бесшовная» загрузка (blankless), часть метрик
  (first meaningful paint и т. п.) — у Chromium свои; заглушки.

## Системная сторона — добавить в образ oneir

Собирается в дереве, на стенде сейчас нет:

- `//base/web/webview/interfaces/kits/napi:webview_napi` (`@ohos.web.webview`)
- `//base/web/webview/ohos_nweb:libnweb` (`libarkweb_core_loader.so`)
- `//base/web/webview/arkweb_utils:libarkweb_utils`
- `//base/web/webview/ohos_adapter:nweb_ohos_adapter`
- `//base/web/webview/ohos_nweb:web_configs`
- `ArkWebCore.hap` с `libs/x86_64/libarkweb_engine.so` (наш)
