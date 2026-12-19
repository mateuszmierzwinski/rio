# A8.4 and the KCCB/FWCCB half of A8.5, 2026-12-19: every register access and every firmware command, from probe
# through T5, on the Linux oracle (7.3.9 + 0001-0009, GPU dtb, Mesa 26.3.2; powervr loaded with rio_trace=1).
# Recorded by patch 0009 inside the driver's accessors, through ftrace; entries-in-buffer equals entries-written in
# each file: nothing was lost. Times are seconds of the monotonic clock. xz -d to read (probe.log is plain).
#
#   <time> <function>: rio-reg r32|r64|w32|w64 <offset> <value>
#   <time> <function>: rio-reg p32|p64 <offset> want <v> mask <m> got <v> rc <n>      a poll, its last value only
#   <time> <function>: rio-ccb kccb|fwccb slot <n> type <t> size <n>, then its raw bytes, 32 a line, little-endian
#
# probe.log is the module's load: the core ID, the firmware processor's start, and the firmware coming up.
# No FWCCB command arrived in probe or T1-T5: the firmware never asked the host for anything there.
# probe.log: 36 register accesses
# t1_instance.log: 4688 register accesses, 758 kccb commands
# t2_buffer.log: 459 register accesses, 71 kccb commands
# t3_transfer.log: 505 register accesses, 77 kccb commands
# t4_compute.log: 517 register accesses, 74 kccb commands
# t5_triangle.log: 991 register accesses, 148 kccb commands
# The five checksums equal the golden ones (../ladder): tracing disturbed nothing.
#
# A command's type is 0x2abc0000 + its number in the driver's pvr_rogue_fwif.h (ROGUE_FWIF_KCCB_CMD_*). Seen in T1-T5:
#   65 KICK                       23     66 MMUCACHE   939     6a CLEANUP   138     6b POW   18
#   75 COMBINED_GEOM_FRAG_KICK    10
