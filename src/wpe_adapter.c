#include "wpe_adapter.h"
#include <wpe/webkit.h>
#include <wpe/wpe-platform.h>
#include <wpe/headless/wpe-headless.h>
#include <limits.h>
#include <string.h>
#include <poll.h>

struct ArkWebFrameHook {
    void (*frame)(void *, WPEBuffer *);
    void *data;
};
struct ArkWpe {
    WebKitWebView *web;
    ArkWpeEvent event;
    void *data;
    ArkWpeFrame frame;
    void *frame_data;
    struct ArkWebFrameHook hook;
};

static void deliver_frame(void *data, WPEBuffer *buffer)
{
    ArkWpe *a = data;
    if (!a->frame)
        return;
    int width = wpe_buffer_get_width(buffer), height = wpe_buffer_get_height(buffer);
    if (width <= 0 || height <= 0 || (gsize)width > G_MAXSIZE / 4 / (gsize)height)
        return;
    gsize stride = 0;
    gboolean opaque = FALSE;
    if (WPE_IS_BUFFER_SHM(buffer)) {
        if (wpe_buffer_shm_get_format(WPE_BUFFER_SHM(buffer)) != WPE_PIXEL_FORMAT_ARGB8888)
            return;
        stride = wpe_buffer_shm_get_stride(WPE_BUFFER_SHM(buffer));
    } else if (WPE_IS_BUFFER_DMA_BUF(buffer)) {
        guint32 format = wpe_buffer_dma_buf_get_format(WPE_BUFFER_DMA_BUF(buffer));
        /* DRM_FORMAT_ARGB8888 / DRM_FORMAT_XRGB8888 */
        if (format != 0x34325241u && format != 0x34325258u)
            return;
        opaque = format == 0x34325258u;
        int fence = wpe_buffer_get_rendering_fence(buffer);
        if (fence >= 0) {
            struct pollfd fd = { .fd = fence, .events = POLLIN };
            if (poll(&fd, 1, 100) <= 0 || !(fd.revents & POLLIN))
                return;
        }
    } else {
        return;
    }
    GBytes *bytes = wpe_buffer_import_to_pixels(buffer, NULL);
    if (!bytes)
        return;
    gsize size = 0;
    const guint8 *src = g_bytes_get_data(bytes, &size);
    /* This WPE version returns height * mapped stride for DMA buffers. */
    if (!stride && WPE_IS_BUFFER_DMA_BUF(buffer) && size % (gsize)height == 0)
        stride = size / (gsize)height;
    if (!src || stride < (gsize)width * 4 || stride > G_MAXSIZE / (gsize)height
        || size < stride * (gsize)height)
        return;
    guint8 *rgba = g_try_malloc((gsize)width * height * 4);
    if (!rgba)
        return;
    /* ARGB8888 is BGRA in memory on the little-endian x86_64 target. */
    for (int y = 0; y < height; ++y) {
        const guint8 *row = src + (gsize)y * stride;
        guint8 *dst = rgba + (gsize)y * width * 4;
        for (int x = 0; x < width; ++x) {
            dst[4 * (gsize)x] = row[4 * (gsize)x + 2];
            dst[4 * (gsize)x + 1] = row[4 * (gsize)x + 1];
            dst[4 * (gsize)x + 2] = row[4 * (gsize)x];
            dst[4 * (gsize)x + 3] = opaque ? 255 : row[4 * (gsize)x + 3];
        }
    }
    a->frame(a->frame_data, (const char *)rgba, (uint32_t)width, (uint32_t)height);
    g_free(rgba);
}

static void load_changed(WebKitWebView *web, WebKitLoadEvent event, gpointer data)
{
    ArkWpe *a = data;
    if (a->event && (event == WEBKIT_LOAD_STARTED || event == WEBKIT_LOAD_FINISHED))
        a->event(a->data, event == WEBKIT_LOAD_STARTED ? 0 : 1,
                 webkit_web_view_get_uri(web));
}

ArkWpe *ark_wpe_create(ArkWpeEvent event, void *data)
{
    WPEDisplay *display = wpe_display_headless_new();
    if (!display)
        return NULL;
    if (!wpe_display_connect(display, NULL)) {
        g_object_unref(display);
        return NULL;
    }
    ArkWpe *a = g_new0(ArkWpe, 1);
    a->web = WEBKIT_WEB_VIEW(g_object_new(WEBKIT_TYPE_WEB_VIEW, "display", display, NULL));
    g_object_unref(display);
    if (!a->web) {
        g_free(a);
        return NULL;
    }
    a->event = event;
    a->data = data;
    g_signal_connect(a->web, "load-changed", G_CALLBACK(load_changed), a);
    return a;
}

void ark_wpe_set_frame_callback(ArkWpe *a, ArkWpeFrame frame, void *data)
{
    if (!a)
        return;
    WPEView *view = webkit_web_view_get_wpe_view(a->web);
    if (!view)
        return;
    a->frame = frame;
    a->frame_data = data;
    a->hook.frame = deliver_frame;
    a->hook.data = a;
    g_object_set_data(G_OBJECT(view), "arkweb-frame-hook-v1", frame ? &a->hook : NULL);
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
    ark_wpe_set_frame_callback(a, NULL, NULL);
    g_signal_handlers_disconnect_by_data(a->web, a);
    webkit_web_view_stop_loading(a->web);
    g_object_unref(a->web);
    g_free(a);
}
