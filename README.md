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

Граница проходит по C-функциям. Поэтому сам движок собирается деревом,
а WPE WebKit под ним может быть собран своим компилятором и со своей
libc++ (clang 18, libc++ 18 из `oneir-wpe`) — с ним движок общается через
C-интерфейс WPE.

## Где движок ищется

`base/web/webview/arkweb_utils/arkweb_utils.cpp` (x86_64 поддержан):

- пакет — `/system/app/com.ohos.arkwebcore/ArkWebCore.hap`;
- библиотека в песочнице приложения —
  `/data/storage/el1/bundle/arkwebcore/libs/x86_64/libarkweb_engine.so`.

## Устройство репозитория

```
BUILD.gn               сборка деревом oneir: группа //oneir/arkweb_wpe:arkweb_wpe
bundle.json            компонент arkweb_wpe подсистемы oneir
src/engine.cpp         наши NWebEngine, NWeb, NWebPreference
src/stub_log.h         журнал (hilog, метка ArkWebWPE)
src/shim/base/         замены base/check.h и base/logging.h из Chromium
tools/gen_glue.py      порождение glue «webcore» и заглушек (при gn gen)
tools/gen_stubs.py     заглушки интерфейсов из заголовков дерева
tools/probe.cpp        проверка библиотеки на стенде без приложения
scripts/probe.sh       запуск проверки через hdc
docs/architecture.md   как ArkWeb находит и загружает движок, процессы, вывод
docs/interfaces.md     что реализовать: интерфейсы, число методов, на что ложится в WPE
docs/notes-minimum.md  что на самом деле нужно заметкам — набор для первой версии
```

## Сборка

Репозиторий лежит в дереве oneir как `oneir/arkweb_wpe` и собирается им же:
в `oneir/BUILD.gn` —

```gn
group("arkweb_wpe") {
  deps = [ "//oneir/arkweb_wpe:arkweb_wpe" ]
}
```

Результат: `out/oneir/oneir/arkweb_wpe/libarkweb_engine.so` и
`arkweb_probe`. В `/system` движок не ставится (`install_enable = false`):
его место — пакет `ArkWebCore.hap`, `libs/x86_64/libarkweb_engine.so`.

Что происходит:

1. **При gn gen** `tools/gen_glue.py` (через `exec_script`) копирует glue
   «webcore» из `base/web/webview/ohos_interface/ohos_glue`, и
   `translator.py` порождает к нему cpptoc/ctocpp/capi — так же, как
   `prepare.sh develop` у Huawei для поставщика движка. Там же
   `tools/gen_stubs.py` пишет заглушки. Всё — в
   `out/oneir/gen/oneir/arkweb_wpe/gen`; неизменённые файлы не
   переписываются, так что ninja пересобирает только нужное.
2. **Заглушки.** Для каждого интерфейса — класс `<Имя>Stub`, где все
   обязательные методы есть: пишут в журнал своё имя (один раз) и
   возвращают пустое значение. Наши классы наследуются от заглушек и
   переопределяют только сделанное. Изменился интерфейс в дереве —
   новый метод сам появится заглушкой.
3. **Компилятор и libc++ — дерева** (clang и libc++ OpenHarmony), как у
   всей системы. Наружу видны только C-функции glue
   (`ark_web_engine_get_instance_static`,
   `ark_web_nweb_webcore_check_func_static`).

WPE WebKit собирается отдельно (`oneir-wpe`, clang 18 и своя libc++ 18) и
будет подключён через свой C-интерфейс: libc++ OpenHarmony живёт в
пространстве имён `std::__h`, наша — в `std::__1`, в одном процессе они не
сталкиваются.

Проверка на стенде (нужна системная сторона ArkWeb):
`scripts/probe.sh`. Журнал движка: `hilog -x | grep ArkWebWPE`.

## Порядок работы

1. Описание устройства и интерфейсов — `docs/`. ✓
2. Какие вызовы `Web` и `@ohos.web.webview` делают заметки — `docs/notes-minimum.md`. ✓
3. Сборка пустой `libarkweb_engine.so`: glue «webcore» + заглушки. ✓
   Сборка — группой дерева oneir (`BUILD.gn`).
3а. Системная сторона ArkWeb в образе oneir; ArkWeb находит и загружает
   наш движок (видно в hilog). ← следующий
4. `NWebEngine::CreateNWeb` → `WebKitWebView`, загрузка адреса, события
   загрузки в `NWebHandler`.
5. Вывод кадров в поверхность компонента `Web` и ввод — та же работа, что
   площадка вывода WPE (этап 7 в `oneir-wpe`).
6. Мост JS ↔ ArkTS (`javaScriptProxy`, `runJavaScript`), настройки, куки.
7. Заметки работают.

## Зависит от

- `oneir-wpe` — WPE WebKit и его зависимости (`stage/root/system`), EGL
  через Mesa zink (подключается позже).
- Дерево oneir — заголовки `ohos_interface` и исходники glue из
  `base/web/webview`; системная сторона ArkWeb в образе.
