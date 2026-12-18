# A8.1, 2026-12-18: strace 6.13 -f -v -X raw -s 256 -tt per ladder test, on the Linux oracle
# (7.3.9 + 0001-0008, GPU dtb, Mesa 26.3.2, PVR_I_WANT_A_BROKEN_VULKAN_DRIVER=1); every test exited 0.
# ioctl arguments are printed as their bytes (size from the request number); pointers inside are not followed.
# <test>.txt.xz: the trace (xz -d to read); <test>.out: the test's own JSON line.
t1_instance: 5471 lines, 2199 ioctl calls
t2_buffer: 735 lines, 216 ioctl calls
t3_transfer: 755 lines, 233 ioctl calls
t4_compute: 748 lines, 226 ioctl calls
t5_triangle: 1108 lines, 540 ioctl calls
# SSH_CLIENT/SSH_CONNECTION values (the laptop's LAN address) are replaced by "(removed)".
