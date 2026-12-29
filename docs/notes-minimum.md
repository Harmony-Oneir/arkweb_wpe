# Минимум для заметок (com.ohos.note)

Разбор исходников `applications/standard/notes`. Компонент `Web` есть в
трёх местах (`NoteContent.ets`, `NoteContentComp.ets`,
`NoteContentCompPortrait.ets`), везде одинаково. Страница — свой редактор
`editor.html` + `rich_editor.js` + `editor_style.css` + картинки из
`common/resources/src/main/resources/rawfile`. Интернет не нужен.

## Что делает приложение

```ts
Web({ src: $rawfile('editor.html'), controller: this.controllerShow })
  .javaScriptAccess(true)
  .javaScriptProxy({ object: this.noteContent, name: 'callBackToApp',
     methodList: ['callbackhtml', 'callbackhtmlSave', 'callbackScheduledSave',
                  'callbackGetSize', 'callbackPasteImage', 'callbackImagePath'],
     controller: this.controllerShow })
  .onPageEnd(...)            // после загрузки — runJavaScript('RICH_EDITOR.setHtml(...)')
  .imageAccess(true).onlineImageAccess(true).fileAccess(true)
  .domStorageAccess(true).zoomAccess(false)
  .onScroll((e) => this.storeScrollTop(e.yOffset))
```

Из `WebviewController` — только два метода:

- `runJavaScript(code)` и `runJavaScript(code, callback)` — ~30 мест: вставить
  текст заметки, жирный/курсив/списки, отмена/повтор, «сохранить»;
- `getPageHeight()` — запомнить и восстановить прокрутку.

## Что из этого вызывает движок

| Что в приложении | Метод движка | В WPE |
|---|---|---|
| `src: $rawfile('editor.html')` | `NWeb::Load("resource://rawfile/editor.html")` | своя схема `resource` (`webkit_web_context_register_uri_scheme`): файлы из `resources/rawfile` пакета приложения |
| `javaScriptAccess(true)` | `NWebPreference::PutJavaScriptEnabled` | `webkit_settings_set_enable_javascript` |
| `domStorageAccess(true)` | `PutDomStorageEnabled` | `enable-html5-local-storage` — `rich_editor.js` пользуется `localStorage` |
| `fileAccess(true)` | `PutEnableRawFileAccess` | `allow-file-access-from-file-urls` |
| `imageAccess`, `onlineImageAccess` | `PutLoadImageFromNetworkDisabled`, `PutImageLoadingAllowed` | `auto-load-images` |
| `zoomAccess(false)` | `PutZoomingFunctionEnabled` | пропустить |
| `javaScriptProxy({...})` | `NWeb::RegisterArkJSfunction("callBackToApp", [6 методов], …)` + `SetNWebJavaScriptResultCallBack` | см. ниже |
| вызов метода со страницы | `NWebJavaScriptResultCallBack::GetJavaScriptResult(args, method, object_name, …)` | сообщение от страницы → этот вызов |
| `runJavaScript(code, cb)` | `NWeb::ExecuteJavaScript(code, callback, …)` | `webkit_web_view_evaluate_javascript` |
| `onPageEnd` | `NWebHandler::OnPageLoadEnd(status, url)` | `load-changed` = `WEBKIT_LOAD_FINISHED` |
| `onScroll` | `NWebHandler::OnScroll(x, y)` | прокрутку сообщает страница (событие `scroll` → сообщение) |
| `getPageHeight()` | `NWeb::ContentHeight()` | высота документа; страница сообщает при изменении |
| показ и ввод | `Resize`, `OnTouch*`, `SendMouseEvent`, `SendKeyEvent`, `OnFocus`, IME | общая работа (вывод и ввод) |

## Мост `callBackToApp` — тонкости

- `rich_editor.js` берёт объект **один раз при загрузке**:
  `let callBackToApp = window.callBackToApp;`. Значит, объект должен
  появиться **до** выполнения сценариев страницы — внедрённый сценарий
  с `WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START`.
- Вызовы со страницы синхронные по виду (`let str = callBackToApp.callbackhtml(s)`),
  но результат нигде не используется. Значит, для заметок хватит
  асинхронной отправки (`window.webkit.messageHandlers…postMessage`) без
  ответа. Синхронный ответ (как у Chromium) — потом, через расширение
  процесса страниц.
- Аргументы — строки (HTML в base64, data-URL картинки) и число.

Набросок внедрённого сценария:

```js
window.callBackToApp = {};
for (const m of ["callbackhtml", "callbackhtmlSave", /* … */])
  window.callBackToApp[m] = (...args) =>
    window.webkit.messageHandlers.arkweb.postMessage(
      JSON.stringify({ obj: "callBackToApp", m, args }));
```

Имена объекта и методов приходят в `RegisterArkJSfunction`, сценарий
собирается на лету.

## Схема `resource://rawfile/`

Компонент `Web` превращает `$rawfile('editor.html')` в
`resource://rawfile/editor.html` (`web_delegate.cpp`, `LoadDataWithRichText`
и `Load(src)`). Chromium в ArkWeb читает такие адреса через
`OhosResourceAdapter` (из `nweb_ohos_adapter`). У нас — обработчик схемы
`resource`, который читает файл из пакета приложения через Resource
Manager (`OHOS::Global::Resource::ResourceManager::GetRawFileFromHap`) или
через тот же адаптер. Относительные адреса страницы
(`rich_editor.js`, `editor_style.css`, `shuxue.png`) идут той же схемой.

## Не нужно для заметок

Сеть, куки, загрузки, история, диалоги `alert`/`confirm`, выбор файлов,
разрешения, контекстное меню, печать, PDF, перехват запросов.
Это заглушки в первой версии.

## Итог: первая версия

1. `NWebEngine`: `GetInstance`, `InitializeWebEngine`, `CreateNWeb` —
   остальное заглушки.
2. `NWeb`: `Load`, `LoadWithDataAndBaseUrl`, `ExecuteJavaScript` (оба
   вида), `RegisterArkJSfunction`, `SetNWebJavaScriptResultCallBack`,
   `SetNWebHandler`, `GetPreference`, `ContentHeight`, `Resize`, `OnPause`/`OnContinue`,
   `OnFocus`/`OnBlur`, касания, мышь, клавиши, `GetWebId` — остальное
   заглушки (~220 из 239).
3. `NWebPreference`: хранить все значения, применять 6 перечисленных.
4. `NWebHandler` вызывать: `OnPageLoadBegin`, `OnPageLoadEnd`,
   `OnLoadingProgress`, `OnScroll`, `OnPageTitle`.
5. Схема `resource://rawfile/`.
6. Вывод в поверхность и ввод.
