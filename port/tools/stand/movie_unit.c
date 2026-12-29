#include "memory_switch.h"
#include "movie_unit_switch.h"

#include <libavutil/hwcontext.h>

int movie_unit_open(MovieUnit *unit) { return av_hwdevice_ctx_create(&unit->device, AV_HWDEVICE_TYPE_NVTEGRA, NULL, NULL, 0); }
void movie_unit_close(MovieUnit *unit) { av_buffer_unref(&unit->device); }
int movie_unit_copy(AVFrame *to, const AVFrame *from) { return av_hwframe_transfer_data(to, from, 0); }
void movie_unit_enter(void) {}
void movie_unit_leave(void) {}
void switch_movie_counted(bool opened) {}
