/*
 * Пустая libarkweb_core_loader_glue.z.so — только для arkweb_probe.
 *
 * glue «webcore» при первом обращении к системной стороне загружает
 * libarkweb_core_loader_glue.z.so (glue «webview») и без неё падает
 * (CHECK). В системе её даёт ArkWeb; на стенде без системной стороны
 * проверка подкладывает эту пустышку. Функции
 * ark_web_nweb_webview_check_func_static в ней нет — тогда glue считает
 * доступными все методы системной стороны.
 */
int arkweb_fake_loader_glue;
