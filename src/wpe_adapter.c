#include "wpe_adapter.h"
#include <wpe/webkit.h>
#include <wpe/wpe-platform.h>
#include <limits.h>

struct ArkWpe {
    WebKitWebView *web;
    ArkWpeEvent event;
    void *data;
};

static void load_changed(WebKitWebView *web, WebKitLoadEvent event, gpointer data)
{
    ArkWpe *a = data;
    if (a->event && (event == WEBKIT_LOAD_STARTED || event == WEBKIT_LOAD_FINISHED))
        a->event(a->data, event == WEBKIT_LOAD_STARTED ? 0 : 1,
                 webkit_web_view_get_uri(web));
}

ArkWpe *ark_wpe_create(ArkWpeEvent event, void *data)
{
    WPEDisplay *display = wpe_display_get_default();
    if (!display)
        return NULL;
    ArkWpe *a = g_new0(ArkWpe, 1);
    a->web = g_object_new(WEBKIT_TYPE_WEB_VIEW, "display", display, NULL);
    if (!a->web) {
        g_free(a);
        return NULL;
    }
    a->event = event;
    a->data = data;
    g_signal_connect(a->web, "load-changed", G_CALLBACK(load_changed), a);
    return a;
}

void ark_wpe_load(ArkWpe *a, const char *uri)
{
    if (a && uri)
        webkit_web_view_load_uri(a->web, uri);
}

void ark_wpe_resize(ArkWpe *a, uint32_t width, uint32_t height)
{
    if (!a || width > INT_MAX || height > INT_MAX)
        return;
    WPEView *view = webkit_web_view_get_wpe_view(a->web);
    if (view)
        wpe_view_resized(view, (int)width, (int)height);
}

void ark_wpe_visible(ArkWpe *a, int visible)
{
    if (!a)
        return;
    WPEView *view = webkit_web_view_get_wpe_view(a->web);
    if (view)
        wpe_view_set_visible(view, !!visible);
}

void ark_wpe_destroy(ArkWpe *a)
{
    if (!a)
        return;
    g_signal_handlers_disconnect_by_data(a->web, a);
    webkit_web_view_stop_loading(a->web);
    g_object_unref(a->web);
    g_free(a);
}
