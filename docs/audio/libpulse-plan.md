# RIO's libpulse: the async API's surface (plan E3.4)

Status: working plan, 2026-12-21. The simple API is done (`refs/audio/2026-12-21-libpulse-simple.txt`); this is the
asynchronous core API that mpv and Firefox (through cubeb) use, written from PulseAudio's documented interface (clean
room, MIT; Matt's decision of 2026-12-21), onto soundd's streams.

## What the two programs call (read from their sources, 2026-12-21)

**cubeb `dlopen`s `libpulse.so.0` and looks up 66 names, failing if any one is missing**, so every one exists here,
even the four it never calls:

pa_channel_map_can_balance, pa_channel_map_init, pa_context_connect, pa_context_disconnect, pa_context_drain,
pa_context_get_server_info, pa_context_get_sink_info_by_name, pa_context_get_sink_info_list,
pa_context_get_sink_input_info, pa_context_get_source_info_list, pa_context_get_state, pa_context_new,
pa_context_rttime_new, pa_context_set_sink_input_volume, pa_context_set_state_callback, pa_context_unref,
pa_cvolume_set, pa_cvolume_set_balance, pa_frame_size, pa_operation_get_state, pa_operation_unref, pa_proplist_gets,
pa_rtclock_now, pa_stream_begin_write, pa_stream_cancel_write, pa_stream_connect_playback, pa_stream_cork,
pa_stream_disconnect, pa_stream_get_channel_map, pa_stream_get_index, pa_stream_get_latency, pa_stream_get_sample_spec,
pa_stream_get_state, pa_stream_get_time, pa_stream_new, pa_stream_set_state_callback, pa_stream_set_write_callback,
pa_stream_unref, pa_stream_update_timing_info, pa_stream_write, pa_sw_volume_from_linear, pa_threaded_mainloop_free,
pa_threaded_mainloop_get_api, pa_threaded_mainloop_in_thread, pa_threaded_mainloop_lock, pa_threaded_mainloop_new,
pa_threaded_mainloop_signal, pa_threaded_mainloop_start, pa_threaded_mainloop_stop, pa_threaded_mainloop_unlock,
pa_threaded_mainloop_wait, pa_usec_to_bytes, pa_stream_set_read_callback, pa_stream_connect_record,
pa_stream_readable_size, pa_stream_writable_size, pa_stream_peek, pa_stream_drop, pa_stream_get_buffer_attr,
pa_stream_get_device_name, pa_context_set_subscribe_callback, pa_context_subscribe, pa_mainloop_api_once,
pa_get_library_version, pa_channel_map_init_auto, pa_stream_set_name.

**mpv also calls:** pa_stream_new_extended (with pa_format_info: _new, _free, _set_sample_format, _set_rate,
_set_channels, _set_channel_map, _valid), pa_stream_set_latency_update_callback, pa_stream_set_underflow_callback,
pa_stream_flush, pa_stream_get_timing_info, pa_stream_is_suspended, pa_context_errno,
pa_context_get_protocol_version, pa_context_get_server_protocol_version, pa_context_set_sink_input_mute,
pa_cvolume_reset, pa_cvolume_avg, pa_proplist_new, pa_proplist_sets, pa_proplist_free, pa_channel_map_has_position,
pa_bytes_to_usec, pa_strerror.

## The constraint that shapes it: layouts programs read

Programs compiled against PulseAudio's headers read these structures' fields directly, so their layouts here must
be the ABI's exactly: `pa_mainloop_api` (a vtable: cubeb calls `time_free` through it), `pa_timing_info`,
`pa_sink_info`, `pa_source_info`, `pa_server_info`, `pa_sink_input_info`, `pa_cvolume`, `pa_channel_map`,
`pa_format_info`, `pa_sample_spec`, `pa_buffer_attr`. They are taken from the API's published documentation
(field names, types and order), checked with a program built against PulseAudio's real headers on the Linux oracle
printing `sizeof` and `offsetof` for each, compared with ours: interface facts only.

## How it maps onto soundd

- A threaded mainloop is a thread that, every few milliseconds or when soundd frees room (the slot's shared futex),
  calls each playback stream's write callback with the writable size, holding the mainloop's lock, as PulseAudio's does.
- A context connects at once (soundd's streams area is there or not: READY or FAILED); a stream is a soundd slot.
- `cork` pauses the slot (a flag in its reserved words that soundd honours: silence, `read` kept); `flush` drops what
  the program has not yet written past; latency is the slot's queued frames.
- Server, sink and sink-input info describe the one sink (the jack, 48 kHz stereo); volume is the slot's gain.
- Recording: `PA_ERR_NOTSUPPORTED` (no capture path); subscriptions succeed and never fire.

## Order

1. Headers with the layouts above; the oracle check of every `sizeof` and `offsetof`.
2. Threaded mainloop, context, stream playback (write callback, write, begin/cancel write, writable size, latency,
   timing, cork, flush), operations.
3. Info queries, volume, proplist, format info, channel maps, the rest of cubeb's 66.
4. A test program written as mpv's output is; then mpv and librespot built for the board (librespot needs a Rust
   toolchain on the workstation: Matt's word first).
