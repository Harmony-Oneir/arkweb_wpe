#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct ArkWpe ArkWpe;
typedef void (*ArkWpeEvent)(void *data, int event, const char *uri);
ArkWpe *ark_wpe_create(ArkWpeEvent event, void *data);
typedef void (*ArkWpeFrame)(void *data, const char *rgba, uint32_t width, uint32_t height);
void ark_wpe_set_frame_callback(ArkWpe *, ArkWpeFrame, void *data);
void ark_wpe_load(ArkWpe *, const char *uri);
void ark_wpe_resize(ArkWpe *, uint32_t width, uint32_t height);
void ark_wpe_visible(ArkWpe *, int visible);
void ark_wpe_destroy(ArkWpe *);
#ifdef __cplusplus
}
#endif
