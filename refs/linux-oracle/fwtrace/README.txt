# A8.5, 2026-12-19: the firmware's own trace after each ladder test, as the driver's debugfs decodes it
# (/sys/kernel/debug/dri/0/pvr_fw/trace_0), with every group on (trace_mask 0x80007ffe) on the same oracle as ../regs.
# The buffer is a ring: each file is the END of its test, about 2,500 entries, and may begin with what came before it.
# trace_1 was empty: this firmware has one thread. [n] is the firmware's timer. xz -d to read.
# T1-T5 passed with the golden checksums with the trace on.
