#include "wpe_adapter.h"
#include <wpe/webkit.h>
#include <wpe/wpe-platform.h>
#include <jsc/jsc.h>
#include <gio/gio.h>
#include "notes_rawfiles.h"
#include <wpe/headless/wpe-headless.h>
#include <limits.h>
#include <math.h>
#include <string.h>
#include <poll.h>

struct ArkWebFrameHook {
    void (*frame)(void *, WPEBuffer *);
    void *data;
};
struct ArkWpe {
    WebKitWebView *web;
    ArkWpeEvent event;
    ArkWpeNotify notify;
    int last_progress;
    void *data;
    ArkWpeFrame frame;
    void *frame_data;
    struct ArkWebFrameHook hook;
    GHashTable *touches;
    GHashTable *keys;
    guint pointer_buttons;
    double pointer_x, pointer_y;
    gboolean pointer_position, caps_lock;
    ArkWpeFindCallback find_callback;
    gboolean finding;
    guint find_count, find_index;
    WebKitUserContentManager *content;
    WebKitUserScript *metrics_script, *bridge_script;
    ArkWpeMessage message;
    gboolean message_ready;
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

static void find_found(WebKitFindController *controller, guint count, gpointer data)
{
    (void)controller;
    ArkWpe *a = data;
    if (!a->finding)
        return;
    a->find_count = count;
    if (!count || a->find_index >= count)
        a->find_index = 0;
    if (a->find_callback)
        a->find_callback(a->data, (int)a->find_index, (int)count, 1);
}

static void find_failed(WebKitFindController *controller, gpointer data)
{
    (void)controller;
    ArkWpe *a = data;
    if (!a->finding)
        return;
    a->find_count = 0;
    a->find_index = 0;
    if (a->find_callback)
        a->find_callback(a->data, 0, 0, 1);
}

static void load_changed(WebKitWebView *web, WebKitLoadEvent event, gpointer data)
{
    ArkWpe *a = data;
    if (event == WEBKIT_LOAD_STARTED) {
        a->last_progress = -1;
        ark_wpe_find_clear(a);
    }
    if (a->event && (event == WEBKIT_LOAD_STARTED || event == WEBKIT_LOAD_FINISHED))
        a->event(a->data, event == WEBKIT_LOAD_STARTED ? 0 : 1,
                 webkit_web_view_get_uri(web));
}

static gboolean load_failed(WebKitWebView *web, WebKitLoadEvent event, const char *uri,
    GError *error, gpointer data)
{
    (void)web;
    (void)event;
    ArkWpe *a = data;
    if (a->notify)
        a->notify(a->data, ARK_WPE_LOAD_ERROR, error ? error->code : 0,
            error ? error->message : "", uri ? uri : "");
    /* Preserve WebKit's default error-page handling. */
    return FALSE;
}

static void progress_changed(WebKitWebView *web, GParamSpec *spec, gpointer data)
{
    (void)spec;
    ArkWpe *a = data;
    double progress = webkit_web_view_get_estimated_load_progress(web);
    int percent = progress <= 0 ? 0 : progress >= 1 ? 100 : (int)(progress * 100 + 0.5);
    if (percent != a->last_progress) {
        a->last_progress = percent;
        if (a->notify)
            a->notify(a->data, ARK_WPE_LOAD_PROGRESS, percent, NULL, NULL);
    }
}

static void title_changed(WebKitWebView *web, GParamSpec *spec, gpointer data)
{
    (void)spec;
    ArkWpe *a = data;
    const char *title = webkit_web_view_get_title(web);
    if (a->notify)
        a->notify(a->data, ARK_WPE_PAGE_TITLE, 0, title ? title : "", NULL);
}

void ark_wpe_set_notify(ArkWpe *a, ArkWpeNotify notify)
{
    if (a)
        a->notify = notify;
}

static const char metrics_source[] =
    "(() => {"
    "const send = () => {"
    " const d = document.documentElement, b = document.body;"
    " if (!d) return;"
    " window.webkit.messageHandlers.arkweb.postMessage({kind:'metrics',"
    " height:Math.max(d.scrollHeight,d.offsetHeight,b?b.scrollHeight:0,b?b.offsetHeight:0),"
    " x:window.scrollX,y:window.scrollY});"
    "};"
    "let pending = false;"
    "const schedule = () => { if (!pending) { pending = true; requestAnimationFrame(() => { pending = false; send(); }); } };"
    "addEventListener('scroll',schedule,{passive:true});"
    "addEventListener('resize',schedule);"
    "addEventListener('load',schedule);"
    "addEventListener('DOMContentLoaded',() => {"
    " if (typeof ResizeObserver !== 'undefined') {"
    " const observer = new ResizeObserver(schedule);"
    " observer.observe(document.documentElement);"
    " if (document.body) observer.observe(document.body);"
    " } schedule();"
    "});"
    "})();";

static void content_message(WebKitUserContentManager *manager, JSCValue *value, gpointer data)
{
    (void)manager;
    ArkWpe *a = data;
    if (a->message && JSC_IS_VALUE(value))
        a->message(a->data, value);
}

static void setup_content(ArkWpe *a)
{
    a->content = webkit_web_view_get_user_content_manager(a->web);
    if (!a->content)
        return;
    guint signal = g_signal_lookup("script-message-received", G_OBJECT_TYPE(a->content));
    GSignalQuery query = {0};
    if (signal)
        g_signal_query(signal, &query);
    /* Do not interpret legacy boxed signal arguments as JSCValue objects. */
    if (query.n_params != 1 || (query.param_types[0] & ~G_SIGNAL_TYPE_STATIC_SCOPE) != JSC_TYPE_VALUE)
        return;
    g_signal_connect(a->content, "script-message-received::arkweb", G_CALLBACK(content_message), a);
    if (!webkit_user_content_manager_register_script_message_handler(a->content, "arkweb", NULL)) {
        g_signal_handlers_disconnect_by_data(a->content, a);
        return;
    }
    a->message_ready = TRUE;
    a->metrics_script = webkit_user_script_new(metrics_source, WEBKIT_USER_CONTENT_INJECT_TOP_FRAME,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, NULL, NULL);
    webkit_user_content_manager_add_script(a->content, a->metrics_script);
}

/* The embedded files are a test fixture for Notes, not an application resource manager. */
static void notes_resource_request(WebKitURISchemeRequest *request, gpointer data)
{
    (void)data;
    const char *uri = webkit_uri_scheme_request_get_uri(request);
    const char *prefix = "resource://rawfile/";
    char *name = NULL;
    if (uri && g_str_has_prefix(uri, prefix)) {
        const char *start = uri + strlen(prefix);
        gsize length = strcspn(start, "?#");
        char *encoded = g_strndup(start, length);
        name = g_uri_unescape_string(encoded, NULL);
        g_free(encoded);
    }
    if (name) {
        for (gsize i = 0; i < G_N_ELEMENTS(notes_rawfiles); ++i) {
            const NotesRawFile *file = &notes_rawfiles[i];
            if (strcmp(name, file->name))
                continue;
            GInputStream *stream = g_memory_input_stream_new_from_data(file->data, file->size, NULL);
            webkit_uri_scheme_request_finish(request, stream, (gint64)file->size, file->mime);
            g_object_unref(stream);
            g_free(name);
            return;
        }
    }
    g_free(name);
    GError *error = g_error_new_literal(G_IO_ERROR, G_IO_ERROR_NOT_FOUND, "Raw resource not found");
    webkit_uri_scheme_request_finish_error(request, error);
    g_error_free(error);
}

static void register_notes_resources(WebKitWebView *web)
{
    WebKitWebContext *context = webkit_web_view_get_context(web);
    if (!context || g_object_get_data(G_OBJECT(context), "arkweb-notes-resource-registered"))
        return;
    webkit_web_context_register_uri_scheme(context, "resource", notes_resource_request, NULL, NULL);
    g_object_set_data(G_OBJECT(context), "arkweb-notes-resource-registered", GINT_TO_POINTER(1));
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
    register_notes_resources(a->web);
    a->event = event;
    a->data = data;
    a->last_progress = -1;
    setup_content(a);
    a->touches = g_hash_table_new_full(g_direct_hash, g_direct_equal, NULL, g_free);
    a->keys = g_hash_table_new(g_direct_hash, g_direct_equal);
    WebKitFindController *find = webkit_web_view_get_find_controller(a->web);
    g_signal_connect(find, "found-text", G_CALLBACK(find_found), a);
    g_signal_connect(find, "failed-to-find-text", G_CALLBACK(find_failed), a);
    g_signal_connect(a->web, "load-changed", G_CALLBACK(load_changed), a);
    g_signal_connect(a->web, "load-failed", G_CALLBACK(load_failed), a);
    g_signal_connect(a->web, "notify::estimated-load-progress", G_CALLBACK(progress_changed), a);
    g_signal_connect(a->web, "notify::title", G_CALLBACK(title_changed), a);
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

typedef struct {
    double x;
    double y;
} ArkWpeTouchPoint;

static void send_touch(WPEView *view, WPEEventType type, int32_t id, double x, double y)
{
    guint32 time = (guint32)(g_get_monotonic_time() / 1000);
    WPEEvent *event = wpe_event_touch_new(type, view, WPE_INPUT_SOURCE_TOUCHSCREEN,
        time, (WPEModifiers)0, (guint32)id, x, y);
    if (event) {
        wpe_view_event(view, event);
        wpe_event_unref(event);
    }
}

void ark_wpe_touch(ArkWpe *a, ArkWpeTouchType type, int32_t id, double x, double y)
{
    if (!a)
        return;
    WPEView *view = webkit_web_view_get_wpe_view(a->web);
    if (!view)
        return;
    gpointer key = GINT_TO_POINTER(id);
    ArkWpeTouchPoint *point = g_hash_table_lookup(a->touches, key);
    if (type == ARK_WPE_TOUCH_DOWN) {
        if (point)
            return;
        point = g_new(ArkWpeTouchPoint, 1);
        point->x = x;
        point->y = y;
        g_hash_table_insert(a->touches, key, point);
        send_touch(view, WPE_EVENT_TOUCH_DOWN, id, x, y);
    } else if (point && (type == ARK_WPE_TOUCH_MOVE || type == ARK_WPE_TOUCH_UP)) {
        if (type == ARK_WPE_TOUCH_MOVE && point->x == x && point->y == y)
            return;
        point->x = x;
        point->y = y;
        send_touch(view, type == ARK_WPE_TOUCH_MOVE ? WPE_EVENT_TOUCH_MOVE : WPE_EVENT_TOUCH_UP, id, x, y);
        if (type == ARK_WPE_TOUCH_UP)
            g_hash_table_remove(a->touches, key);
    }
}

void ark_wpe_touch_cancel(ArkWpe *a)
{
    if (!a)
        return;
    WPEView *view = webkit_web_view_get_wpe_view(a->web);
    if (view) {
        GHashTableIter iter;
        gpointer key, value;
        g_hash_table_iter_init(&iter, a->touches);
        while (g_hash_table_iter_next(&iter, &key, &value)) {
            ArkWpeTouchPoint *point = value;
            send_touch(view, WPE_EVENT_TOUCH_CANCEL, GPOINTER_TO_INT(key), point->x, point->y);
        }
    }
    g_hash_table_remove_all(a->touches);
}

/* Keycodes follow OpenHarmony KeyEvent and XKB's evdev keycode + 8.
 * This fallback maps the US layout. Text composition requires an IME.
 */
typedef struct {
    int32_t code;
    guint keycode;
    guint value;
    guint shifted;
} ArkWpeKey;

static const ArkWpeKey key_map[] = {
    { 2000, 19, '0', ')' },
    { 2001, 10, '1', '!' },
    { 2002, 11, '2', '@' },
    { 2003, 12, '3', '#' },
    { 2004, 13, '4', 0x24 },
    { 2005, 14, '5', '%' },
    { 2006, 15, '6', '^' },
    { 2007, 16, '7', '&' },
    { 2008, 17, '8', '*' },
    { 2009, 18, '9', '(' },
    { 2017, 38, 'a', 0 },
    { 2018, 56, 'b', 0 },
    { 2019, 54, 'c', 0 },
    { 2020, 40, 'd', 0 },
    { 2021, 26, 'e', 0 },
    { 2022, 41, 'f', 0 },
    { 2023, 42, 'g', 0 },
    { 2024, 43, 'h', 0 },
    { 2025, 31, 'i', 0 },
    { 2026, 44, 'j', 0 },
    { 2027, 45, 'k', 0 },
    { 2028, 46, 'l', 0 },
    { 2029, 58, 'm', 0 },
    { 2030, 57, 'n', 0 },
    { 2031, 32, 'o', 0 },
    { 2032, 33, 'p', 0 },
    { 2033, 24, 'q', 0 },
    { 2034, 27, 'r', 0 },
    { 2035, 39, 's', 0 },
    { 2036, 28, 't', 0 },
    { 2037, 30, 'u', 0 },
    { 2038, 55, 'v', 0 },
    { 2039, 25, 'w', 0 },
    { 2040, 53, 'x', 0 },
    { 2041, 29, 'y', 0 },
    { 2042, 52, 'z', 0 },
    { 2010, 17, '*', 0 },
    { 2011, 12, '#', 0 },
    { 2012, 111, WPE_KEY_Up, 0 },
    { 2013, 116, WPE_KEY_Down, 0 },
    { 2014, 113, WPE_KEY_Left, 0 },
    { 2015, 114, WPE_KEY_Right, 0 },
    { 2016, 36, WPE_KEY_Return, 0 },
    { 2043, 59, 0x2c, 0x3c },
    { 2044, 60, 0x2e, 0x3e },
    { 2045, 64, WPE_KEY_Alt_L, 0 },
    { 2046, 108, WPE_KEY_Alt_R, 0 },
    { 2047, 50, WPE_KEY_Shift_L, 0 },
    { 2048, 62, WPE_KEY_Shift_R, 0 },
    { 2049, 23, WPE_KEY_Tab, 0 },
    { 2050, 65, 0x20, 0 },
    { 2054, 36, WPE_KEY_Return, 0 },
    { 2055, 22, WPE_KEY_BackSpace, 0 },
    { 2056, 49, 0x60, 0x7e },
    { 2057, 20, 0x2d, 0x5f },
    { 2058, 21, 0x3d, 0x2b },
    { 2059, 34, 0x5b, 0x7b },
    { 2060, 35, 0x5d, 0x7d },
    { 2061, 51, 0x5c, 0x7c },
    { 2062, 47, 0x3b, 0x3a },
    { 2063, 48, 0x27, 0x22 },
    { 2064, 61, 0x2f, 0x3f },
    { 2065, 11, 0x40, 0 },
    { 2066, 21, 0x2b, 0 },
    { 2067, 135, WPE_KEY_Menu, 0 },
    { 2068, 112, WPE_KEY_Page_Up, 0 },
    { 2069, 117, WPE_KEY_Page_Down, 0 },
    { 2070, 9, WPE_KEY_Escape, 0 },
    { 2071, 119, WPE_KEY_Delete, 0 },
    { 2072, 37, WPE_KEY_Control_L, 0 },
    { 2073, 105, WPE_KEY_Control_R, 0 },
    { 2074, 66, WPE_KEY_Caps_Lock, 0 },
    { 2075, 78, WPE_KEY_Scroll_Lock, 0 },
    { 2076, 133, WPE_KEY_Super_L, 0 },
    { 2077, 134, WPE_KEY_Super_R, 0 },
    { 2079, 107, WPE_KEY_Print, 0 },
    { 2080, 127, WPE_KEY_Pause, 0 },
    { 2081, 110, WPE_KEY_Home, 0 },
    { 2082, 115, WPE_KEY_End, 0 },
    { 2083, 118, WPE_KEY_Insert, 0 },
    { 2090, 67, WPE_KEY_F1, 0 },
    { 2091, 68, WPE_KEY_F2, 0 },
    { 2092, 69, WPE_KEY_F3, 0 },
    { 2093, 70, WPE_KEY_F4, 0 },
    { 2094, 71, WPE_KEY_F5, 0 },
    { 2095, 72, WPE_KEY_F6, 0 },
    { 2096, 73, WPE_KEY_F7, 0 },
    { 2097, 74, WPE_KEY_F8, 0 },
    { 2098, 75, WPE_KEY_F9, 0 },
    { 2099, 76, WPE_KEY_F10, 0 },
    { 2100, 95, WPE_KEY_F11, 0 },
    { 2101, 96, WPE_KEY_F12, 0 },
    { 2102, 77, WPE_KEY_Num_Lock, 0 },
};

static guint32 input_time(void)
{
    return (guint32)(g_get_monotonic_time() / 1000);
}

static gboolean key_held(ArkWpe *a, int32_t code)
{
    return g_hash_table_contains(a->keys, GINT_TO_POINTER(code));
}

static guint input_modifiers(ArkWpe *a)
{
    guint mods = a->pointer_buttons;
    if (key_held(a, 2072) || key_held(a, 2073)) mods |= WPE_MODIFIER_KEYBOARD_CONTROL;
    if (key_held(a, 2047) || key_held(a, 2048)) mods |= WPE_MODIFIER_KEYBOARD_SHIFT;
    if (key_held(a, 2045) || key_held(a, 2046)) mods |= WPE_MODIFIER_KEYBOARD_ALT;
    if (key_held(a, 2076) || key_held(a, 2077)) mods |= WPE_MODIFIER_KEYBOARD_META;
    if (a->caps_lock) mods |= WPE_MODIFIER_KEYBOARD_CAPS_LOCK;
    return mods;
}

static void dispatch_input(WPEView *view, WPEEvent *event)
{
    if (event) {
        wpe_view_event(view, event);
        wpe_event_unref(event);
    }
}

static guint mouse_button(int button)
{
    switch (button) {
    case 1: return WPE_BUTTON_PRIMARY;
    case 2: return WPE_BUTTON_SECONDARY;
    case 4: return WPE_BUTTON_MIDDLE;
    default: return 0;
    }
}

static guint mouse_mask(guint button)
{
    switch (button) {
    case WPE_BUTTON_PRIMARY: return WPE_MODIFIER_POINTER_BUTTON1;
    case WPE_BUTTON_MIDDLE: return WPE_MODIFIER_POINTER_BUTTON2;
    case WPE_BUTTON_SECONDARY: return WPE_MODIFIER_POINTER_BUTTON3;
    default: return 0;
    }
}

void ark_wpe_mouse(ArkWpe *a, int x, int y, int button, int action, int count)
{
    if (!a)
        return;
    WPEView *view = webkit_web_view_get_wpe_view(a->web);
    if (!view)
        return;
    guint b = mouse_button(button), mask = mouse_mask(b);
    WPEEvent *event = NULL;
    if (action == 1 || action == 2) { /* Ace PRESS / RELEASE */
        if (!mask)
            return;
        if (action == 1)
            a->pointer_buttons |= mask;
        else
            a->pointer_buttons &= ~mask;
        event = wpe_event_pointer_button_new(action == 1 ? WPE_EVENT_POINTER_DOWN : WPE_EVENT_POINTER_UP,
            view, WPE_INPUT_SOURCE_MOUSE, input_time(), (WPEModifiers)input_modifiers(a),
            b, x, y, count > 0 ? (guint)count : 1);
    } else {
        WPEEventType type;
        switch (action) {
        case 3: case 6: case 8: type = WPE_EVENT_POINTER_MOVE; break;
        case 4: case 7: type = WPE_EVENT_POINTER_ENTER; break;
        case 5: case 9: type = WPE_EVENT_POINTER_LEAVE; break;
        default: return;
        }
        double dx = a->pointer_position ? x - a->pointer_x : 0;
        double dy = a->pointer_position ? y - a->pointer_y : 0;
        event = wpe_event_pointer_move_new(type, view, WPE_INPUT_SOURCE_MOUSE, input_time(),
            (WPEModifiers)input_modifiers(a), x, y, dx, dy);
    }
    a->pointer_x = x;
    a->pointer_y = y;
    a->pointer_position = TRUE;
    dispatch_input(view, event);
}

void ark_wpe_wheel(ArkWpe *a, double x, double y, double dx, double dy)
{
    if (!a)
        return;
    WPEView *view = webkit_web_view_get_wpe_view(a->web);
    if (!view)
        return;
    /* WPE 2.54 scales precise mouse deltas by 2.5. Treat input as pixels. */
    dispatch_input(view, wpe_event_scroll_new(view, WPE_INPUT_SOURCE_MOUSE, input_time(),
        (WPEModifiers)input_modifiers(a), dx / 2.5, dy / 2.5, TRUE, dx == 0 && dy == 0, x, y));
}

int ark_wpe_key(ArkWpe *a, int32_t code, int32_t action)
{
    if (!a || (action != 0 && action != 1))
        return 0;
    WPEView *view = webkit_web_view_get_wpe_view(a->web);
    if (!view)
        return 0;
    const ArkWpeKey *key = NULL;
    for (gsize i = 0; i < G_N_ELEMENTS(key_map); ++i) {
        if (key_map[i].code == code) {
            key = &key_map[i];
            break;
        }
    }
    if (!key || (action == 1 && !key_held(a, code)))
        return 0;
    if (action == 0) {
        if (code == 2074 && !key_held(a, code))
            a->caps_lock = !a->caps_lock;
        g_hash_table_add(a->keys, GINT_TO_POINTER(code));
    } else
        g_hash_table_remove(a->keys, GINT_TO_POINTER(code));
    guint mods = input_modifiers(a);
    gboolean shift = !!(mods & WPE_MODIFIER_KEYBOARD_SHIFT);
    guint value = key->value;
    if (value >= 'a' && value <= 'z') {
        if (shift != a->caps_lock)
            value -= 'a' - 'A';
    } else if (shift && key->shifted)
        value = key->shifted;
    else if (shift && value == WPE_KEY_Tab)
        value = WPE_KEY_ISO_Left_Tab;
    dispatch_input(view, wpe_event_keyboard_new(action == 0 ? WPE_EVENT_KEYBOARD_KEY_DOWN : WPE_EVENT_KEYBOARD_KEY_UP,
        view, WPE_INPUT_SOURCE_KEYBOARD, input_time(), (WPEModifiers)mods, key->keycode, value));
    return 1;
}

void ark_wpe_reset_input(ArkWpe *a)
{
    if (!a)
        return;
    if (a->pointer_buttons & WPE_MODIFIER_POINTER_BUTTON1)
        ark_wpe_mouse(a, (int)a->pointer_x, (int)a->pointer_y, 1, 2, 1);
    if (a->pointer_buttons & WPE_MODIFIER_POINTER_BUTTON3)
        ark_wpe_mouse(a, (int)a->pointer_x, (int)a->pointer_y, 2, 2, 1);
    if (a->pointer_buttons & WPE_MODIFIER_POINTER_BUTTON2)
        ark_wpe_mouse(a, (int)a->pointer_x, (int)a->pointer_y, 4, 2, 1);
    GList *keys = g_hash_table_get_keys(a->keys);
    for (GList *item = keys; item; item = item->next)
        ark_wpe_key(a, GPOINTER_TO_INT(item->data), 1);
    g_list_free(keys);
    g_hash_table_remove_all(a->keys);
    a->pointer_buttons = 0;
    a->pointer_position = FALSE;
    a->caps_lock = FALSE;
}

void ark_wpe_set_javascript(ArkWpe *a, int enabled)
{
    if (!a)
        return;
    WebKitSettings *settings = webkit_web_view_get_settings(a->web);
    if (settings)
        webkit_settings_set_enable_javascript(settings, !!enabled);
}

void ark_wpe_set_user_agent(ArkWpe *a, const char *user_agent)
{
    if (!a)
        return;
    WebKitSettings *settings = webkit_web_view_get_settings(a->web);
    if (settings)
        webkit_settings_set_user_agent(settings, user_agent && *user_agent ? user_agent : NULL);
}

/* Borrowed from WebKitSettings. Copy before changing or destroying the view. */
const char *ark_wpe_get_user_agent(ArkWpe *a)
{
    if (!a)
        return NULL;
    WebKitSettings *settings = webkit_web_view_get_settings(a->web);
    return settings ? webkit_settings_get_user_agent(settings) : NULL;
}

typedef struct {
    ArkWpeJsResult callback;
    void *data;
} ArkWpeJsRequest;

static void javascript_finished(GObject *source, GAsyncResult *result, gpointer data)
{
    ArkWpeJsRequest *request = data;
    GError *error = NULL;
    JSCValue *value = webkit_web_view_evaluate_javascript_finish(WEBKIT_WEB_VIEW(source), result, &error);
    if (request->callback) {
        gchar *json = NULL;
        if (value)
            json = jsc_value_is_undefined(value) ? g_strdup("null") : jsc_value_to_json(value, 0);
        request->callback(request->data, json,
            error ? error->message : (json ? NULL : "JavaScript result cannot be serialized as JSON"));
        g_free(json);
    }
    if (value)
        g_object_unref(value);
    g_clear_error(&error);
    g_free(request);
}

void ark_wpe_execute_javascript(ArkWpe *a, const char *code, ArkWpeJsResult callback, void *data)
{
    if (!a || !code) {
        if (callback)
            callback(data, NULL, "Web view unavailable");
        return;
    }
    ArkWpeJsRequest *request = g_new(ArkWpeJsRequest, 1);
    request->callback = callback;
    request->data = data;
    webkit_web_view_evaluate_javascript(a->web, code, -1, NULL, NULL, NULL, javascript_finished, request);
}

void ark_wpe_scroll(ArkWpe *a, ArkWpeScrollType type, double x, double y, int edge)
{
    if (!a || !isfinite(x) || !isfinite(y))
        return;
    WebKitSettings *settings = webkit_web_view_get_settings(a->web);
    if (!settings || !webkit_settings_get_enable_javascript(settings)) {
        g_debug("ArkWeb: programmatic scrolling requires JavaScript");
        return;
    }

    const char *script = NULL;
    char *allocated = NULL;
    char xbuf[G_ASCII_DTOSTR_BUF_SIZE], ybuf[G_ASCII_DTOSTR_BUF_SIZE];
    switch (type) {
    case ARK_WPE_SCROLL_TO:
    case ARK_WPE_SCROLL_BY:
        g_ascii_dtostr(xbuf, sizeof(xbuf), x);
        g_ascii_dtostr(ybuf, sizeof(ybuf), y);
        allocated = g_strdup_printf("window.%s({left:%s,top:%s,behavior:'instant'})",
            type == ARK_WPE_SCROLL_TO ? "scrollTo" : "scrollBy", xbuf, ybuf);
        script = allocated;
        break;
    case ARK_WPE_PAGE_UP:
        script = edge
            ? "window.scrollTo({left:window.scrollX,top:0,behavior:'instant'})"
            : "window.scrollBy({left:0,top:-window.innerHeight,behavior:'instant'})";
        break;
    case ARK_WPE_PAGE_DOWN:
        script = edge
            ? "window.scrollTo({left:window.scrollX,top:(document.scrollingElement || document.documentElement).scrollHeight,behavior:'instant'})"
            : "window.scrollBy({left:0,top:window.innerHeight,behavior:'instant'})";
        break;
    default:
        return;
    }

    /* A separate script world keeps page scripts from replacing these functions. */
    ArkWpeJsRequest *request = g_new0(ArkWpeJsRequest, 1);
    webkit_web_view_evaluate_javascript(a->web, script, -1, "arkweb-scroll", NULL,
        NULL, javascript_finished, request);
    g_free(allocated);
}

void ark_wpe_stop(ArkWpe *a)
{
    if (a)
        webkit_web_view_stop_loading(a->web);
}

/* Returned strings belong to WebKit and may be NULL. */
const char *ark_wpe_get_uri(ArkWpe *a)
{
    return a ? webkit_web_view_get_uri(a->web) : NULL;
}

const char *ark_wpe_get_title(ArkWpe *a)
{
    return a ? webkit_web_view_get_title(a->web) : NULL;
}

int ark_wpe_can_go_forward(ArkWpe *a)
{
    return a && webkit_web_view_can_go_forward(a->web);
}

void ark_wpe_go_forward(ArkWpe *a)
{
    if (a && webkit_web_view_can_go_forward(a->web))
        webkit_web_view_go_forward(a->web);
}

static WebKitBackForwardListItem *history_item(ArkWpe *a, int steps)
{
    if (!a)
        return NULL;
    WebKitBackForwardList *list = webkit_web_view_get_back_forward_list(a->web);
    return list ? webkit_back_forward_list_get_nth_item(list, steps) : NULL;
}

int ark_wpe_can_go_steps(ArkWpe *a, int steps)
{
    return history_item(a, steps) != NULL;
}

void ark_wpe_go_steps(ArkWpe *a, int steps)
{
    if (!steps)
        return;
    WebKitBackForwardListItem *item = history_item(a, steps);
    if (item)
        webkit_web_view_go_to_back_forward_list_item(a->web, item);
}

void ark_wpe_reload(ArkWpe *a)
{
    if (a)
        webkit_web_view_reload(a->web);
}

int ark_wpe_can_go_back(ArkWpe *a)
{
    return a && webkit_web_view_can_go_back(a->web);
}

void ark_wpe_go_back(ArkWpe *a)
{
    if (a && webkit_web_view_can_go_back(a->web))
        webkit_web_view_go_back(a->web);
}

static gboolean valid_base64(const char *data, size_t size)
{
    size_t symbols = 0;
    unsigned int padding = 0;
    for (size_t i = 0; i < size; ++i) {
        unsigned char ch = (unsigned char)data[i];
        if (g_ascii_isspace(ch))
            continue;
        ++symbols;
        if (ch == '=') {
            if (++padding > 2)
                return FALSE;
        } else if (padding || !(g_ascii_isalnum(ch) || ch == '+' || ch == '/'))
            return FALSE;
    }
    return symbols % 4 == 0;
}

int ark_wpe_load_data(ArkWpe *a, const char *data, size_t size, const char *mime_type,
    const char *encoding, const char *base_url, const char *history_url)
{
    if (!a || !data)
        return -1;
    /* WebKit's load_bytes has no independent history URL. */
    if (history_url && *history_url &&
        !(g_str_equal(history_url, "about:blank") && (!base_url || !*base_url)))
        return -1;

    const char *mime = mime_type && *mime_type ? mime_type : NULL;
    const char *base = base_url && *base_url ? base_url : NULL;
    const char *charset = encoding && *encoding ? encoding : NULL;
    GBytes *bytes = NULL;
    if (charset && !g_ascii_strcasecmp(charset, "base64")) {
        if (!valid_base64(data, size))
            return -1;
        char *encoded = g_strndup(data, size);
        gsize decoded_size = 0;
        guchar *decoded = g_base64_decode(encoded, &decoded_size);
        g_free(encoded);
        bytes = g_bytes_new_take(decoded, decoded_size);
        charset = NULL; /* WebKit defaults to UTF-8. */
    } else if (size)
        bytes = g_bytes_new(data, size);

    if (!bytes || !g_bytes_get_size(bytes)) {
        if (bytes)
            g_bytes_unref(bytes);
        /* This WebKit version rejects zero-length GBytes. */
        if (mime && g_ascii_strcasecmp(mime, "text/html"))
            return -1;
        webkit_web_view_load_html(a->web, "", base);
        return 0;
    }
    webkit_web_view_load_bytes(a->web, bytes, mime, charset, base);
    g_bytes_unref(bytes);
    return 0;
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

int ark_wpe_focus(ArkWpe *a, int focused)
{
    if (!a)
        return 0;
    WPEView *view = webkit_web_view_get_wpe_view(a->web);
    if (!view)
        return 0;
    if (focused)
        wpe_view_focus_in(view);
    else
        wpe_view_focus_out(view);
    return 1;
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
    ark_wpe_touch_cancel(a);
    g_hash_table_unref(a->touches);
    ark_wpe_set_frame_callback(a, NULL, NULL);
    g_signal_handlers_disconnect_by_data(webkit_web_view_get_find_controller(a->web), a);
    if (a->content) {
        g_signal_handlers_disconnect_by_data(a->content, a);
        if (a->message_ready)
            webkit_user_content_manager_unregister_script_message_handler(a->content, "arkweb", NULL);
        if (a->metrics_script) {
            webkit_user_content_manager_remove_script(a->content, a->metrics_script);
            webkit_user_script_unref(a->metrics_script);
        }
        if (a->bridge_script) {
            webkit_user_content_manager_remove_script(a->content, a->bridge_script);
            webkit_user_script_unref(a->bridge_script);
        }
    }
    g_signal_handlers_disconnect_by_data(a->web, a);
    webkit_web_view_stop_loading(a->web);
    g_object_unref(a->web);
    g_free(a);
}

void ark_wpe_set_zoom(ArkWpe *a, double factor)
{
    if (a && isfinite(factor) && factor >= 0.01 && factor <= 100.0)
        webkit_web_view_set_zoom_level(a->web, factor);
}

double ark_wpe_get_zoom(ArkWpe *a)
{
    return a ? webkit_web_view_get_zoom_level(a->web) : 1.0;
}

void ark_wpe_set_find_callback(ArkWpe *a, ArkWpeFindCallback callback)
{
    if (a)
        a->find_callback = callback;
}

void ark_wpe_find_clear(ArkWpe *a)
{
    if (!a || !a->finding)
        return;
    a->finding = FALSE;
    a->find_count = 0;
    a->find_index = 0;
    webkit_find_controller_search_finish(webkit_web_view_get_find_controller(a->web));
}

void ark_wpe_find_all(ArkWpe *a, const char *text)
{
    if (!a)
        return;
    ark_wpe_find_clear(a);
    if (!text || !*text) {
        if (a->find_callback)
            a->find_callback(a->data, 0, 0, 1);
        return;
    }
    a->finding = TRUE;
    webkit_find_controller_search(webkit_web_view_get_find_controller(a->web), text,
        WEBKIT_FIND_OPTIONS_CASE_INSENSITIVE | WEBKIT_FIND_OPTIONS_WRAP_AROUND, G_MAXINT);
}

void ark_wpe_find_next(ArkWpe *a, int forward)
{
    if (!a || !a->finding || !a->find_count)
        return;
    if (forward)
        a->find_index = a->find_index + 1 == a->find_count ? 0 : a->find_index + 1;
    else
        a->find_index = a->find_index ? a->find_index - 1 : a->find_count - 1;
    WebKitFindController *find = webkit_web_view_get_find_controller(a->web);
    if (forward)
        webkit_find_controller_search_next(find);
    else
        webkit_find_controller_search_previous(find);
    /* WebKit reports the match count, but does not expose the active ordinal. */
    if (a->find_callback)
        a->find_callback(a->data, (int)a->find_index, (int)a->find_count, 1);
}

int ark_wpe_set_message_callback(ArkWpe *a, ArkWpeMessage callback)
{
    if (!a || !a->message_ready)
        return 0;
    a->message = callback;
    return 1;
}

void ark_wpe_set_bridge_script(ArkWpe *a, const char *script)
{
    if (!a || !a->message_ready)
        return;
    if (a->bridge_script) {
        webkit_user_content_manager_remove_script(a->content, a->bridge_script);
        webkit_user_script_unref(a->bridge_script);
        a->bridge_script = NULL;
    }
    if (!script || !*script)
        return;
    a->bridge_script = webkit_user_script_new(script, WEBKIT_USER_CONTENT_INJECT_TOP_FRAME,
        WEBKIT_USER_SCRIPT_INJECT_AT_DOCUMENT_START, NULL, NULL);
    webkit_user_content_manager_add_script(a->content, a->bridge_script);
    /* Also update the currently loaded document, when JavaScript is enabled. */
    webkit_web_view_evaluate_javascript(a->web, script, -1, NULL, NULL, NULL, NULL, NULL);
}

void ark_wpe_set_storage(ArkWpe *a, int enabled)
{
    if (a)
        webkit_settings_set_enable_html5_local_storage(webkit_web_view_get_settings(a->web), !!enabled);
}

void ark_wpe_set_images(ArkWpe *a, int enabled)
{
    if (a)
        webkit_settings_set_auto_load_images(webkit_web_view_get_settings(a->web), !!enabled);
}

void ark_wpe_set_fonts(ArkWpe *a, unsigned int proportional, unsigned int monospace)
{
    if (!a)
        return;
    WebKitSettings *settings = webkit_web_view_get_settings(a->web);
    webkit_settings_set_default_font_size(settings, proportional);
    webkit_settings_set_default_monospace_font_size(settings, monospace);
}

void ark_wpe_set_charset(ArkWpe *a, const char *charset)
{
    if (a && charset && *charset)
        webkit_settings_set_default_charset(webkit_web_view_get_settings(a->web), charset);
}
