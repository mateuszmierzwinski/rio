/* Firefox's audio library (cubeb) loads libpulse.so.0 with dlopen and looks
 * up these 66 names, refusing it if any one is missing (plan E3.4); mpv links
 * the rest named here. All of them must resolve. */
#include <dlfcn.h>
#include <stdio.h>

#include "check.h"

static const char *const names[] = {
    "pa_channel_map_can_balance", "pa_channel_map_init", "pa_context_connect", "pa_context_disconnect",
    "pa_context_drain", "pa_context_get_server_info", "pa_context_get_sink_info_by_name",
    "pa_context_get_sink_info_list", "pa_context_get_sink_input_info", "pa_context_get_source_info_list",
    "pa_context_get_state", "pa_context_new", "pa_context_rttime_new", "pa_context_set_sink_input_volume",
    "pa_context_set_state_callback", "pa_context_unref", "pa_cvolume_set", "pa_cvolume_set_balance",
    "pa_frame_size", "pa_operation_get_state", "pa_operation_unref", "pa_proplist_gets", "pa_rtclock_now",
    "pa_stream_begin_write", "pa_stream_cancel_write", "pa_stream_connect_playback", "pa_stream_cork",
    "pa_stream_disconnect", "pa_stream_get_channel_map", "pa_stream_get_index", "pa_stream_get_latency",
    "pa_stream_get_sample_spec", "pa_stream_get_state", "pa_stream_get_time", "pa_stream_new",
    "pa_stream_set_state_callback", "pa_stream_set_write_callback", "pa_stream_unref",
    "pa_stream_update_timing_info", "pa_stream_write", "pa_sw_volume_from_linear", "pa_threaded_mainloop_free",
    "pa_threaded_mainloop_get_api", "pa_threaded_mainloop_in_thread", "pa_threaded_mainloop_lock",
    "pa_threaded_mainloop_new", "pa_threaded_mainloop_signal", "pa_threaded_mainloop_start",
    "pa_threaded_mainloop_stop", "pa_threaded_mainloop_unlock", "pa_threaded_mainloop_wait", "pa_usec_to_bytes",
    "pa_stream_set_read_callback", "pa_stream_connect_record", "pa_stream_readable_size",
    "pa_stream_writable_size", "pa_stream_peek", "pa_stream_drop", "pa_stream_get_buffer_attr",
    "pa_stream_get_device_name", "pa_context_set_subscribe_callback", "pa_context_subscribe",
    "pa_mainloop_api_once", "pa_get_library_version", "pa_channel_map_init_auto", "pa_stream_set_name",
    /* mpv's, beyond cubeb's */
    "pa_stream_new_extended", "pa_format_info_new", "pa_format_info_free", "pa_format_info_set_sample_format",
    "pa_format_info_set_rate", "pa_format_info_set_channels", "pa_format_info_set_channel_map",
    "pa_format_info_valid", "pa_stream_set_latency_update_callback", "pa_stream_set_underflow_callback",
    "pa_stream_flush", "pa_stream_get_timing_info", "pa_stream_is_suspended", "pa_context_errno",
    "pa_context_get_protocol_version", "pa_context_get_server_protocol_version", "pa_context_set_sink_input_mute",
    "pa_cvolume_avg", "pa_proplist_new", "pa_proplist_sets", "pa_proplist_free", "pa_channel_map_has_position",
    "pa_bytes_to_usec", "pa_strerror", "pa_threaded_mainloop_wait",
    /* the simple API */
    "pa_simple_new", "pa_simple_write", "pa_simple_drain", "pa_simple_free", "pa_simple_get_latency",
};

/* Internal names a program might well define itself: none may leave the library. */
static const char *const hidden[] = {"notify", "loop_init", "loop_iterate", "stream_open", "stream_write",
                                     "operation_new", "context_fail", "convert_frames", "rio_pulse_device"};

int main(int argc, char **argv) {
    void *lib = dlopen(argc > 1 ? argv[1] : "userland/soundd/pulse/libpulse.so.0", RTLD_LAZY);
    CHECK(lib != NULL);
    for (size_t i = 0; lib != NULL && i < sizeof names / sizeof names[0]; i++) {
        if (dlsym(lib, names[i]) == NULL) {
            fprintf(stderr, "missing: %s\n", names[i]);
            check_failures++;
        }
    }
    for (size_t i = 0; lib != NULL && i < sizeof hidden / sizeof hidden[0]; i++) {
        if (dlsym(lib, hidden[i]) != NULL) {
            fprintf(stderr, "exported: %s\n", hidden[i]);
            check_failures++;
        }
    }
    return check_failures != 0;
}
