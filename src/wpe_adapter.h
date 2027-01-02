#pragma once
#include <stdint.h>
#include <stddef.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct ArkWpe ArkWpe;
typedef void (*ArkWpeEvent)(void *data, int event, const char *uri);
ArkWpe *ark_wpe_create(ArkWpeEvent event, void *data);
typedef enum {
    ARK_WPE_LOAD_ERROR,
    ARK_WPE_LOAD_PROGRESS,
    ARK_WPE_PAGE_TITLE
} ArkWpeNotification;
typedef void (*ArkWpeNotify)(void *data, ArkWpeNotification kind, int value, const char *text, const char *uri);
void ark_wpe_set_notify(ArkWpe *, ArkWpeNotify);
typedef void (*ArkWpeFrame)(void *data, const char *rgba, uint32_t width, uint32_t height);
void ark_wpe_set_frame_callback(ArkWpe *, ArkWpeFrame, void *data);
typedef enum {
    ARK_WPE_TOUCH_DOWN,
    ARK_WPE_TOUCH_MOVE,
    ARK_WPE_TOUCH_UP
} ArkWpeTouchType;
void ark_wpe_touch(ArkWpe *, ArkWpeTouchType, int32_t id, double x, double y);
void ark_wpe_touch_cancel(ArkWpe *);
void ark_wpe_mouse(ArkWpe *, int x, int y, int button, int action, int count);
void ark_wpe_wheel(ArkWpe *, double x, double y, double delta_x, double delta_y);
int ark_wpe_key(ArkWpe *, int32_t key_code, int32_t action);
void ark_wpe_reset_input(ArkWpe *);
typedef void (*ArkWpeFindCallback)(void *data, int active, int count, int done);
void ark_wpe_set_find_callback(ArkWpe *, ArkWpeFindCallback);
void ark_wpe_find_all(ArkWpe *, const char *text);
void ark_wpe_find_clear(ArkWpe *);
void ark_wpe_find_next(ArkWpe *, int forward);
typedef void (*ArkWpeMessage)(void *data, void *value);
int ark_wpe_set_message_callback(ArkWpe *, ArkWpeMessage);
void ark_wpe_set_bridge_script(ArkWpe *, const char *script);
void ark_wpe_set_storage(ArkWpe *, int enabled);
void ark_wpe_set_images(ArkWpe *, int enabled);
void ark_wpe_set_fonts(ArkWpe *, unsigned int proportional, unsigned int monospace);
void ark_wpe_set_charset(ArkWpe *, const char *charset);
void ark_wpe_set_zoom(ArkWpe *, double factor);
double ark_wpe_get_zoom(ArkWpe *);
void ark_wpe_set_javascript(ArkWpe *, int enabled);
void ark_wpe_set_user_agent(ArkWpe *, const char *user_agent);
const char *ark_wpe_get_user_agent(ArkWpe *);
typedef void (*ArkWpeJsResult)(void *data, const char *json, const char *error);
void ark_wpe_execute_javascript(ArkWpe *, const char *code, ArkWpeJsResult, void *data);
typedef enum {
    ARK_WPE_SCROLL_TO,
    ARK_WPE_SCROLL_BY,
    ARK_WPE_PAGE_UP,
    ARK_WPE_PAGE_DOWN
} ArkWpeScrollType;
void ark_wpe_scroll(ArkWpe *, ArkWpeScrollType, double x, double y, int edge);
void ark_wpe_stop(ArkWpe *);
const char *ark_wpe_get_uri(ArkWpe *);
const char *ark_wpe_get_title(ArkWpe *);
int ark_wpe_can_go_forward(ArkWpe *);
void ark_wpe_go_forward(ArkWpe *);
int ark_wpe_can_go_steps(ArkWpe *, int steps);
void ark_wpe_go_steps(ArkWpe *, int steps);
void ark_wpe_reload(ArkWpe *);
int ark_wpe_can_go_back(ArkWpe *);
void ark_wpe_go_back(ArkWpe *);
int ark_wpe_load_data(ArkWpe *, const char *data, size_t size, const char *mime_type,
    const char *encoding, const char *base_url, const char *history_url);
void ark_wpe_load(ArkWpe *, const char *uri);
void ark_wpe_resize(ArkWpe *, uint32_t width, uint32_t height);
int ark_wpe_focus(ArkWpe *, int focused);
void ark_wpe_visible(ArkWpe *, int visible);
void ark_wpe_destroy(ArkWpe *);
#ifdef __cplusplus
}
#endif
