# A8.3, 2026-12-18: ftrace 'function' tracer over every powervr function (set_ftrace_filter ':mod:powervr', 298 functions),
# one ladder test per trace, buffer cleared between tests, on the Linux oracle (7.3.9 + 0001-0008, Mesa 26.3.2).
# entries-in-buffer equals entries-written in each: nothing was lost. xz -d to read.
t1_instance: 59872 calls, 126 distinct pvr_ functions
t2_buffer: 7045 calls, 121 distinct pvr_ functions
t3_transfer: 6591 calls, 152 distinct pvr_ functions
t4_compute: 11569 calls, 162 distinct pvr_ functions
t5_triangle: 14964 calls, 154 distinct pvr_ functions
