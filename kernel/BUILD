load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_library", "cc_test")
load("@rules_shell//shell:sh_test.bzl", "sh_test")
load("//:version.bzl", "RIO_VERSION")
load("//testdata/fuzz:fuzz_corpus.bzl", "fuzz_corpus")
load(":riscv_minikern.bzl", "kernel_binary", "kernel_image", "musl_binary", "user_binary", "user_image")

# minikern for RISC-V — a from-scratch kernel for the StarFive JH7110
# (SiFive U74), implementing Linux's syscall interface so that Go binaries
# run unchanged. The migration of github.com/mateuszmierzwinski/arm_minikern
# off 32-bit ARM; see README.md and TASKS.md.
package(default_visibility = ["//visibility:private"])

exports_files(["src/arch/riscv/link.ld"])

# ── portable code: the same sources build for the host and for the board ───
#
# Every target here is architecture-neutral by construction — src/core
# includes nothing from arch/ or board/ — which is why the host tests below
# run on day one of the port rather than at the end of it.

# KDL's command registry, parser and dispatcher (plan K3.4): pure, host-tested.
cc_library(
    name = "kdl_cmd",
    srcs = ["src/core/kdl_cmd.c"],
    hdrs = ["src/core/kdl_cmd.h"],
    strip_include_prefix = "src",
    deps = [
        ":core_boot",
        ":kdl_io",
    ],
)

cc_test(
    name = "kdl_cmd_test",
    size = "small",
    srcs = ["test/kdl_cmd_test.c"],
    deps = [
        ":kdl_cmd",
        ":kdl_io",
        ":ktest",
    ],
)

# The bytes that break into KDL (plan K3.2): pure, host-tested.
cc_library(
    name = "kdl_break",
    srcs = ["src/core/kdl_break.c"],
    hdrs = ["src/core/kdl_break.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "kdl_break_test",
    size = "small",
    srcs = ["test/kdl_break_test.c"],
    deps = [
        ":kdl_break",
        ":ktest",
    ],
)

# `--define=minikern_hardened=1`: a kernel without the debugger (plan K3.11).
config_setting(
    name = "hardened",
    define_values = {"minikern_hardened": "1"},
)

# Names for addresses and the walk of a stack (plan K3.7): pure, host-tested.
cc_library(
    name = "ksyms",
    srcs = ["src/core/ksyms.c"],
    hdrs = ["src/core/ksyms.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "ksyms_test",
    size = "small",
    srcs = ["test/ksyms_test.c"],
    deps = [
        ":ksyms",
        ":ktest",
    ],
)

cc_library(
    name = "unwind",
    srcs = ["src/core/unwind.c"],
    hdrs = ["src/core/unwind.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "unwind_test",
    size = "small",
    srcs = ["test/unwind_test.c"],
    deps = [
        ":ktest",
        ":unwind",
    ],
)

# Areas, the kernel's memory objects (plan K2): the pure part, host-tested.
cc_library(
    name = "area",
    srcs = ["src/core/area.c"],
    hdrs = ["src/core/area.h"],
    strip_include_prefix = "src",
    deps = [
        ":core_boot",
        ":kobject",
    ],
)

cc_test(
    name = "area_test",
    size = "small",
    srcs = ["test/area_test.c"],
    deps = [
        ":area",
        ":ktest",
    ],
)

# Fences and sync objects (plan C6.3): pure, host-tested.
cc_library(
    name = "syncobj",
    srcs = ["src/core/syncobj.c"],
    hdrs = ["src/core/syncobj.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_test(
    name = "syncobj_test",
    size = "small",
    srcs = ["test/syncobj_test.c"],
    deps = [
        ":ktest",
        ":syncobj",
    ],
)

# The SoC's DMA controller, for the tests of areas.
cc_library(
    name = "drivers_dmac",
    srcs = ["src/drivers/dmac_jh7110.c"],
    hdrs = ["src/drivers/dmac_jh7110.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":core_boot",
        ":drivers_gpio",
    ],
)

# The GPU (plan C). The pure part: its firmware's image, and what it says of
# the core.
cc_library(
    name = "pvr_pure",
    srcs = [
        "src/drivers/pvr/pvr_ccb.c",
        "src/drivers/pvr/pvr_cccb.c",
        "src/drivers/pvr/pvr_dump.c",
        "src/drivers/pvr/pvr_fwheap.c",
        "src/drivers/pvr/pvr_fwimage.c",
        "src/drivers/pvr/pvr_fwtrace.c",
        "src/drivers/pvr/pvr_heaps.c",
        "src/drivers/pvr/pvr_limits.c",
        "src/drivers/pvr/pvr_mmu.c",
        "src/drivers/pvr/pvr_rt_math.c",
        "src/drivers/pvr/pvr_vm.c",
    ],
    hdrs = [
        "src/drivers/pvr/pvr_ccb.h",
        "src/drivers/pvr/pvr_cccb.h",
        "src/drivers/pvr/pvr_dump.h",
        "src/drivers/pvr/pvr_fwheap.h",
        "src/drivers/pvr/pvr_fwimage.h",
        "src/drivers/pvr/pvr_fwtrace.h",
        "src/drivers/pvr/pvr_heaps.h",
        "src/drivers/pvr/pvr_limits.h",
        "src/drivers/pvr/pvr_mmu.h",
        "src/drivers/pvr/pvr_rt_math.h",
        "src/drivers/pvr/pvr_vm.h",
    ],
    strip_include_prefix = "src",
    deps = [
        ":area",
        ":core_boot",
        ":kfmt",
        "//third_party/c/powervr",
    ],
)

cc_test(
    name = "pvr_fwimage_test",
    size = "small",
    srcs = ["test/pvr_fwimage_test.c"],
    deps = [
        ":ktest",
        ":pvr_pure",
    ],
)

cc_test(
    name = "pvr_ccb_test",
    size = "small",
    srcs = ["test/pvr_ccb_test.c"],
    deps = [
        ":ktest",
        ":pvr_pure",
    ],
)

cc_test(
    name = "pvr_fwtrace_test",
    size = "small",
    srcs = ["test/pvr_fwtrace_test.c"],
    deps = [
        ":ktest",
        ":pvr_pure",
    ],
)

cc_test(
    name = "pvr_fwheap_test",
    size = "small",
    srcs = ["test/pvr_fwheap_test.c"],
    deps = [
        ":ktest",
        ":pvr_pure",
    ],
)

cc_test(
    name = "pvr_vm_test",
    size = "small",
    srcs = ["test/pvr_vm_test.c"],
    deps = [
        ":ktest",
        ":pvr_pure",
    ],
)

cc_test(
    name = "pvr_cccb_test",
    size = "small",
    srcs = ["test/pvr_cccb_test.c"],
    deps = [
        ":ktest",
        ":pvr_pure",
    ],
)

cc_test(
    name = "pvr_rt_math_test",
    size = "small",
    srcs = ["test/pvr_rt_math_test.c"],
    deps = [
        ":ktest",
        ":pvr_pure",
    ],
)

cc_test(
    name = "pvr_mmu_test",
    size = "small",
    srcs = ["test/pvr_mmu_test.c"],
    deps = [
        ":ktest",
        ":pvr_pure",
    ],
)

# Registers with their record, power, the core's id.
cc_library(
    name = "drivers_pvr",
    srcs = [
        "src/drivers/pvr/pvr_cmd.c",
        "src/drivers/pvr/pvr_fw.c",
        "src/drivers/pvr/pvr_gpu.c",
        "src/drivers/pvr/pvr_kdl.c",
        "src/drivers/pvr/pvr_power.c",
        "src/drivers/pvr/pvr_regs.c",
        "src/drivers/pvr/pvr_start.c",
    ],
    hdrs = [
        "src/drivers/pvr/pvr_cmd.h",
        "src/drivers/pvr/pvr_fw.h",
        "src/drivers/pvr/pvr_gpu.h",
        "src/drivers/pvr/pvr_kdl.h",
        "src/drivers/pvr/pvr_power.h",
        "src/drivers/pvr/pvr_regs.h",
        "src/drivers/pvr/pvr_start.h",
    ],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":core_boot",
        ":drivers_gpio",
        ":drivers_pmu",
        ":kdl_cmd",
        ":kdl_io",
        ":kernel_areas",
        ":kfmt",
        ":pvr_pure",
    ],
)

# The JH7110's power domains.
cc_library(
    name = "drivers_pmu",
    srcs = ["src/drivers/pmu_jh7110.c"],
    hdrs = [
        "src/drivers/mmio_poll.h",
        "src/drivers/pmu_jh7110.h",
    ],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":core_boot",
    ],
)

# Areas over the machine's memory: the pool, the flush, the commands.
cc_library(
    name = "kernel_areas",
    srcs = [
        "src/kernel/areas.c",
        "src/kernel/dmamem.c",
    ],
    hdrs = [
        "src/kernel/areas.h",
        "src/kernel/dmamem.h",
    ],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":area",
        ":console",
        ":core_boot",
        ":drivers_ccache",
        ":kdl_cmd",
        ":kdl_io",
        ":kernel_mem",
        ":klock",
        ":pgtable",
        ":kfmt",
    ],
)

# The empty table a kernel's first link carries (riscv_minikern.bzl).
genrule(
    name = "ksyms_none",
    outs = ["ksyms_none.S"],
    cmd = "$(location //kernel/toolchain:ksyms.sh) > $@",
    tools = ["//kernel/toolchain:ksyms.sh"],
)

# KDL itself: the ways in, the other harts, the prompt (plan K3.2, K3.3).
cc_library(
    name = "kernel_kdl",
    srcs = ["src/kernel/kdl.c"],
    hdrs = ["src/kernel/kdl.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":core_boot",
        ":kdl_break",
        ":kdl_cmd",
        ":kdl_io",
    ],
)

# KDL's polled console (plan K3.1): pure, host-tested against a fake 16550.
cc_library(
    name = "kdl_io",
    srcs = ["src/core/kdl_io.c"],
    hdrs = ["src/core/kdl_io.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "kdl_io_test",
    size = "small",
    srcs = ["test/kdl_io_test.c"],
    deps = [
        ":kdl_io",
        ":ktest",
    ],
)

# Named kernel objects (plan K1, docs/kernel/objects.md): pure, host-tested.
# Who may signal whom: kill, tkill and tgkill's one rule. Pure, host-tested.
cc_library(
    name = "sigperm",
    srcs = ["src/core/sigperm.c"],
    hdrs = ["src/core/sigperm.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "sigperm_test",
    size = "small",
    srcs = ["test/sigperm_test.c"],
    deps = [
        ":ktest",
        ":sigperm",
    ],
)

# CPU numbers as programs know them, and harts (plan B2.7): pure, host-tested.
cc_library(
    name = "cpumap",
    srcs = ["src/core/cpumap.c"],
    hdrs = ["src/core/cpumap.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "cpumap_test",
    size = "small",
    srcs = ["test/cpumap_test.c"],
    deps = [
        ":cpumap",
        ":ktest",
    ],
)

# The /proc paths that name threads (plan K1.4): pure, host-tested.
cc_library(
    name = "taskpath",
    srcs = ["src/core/taskpath.c"],
    hdrs = ["src/core/taskpath.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "taskpath_test",
    size = "small",
    srcs = ["test/taskpath_test.c"],
    deps = [
        ":ktest",
        ":taskpath",
    ],
)

# Default signal actions and restarted calls (plan B2.3): pure, host-tested.
cc_library(
    name = "sigrules",
    srcs = ["src/core/sigrules.c"],
    hdrs = ["src/core/sigrules.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "sigrules_test",
    size = "small",
    srcs = ["test/sigrules_test.c"],
    deps = [
        ":ktest",
        ":sigrules",
    ],
)

# What a futex operation word asks for (plan B2.2): pure, host-tested.
cc_library(
    name = "futexop",
    srcs = ["src/core/futexop.c"],
    hdrs = ["src/core/futexop.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_test(
    name = "futexop_test",
    size = "small",
    srcs = ["test/futexop_test.c"],
    deps = [
        ":core_boot",
        ":futexop",
        ":ktest",
    ],
)

# Timers, deferred and delayed work, and condition waits (plan C0.4): pure,
# host-tested over fake clock and sleep ports.
cc_library(
    name = "ktimer",
    srcs = ["src/core/ktimer.c"],
    hdrs = ["src/core/ktimer.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "ktimer_test",
    size = "small",
    srcs = ["test/ktimer_test.c"],
    deps = [
        ":ktest",
        ":ktimer",
    ],
)

cc_library(
    name = "kwork",
    srcs = ["src/core/kwork.c"],
    hdrs = ["src/core/kwork.h"],
    strip_include_prefix = "src",
    deps = [
        ":console",
        ":ktimer",
    ],
)

cc_test(
    name = "kwork_test",
    size = "small",
    srcs = ["test/kwork_test.c"],
    deps = [
        ":ktest",
        ":kwork",
    ],
)

cc_library(
    name = "waitq",
    srcs = ["src/core/waitq.c"],
    hdrs = ["src/core/waitq.h"],
    strip_include_prefix = "src",
    deps = [
        ":console",
        ":core_boot",
    ],
)

cc_test(
    name = "waitq_test",
    size = "small",
    srcs = ["test/waitq_test.c"],
    deps = [
        ":ktest",
        ":waitq",
    ],
)

# Generation-checked handles and reference counts (plan C0.5): pure, host-tested.
cc_library(
    name = "handles",
    srcs = ["src/core/handles.c"],
    hdrs = ["src/core/handles.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "handles_test",
    size = "small",
    srcs = ["test/handles_test.c"],
    deps = [
        ":handles",
        ":ktest",
    ],
)

cc_library(
    name = "kref",
    srcs = ["src/core/kref.c"],
    hdrs = ["src/core/kref.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "kref_test",
    size = "small",
    srcs = ["test/kref_test.c"],
    deps = [
        ":kref",
        ":ktest",
    ],
)

cc_library(
    name = "kobject",
    srcs = ["src/core/kobject.c"],
    hdrs = ["src/core/kobject.h"],
    strip_include_prefix = "src",
    deps = [":handles"],
)

cc_test(
    name = "kobject_test",
    size = "small",
    srcs = ["test/kobject_test.c"],
    deps = [
        ":kobject",
        ":ktest",
    ],
)

cc_library(
    name = "kfmt",
    srcs = ["src/lib/kfmt.c"],
    hdrs = [
        "src/lib/kfmt.h",
        "src/lib/ktext.h",
    ],
    strip_include_prefix = "src",
)

cc_library(
    name = "core_boot",
    srcs = [
        "src/core/boardspec.c",
        "src/core/bootopts.c",
        "src/core/bootinfo.c",
        "src/core/cmdline.c",
        "src/core/utsname.c",
        "src/core/fdt.c",
    ],
    hdrs = [
        "src/core/boardspec.h",
        "src/core/bootopts.h",
        "src/core/bootinfo.h",
        "src/core/bytes.h",
        "src/core/cmdline.h",
        "src/core/utsname.h",
        "src/core/errno.h",
        "src/core/fdt.h",
        "src/core/types.h",
    ],
    strip_include_prefix = "src",
)

# The arithmetic of proportional-share scheduling: weights, virtual time and
# slices. Pure and host-tested on purpose — every mistake in it is a silent
# wrong answer that reads as "the scheduler is unfair" rather than a failure.
cc_library(
    name = "fair",
    srcs = ["src/core/fair.c"],
    hdrs = ["src/core/fair.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "fair_test",
    size = "small",
    srcs = ["test/fair_test.c"],
    deps = [
        ":fair",
        ":ktest",
    ],
)

# What the video unit's firmware wants in memory for a stream, and its ring.
cc_library(
    name = "vpubuf",
    srcs = ["src/core/vpubuf.c"],
    hdrs = ["src/core/vpubuf.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "vpubuf_test",
    size = "small",
    srcs = ["test/vpubuf_test.c"],
    deps = [
        ":ktest",
        ":vpubuf",
    ],
)

# The line discipline: what turns bytes from a wire into the lines a program
# expects from a terminal. Pure and host-tested, because every mistake in it
# is a plausible behaviour that needs a human's fingers to notice — a
# backspace that erases the prompt, an echo that prints a control character
# as itself, a ^D that throws away the line it was meant to deliver.
# The permission rule: three bits, three classes, and an exclusivity that is
# easy to get backwards. Pure, because the cases that matter are the ones
# nobody produces by hand — an owner denied by their own bits, root against
# a mode that denies everybody.
cc_library(
    name = "access",
    srcs = ["src/core/access.c"],
    hdrs = ["src/core/access.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "access_test",
    size = "small",
    srcs = ["test/access_test.c"],
    deps = [
        ":access",
        ":ktest",
    ],
)

# POSIX record locks: the table `fcntl(F_SETLK)` keeps, which SQLite needs
# before it will run a single statement.
cc_library(
    name = "reclock",
    srcs = ["src/core/reclock.c"],
    hdrs = ["src/core/reclock.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_test(
    name = "reclock_test",
    size = "small",
    srcs = ["test/reclock_test.c"],
    deps = [
        ":ktest",
        ":reclock",
    ],
)

# Whole-file advisory locks: the table `flock` keeps (Mesa's shader cache
# gives an entry up when it cannot take one).
cc_library(
    name = "filelock",
    srcs = ["src/core/filelock.c"],
    hdrs = ["src/core/filelock.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_test(
    name = "filelock_test",
    size = "small",
    srcs = ["test/filelock_test.c"],
    deps = [
        ":core_boot",
        ":filelock",
        ":ktest",
    ],
)

cc_library(
    name = "caps",
    srcs = ["src/core/caps.c"],
    hdrs = ["src/core/caps.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "caps_test",
    size = "small",
    srcs = ["test/caps_test.c"],
    deps = [
        ":caps",
        ":ktest",
    ],
)

cc_library(
    name = "bpf",
    srcs = ["src/core/bpf.c"],
    hdrs = ["src/core/bpf.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "bpf_test",
    size = "small",
    srcs = ["test/bpf_test.c"],
    deps = [
        ":bpf",
        ":ktest",
    ],
)

cc_library(
    name = "tty",
    srcs = ["src/core/tty.c"],
    hdrs = ["src/core/tty.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "tty_test",
    size = "small",
    srcs = ["test/tty_test.c"],
    deps = [
        ":ktest",
        ":tty",
    ],
)

cc_library(
    name = "ptyname",
    srcs = ["src/core/ptyname.c"],
    hdrs = ["src/core/ptyname.h"],
    strip_include_prefix = "src",
)

# The named shared areas' policy lines (plan X1.4), pure so that they can be
# attacked on the host.
cc_library(
    name = "areapolicy",
    srcs = ["src/core/areapolicy.c"],
    hdrs = ["src/core/areapolicy.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "areapolicy_cve_test",
    size = "small",
    srcs = ["test/cve/areapolicy_cve_test.c"],
    deps = [
        ":areapolicy",
        ":ktest",
    ],
)

# USB HID boot-protocol reports (plan E4.5): pure, so that what a device sends
# can be attacked on the host.
cc_library(
    name = "hidboot",
    srcs = ["src/core/hidboot.c"],
    hdrs = ["src/core/hidboot.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "hidboot_test",
    size = "small",
    srcs = ["test/hidboot_test.c"],
    deps = [
        ":hidboot",
        ":ktest",
    ],
)

cc_test(
    name = "hidboot_cve_test",
    size = "small",
    srcs = ["test/cve/hidboot_cve_test.c"],
    deps = [
        ":hidboot",
        ":ktest",
    ],
)

# Boot reports as /dev/hid's records (plan E4.5): pure, with a bounded queue.
cc_library(
    name = "hidinput",
    srcs = ["src/core/hidinput.c"],
    hdrs = ["src/core/hidinput.h"],
    strip_include_prefix = "src",
    deps = [":hidboot"],
)

cc_test(
    name = "hidinput_test",
    size = "small",
    srcs = ["test/hidinput_test.c"],
    deps = [
        ":hidinput",
        ":ktest",
    ],
)

# A USB 2.0 hub's descriptor, port status and routes (plan E4.5): pure,
# because the hub's words are a device's.
cc_library(
    name = "usbhub",
    srcs = ["src/core/usbhub.c"],
    hdrs = ["src/core/usbhub.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "usbhub_test",
    size = "small",
    srcs = ["test/usbhub_test.c"],
    deps = [
        ":ktest",
        ":usbhub",
    ],
)

cc_test(
    name = "usbhub_cve_test",
    size = "small",
    srcs = ["test/cve/usbhub_cve_test.c"],
    deps = [
        ":ktest",
        ":usbhub",
    ],
)

# A USB configuration descriptor, read for its boot HID interfaces (plan
# E4.5): pure, because every byte of it is the device's.
cc_library(
    name = "usbdesc",
    srcs = ["src/core/usbdesc.c"],
    hdrs = ["src/core/usbdesc.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

# Whole HCI packets out of the pieces a Bluetooth controller's USB endpoints
# bring, and the queue they wait in (plan K10.5). Pure.
cc_library(
    name = "hcistream",
    srcs = ["src/core/hcistream.c"],
    hdrs = ["src/core/hcistream.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_test(
    name = "hcistream_test",
    size = "small",
    srcs = ["test/hcistream_test.c"],
    deps = [
        ":core_boot",
        ":hcistream",
        ":ktest",
    ],
)

cc_test(
    name = "hcistream_cve_test",
    size = "small",
    srcs = ["test/cve/hcistream_cve_test.c"],
    deps = [
        ":core_boot",
        ":hcistream",
        ":ktest",
    ],
)

# A USB Wi-Fi adapter's transport: its endpoints and the queue /dev/wifi is
# read from (plan K10.6). Pure.
cc_library(
    name = "wifiusb",
    srcs = ["src/core/wifiusb.c"],
    hdrs = ["src/core/wifiusb.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_test(
    name = "wifiusb_test",
    size = "small",
    srcs = ["test/wifiusb_test.c"],
    deps = [
        ":core_boot",
        ":ktest",
        ":wifiusb",
    ],
)

# The network's frames on an AIC8800 Wi-Fi adapter: Ethernet to the
# firmware's transfers and back (plan K10.6). Pure.
cc_library(
    name = "wififrame",
    srcs = ["src/core/wififrame.c"],
    hdrs = ["src/core/wififrame.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_test(
    name = "wififrame_test",
    size = "small",
    srcs = ["test/wififrame_test.c"],
    deps = [
        ":core_boot",
        ":ktest",
        ":wififrame",
    ],
)

# A USB device with no driver in the kernel, in a program's hands: what its
# written requests say and the queue it reads from (plan K10.13). Pure.
cc_library(
    name = "usbraw",
    srcs = ["src/core/usbraw.c"],
    hdrs = ["src/core/usbraw.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_test(
    name = "usbraw_test",
    size = "small",
    srcs = ["test/usbraw_test.c"],
    deps = [
        ":core_boot",
        ":ktest",
        ":usbraw",
    ],
)

# The USB audio class's descriptors and requests (plan K10.2). Pure.
cc_library(
    name = "usbaudio",
    srcs = ["src/core/usbaudio.c"],
    hdrs = ["src/core/usbaudio.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_test(
    name = "usbaudio_test",
    size = "small",
    srcs = [
        "test/usbaudio_cmedia.h",
        "test/usbaudio_test.c",
    ],
    deps = [
        ":core_boot",
        ":ktest",
        ":usbaudio",
    ],
)

# The USB Video Class's bytes (plan K10.3): a camera's formats, the block
# that settles one, and pictures put together from payloads. Pure.
cc_library(
    name = "uvc",
    srcs = ["src/core/uvc.c"],
    hdrs = ["src/core/uvc.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

# A JPEG picture's headers, as a decoder is set up from them (K10.12, the JPEG unit).
cc_library(
    name = "jpeghdr",
    srcs = ["src/core/jpeghdr.c"],
    hdrs = ["src/core/jpeghdr.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

# What the JPEG unit is told for one picture, from its headers (K10.12).
cc_library(
    name = "jpuplan",
    srcs = ["src/core/jpuplan.c"],
    hdrs = ["src/core/jpuplan.h"],
    strip_include_prefix = "src",
    deps = [
        ":core_boot",
        ":jpeghdr",
    ],
)

cc_test(
    name = "jpuplan_test",
    size = "small",
    srcs = [
        "test/jpeghdr_pictures.h",
        "test/jpuplan_test.c",
    ],
    deps = [
        ":core_boot",
        ":jpeghdr",
        ":jpuplan",
        ":ktest",
    ],
)

cc_test(
    name = "jpeghdr_test",
    size = "small",
    srcs = [
        "test/jpeghdr_pictures.h",
        "test/jpeghdr_test.c",
    ],
    deps = [
        ":core_boot",
        ":jpeghdr",
        ":ktest",
    ],
)

cc_test(
    name = "uvc_test",
    size = "small",
    srcs = [
        "test/uvc_c922.h",
        "test/uvc_test.c",
    ],
    deps = [
        ":core_boot",
        ":ktest",
        ":uvc",
    ],
)

cc_test(
    name = "usbdesc_test",
    size = "small",
    srcs = ["test/usbdesc_test.c"],
    deps = [
        ":core_boot",
        ":ktest",
        ":usbdesc",
    ],
)

cc_test(
    name = "usbdesc_cve_test",
    size = "small",
    srcs = ["test/cve/usbdesc_cve_test.c"],
    deps = [
        ":core_boot",
        ":hidinput",
        ":ktest",
        ":usbdesc",
    ],
)

# A port's queue of messages (plan X1.3, docs/kernel/ports.md): pure, so that
# its limits and its handles' references can be attacked on the host.
cc_library(
    name = "portq",
    srcs = ["src/core/portq.c"],
    hdrs = ["src/core/portq.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_test(
    name = "portq_test",
    size = "small",
    srcs = ["test/portq_test.c"],
    deps = [
        ":ktest",
        ":portq",
    ],
)

cc_test(
    name = "portq_cve_test",
    size = "small",
    srcs = ["test/cve/portq_cve_test.c"],
    deps = [
        ":ktest",
        ":portq",
    ],
)

# What /dev/pcm0 accepts from a program (plan E3.1), pure so that it can be
# attacked on the host.
cc_library(
    name = "pcmcheck",
    srcs = ["src/core/pcmcheck.c"],
    hdrs = ["src/core/pcmcheck.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "pcmcheck_cve_test",
    size = "small",
    srcs = ["test/cve/pcmcheck_cve_test.c"],
    deps = [
        ":ktest",
        ":pcmcheck",
    ],
)

cc_test(
    name = "ptyname_cve_test",
    size = "small",
    srcs = ["test/cve/ptyname_cve_test.c"],
    deps = [
        ":ktest",
        ":ptyname",
    ],
)

cc_library(
    name = "loadavg",
    srcs = ["src/core/loadavg.c"],
    hdrs = ["src/core/loadavg.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "loadavg_test",
    size = "small",
    srcs = ["test/loadavg_test.c"],
    deps = [
        ":ktest",
        ":loadavg",
    ],
)

cc_library(
    name = "console",
    srcs = [
        "src/core/console.c",
        "src/core/klog.c",
        "src/core/txring.c",
    ],
    hdrs = [
        "src/core/console.h",
        "src/core/klog.h",
        "src/core/ports.h",
        "src/core/txring.h",
    ],
    strip_include_prefix = "src",
    deps = [":kfmt"],
)

# The console's transmit ring: order, a full ring refused, indices wrapping.
cc_test(
    name = "txring_test",
    size = "small",
    srcs = ["test/txring_test.c"],
    deps = [
        ":console",
        ":ktest",
    ],
)

cc_test(
    name = "klog_test",
    size = "small",
    srcs = ["test/klog_test.c"],
    deps = [
        ":console",
        ":ktest",
    ],
)

# The physical page allocator and the kernel heap: carried over, pure, and
# host-tested. Widened to 64-bit physical addresses, because DRAM on this
# board starts at 0x4000_0000 and can run past 0x2_0000_0000.
cc_library(
    name = "memory",
    srcs = [
        "src/core/kheap.c",
        "src/core/pmm.c",
    ],
    hdrs = [
        "src/core/kheap.h",
        "src/core/pmm.h",
        "src/core/ports.h",
    ],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

# The SD protocol's arithmetic, with no controller: the capacity a CSD
# reports, in both of the layouts a card can use.
# Partition tables: both formats, and the protective MBR that must not be
# followed.
# Where every mapping goes. Mostly about addresses above 4 GiB, which is
# what had kept this file unused on a 64-bit machine.
cc_test(
    name = "vma_test",
    size = "small",
    srcs = ["test/vma_test.c"],
    deps = [
        ":ktest",
        ":vma",
    ],
)

cc_test(
    name = "display_mode_test",
    size = "small",
    srcs = ["test/display_mode_test.c"],
    deps = [
        ":display_mode",
        ":ktest",
    ],
)

cc_test(
    name = "hotplug_test",
    size = "small",
    srcs = ["test/hotplug_test.c"],
    deps = [
        ":hotplug",
        ":ktest",
    ],
)

cc_test(
    name = "fbinfo_test",
    size = "small",
    srcs = ["test/fbinfo_test.c"],
    deps = [
        ":fbinfo",
        ":ktest",
    ],
)

cc_test(
    name = "ed25519_test",
    size = "small",
    srcs = [
        "test/ed25519_test.c",
        "test/ed_vectors.h",
    ],
    deps = [
        ":crypto_sign",
        ":ktest",
    ],
)

cc_test(
    name = "fe25519_test",
    size = "small",
    srcs = [
        "test/fe25519_test.c",
        "test/fe_vectors.h",
    ],
    deps = [
        ":crypto_sign",
        ":ktest",
    ],
)

cc_test(
    name = "sha512_test",
    size = "small",
    srcs = ["test/sha512_test.c"],
    deps = [
        ":crypto_sign",
        ":ktest",
    ],
)

cc_test(
    name = "netboot_test",
    size = "small",
    srcs = [
        "test/net_frames.h",
        "test/netboot_test.c",
        "test/offer_vector.h",
    ],
    deps = [
        ":crypto_hash",
        ":ktest",
        ":net",
        ":netboot",
    ],
)

cc_test(
    name = "boardspec_test",
    size = "small",
    srcs = ["test/boardspec_test.c"],
    deps = [
        ":core_boot",
        ":ktest",
    ],
)

cc_test(
    name = "pathres_test",
    size = "small",
    srcs = ["test/pathres_test.c"],
    deps = [
        ":ktest",
        ":pathres",
    ],
)

cc_test(
    name = "crc32c_test",
    size = "small",
    srcs = ["test/crc32c_test.c"],
    deps = [
        ":crypto",
        ":ktest",
    ],
)

cc_test(
    name = "overlay_test",
    size = "small",
    srcs = ["test/overlay_test.c"],
    deps = [
        ":ktest",
        ":overlay",
    ],
)

cc_test(
    name = "vfs_test",
    size = "small",
    srcs = ["test/vfs_test.c"],
    deps = [
        ":ktest",
        ":vfs",
    ],
)

cc_test(
    name = "volinfo_test",
    size = "small",
    srcs = ["test/volinfo_test.c"],
    deps = [
        ":ktest",
        ":volinfo",
    ],
)

cc_test(
    name = "partition_test",
    size = "small",
    srcs = ["test/partition_test.c"],
    deps = [
        ":ktest",
        ":partition",
    ],
)

cc_test(
    name = "sdcard_test",
    size = "small",
    srcs = ["test/sdcard_test.c"],
    deps = [
        ":drivers_sdcard",
        ":ktest",
    ],
)

cc_test(
    name = "pmm_test",
    size = "small",
    srcs = ["test/pmm_test.c"],
    deps = [
        ":ktest",
        ":memory",
    ],
)

# The block layer and the filesystem, carried over whole: a block device
# port, a buffer cache over it, and XFS. All pure, all host-tested.
cc_library(
    name = "storage",
    srcs = [
        "src/core/bcache.c",
        "src/core/blockfill.c",
        "src/core/blockscale.c",
        "src/core/rwlock.c",
    ],
    hdrs = [
        "src/core/bcache.h",
        "src/core/blockdev.h",
        "src/core/blockfill.h",
        "src/core/blockscale.h",
        "src/core/ports.h",
        "src/core/rwlock.h",
    ],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

# XFS, carried over whole: mount, read, logged writes, create, remove, grow.
# Pure over the buffer cache, and host-tested against filesystems mkfs.xfs
# made — which is the property that matters, because the authority on whether
# this implementation is right is the vendor's own checker, not this project.
cc_library(
    name = "xfs",
    srcs = glob(["src/core/xfs/*.c"]),
    hdrs = glob(["src/core/xfs/*.h"]),
    strip_include_prefix = "src",
    deps = [
        ":console",
        ":core_boot",
        ":crypto",
        ":storage",
    ],
)

cc_library(
    name = "crypto",
    srcs = ["src/lib/crc32c.c"],
    hdrs = ["src/lib/crc32c.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "xfs_test",
    size = "small",
    srcs = ["test/xfs_test.c"],
    deps = [
        ":ktest",
        ":xfs",
    ],
)

# FAT12/16/32 with long names: the boot partition U-Boot reads, mounted at
# /boot. Pure over the buffer cache, like XFS.
cc_library(
    name = "fat",
    srcs = glob(["src/core/fat/*.c"]),
    hdrs = glob(["src/core/fat/*.h"]),
    strip_include_prefix = "src",
    deps = [
        ":console",
        ":core_boot",
        ":storage",
    ],
)

cc_test(
    name = "fat_time_test",
    size = "small",
    srcs = ["test/fat_time_test.c"],
    deps = [
        ":fat",
        ":ktest",
    ],
)

# The hibernation image's format and every check a boot makes before it
# believes one (S1.2). Pure, host-tested and fuzzed: an image is untrusted.
cc_library(
    name = "hibimage",
    srcs = ["src/core/hibimage.c"],
    hdrs = ["src/core/hibimage.h"],
    strip_include_prefix = "src",
    deps = [":crypto"],
)

cc_test(
    name = "hibimage_test",
    size = "small",
    srcs = ["test/hibimage_test.c"],
    deps = [
        ":hibimage",
        ":ktest",
    ],
)

# Reads a hibernation image and says what is in it, checking every table and
# chunk: for the tests and for anyone looking (S1.2).
cc_binary(
    name = "hibimg",
    srcs = ["test/hibimg.c"],
    deps = [
        ":hibimage",
        ":lzblock",
    ],
)

# What the display's vsyncs say about frames and flips (E2.6): lost
# vsyncs, flips taken or late. Pure and host-tested.
cc_library(
    name = "vsync_book",
    srcs = ["src/core/vsync_book.c"],
    hdrs = ["src/core/vsync_book.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "vsync_book_test",
    size = "small",
    srcs = ["test/vsync_book_test.c"],
    deps = [
        ":ktest",
        ":vsync_book",
    ],
)

# The boot screen (E2.14): the RIO mark, a line of text and a bar whose
# blocks run back and forth. Pure and host-tested; the renderer draws it on
# the host so it can be looked at without the board.
cc_library(
    name = "bootlogo",
    srcs = [
        "src/core/bootlogo.c",
        "src/core/bootlogo_art.c",
        "src/core/bootlogo_words.c",
    ],
    hdrs = [
        "src/core/bootlogo.h",
        "src/core/bootlogo_art.h",
    ],
    strip_include_prefix = "src",
    # displayd draws the same screen when the machine leaves.
    visibility = ["//userland/ui/displayd:__pkg__"],
)

# How far the boot is, for the boot screen's bar: pure, host-tested.
cc_library(
    name = "bootprogress",
    srcs = ["src/core/bootprogress.c"],
    hdrs = ["src/core/bootprogress.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "bootprogress_test",
    size = "small",
    srcs = ["test/bootprogress_test.c"],
    deps = [
        ":bootprogress",
        ":ktest",
    ],
)

# Packs the logo artwork into the runs bootlogo_art.c holds; run by
# kernel/scripts/make_bootlogo_art.sh, never by the build.
cc_binary(
    name = "bootlogo_pack",
    srcs = ["test/bootlogo_pack.c"],
)

cc_test(
    name = "bootlogo_test",
    size = "small",
    srcs = ["test/bootlogo_test.c"],
    deps = [
        ":bootlogo",
        ":ktest",
    ],
)

cc_binary(
    name = "bootlogo_render",
    srcs = ["test/bootlogo_render.c"],
    deps = [":bootlogo"],
)

# The FAT driver judged by `fsck.fat -n` and read back with mtools, on
# images `mkfs.vfat` made. Needs dosfstools and mtools on the host.
cc_binary(
    name = "fat_writecheck",
    srcs = ["test/fat_writecheck.c"],
    deps = [":fat"],
)

sh_test(
    name = "fat_write_test",
    size = "medium",
    srcs = ["test/fat_write_test.sh"],
    args = ["$(rootpath :fat_writecheck)"],
    data = [":fat_writecheck"],
)

# This kernel's FAT check and repair (plan K10.10) against damage made on
# purpose, judged by fsck.fat. Needs dosfstools and mtools on the host.
cc_binary(
    name = "fat_checktool",
    srcs = ["test/fat_checktool.c"],
    deps = [":fat"],
)

sh_test(
    name = "fat_check_test",
    size = "medium",
    srcs = ["test/fat_check_test.sh"],
    args = ["$(rootpath :fat_checktool)"],
    data = [":fat_checktool"],
)

# This kernel's own makers (partition tables, FAT, XFS; plan K10.7) judged by
# sfdisk, fsck.fat and xfs_repair, and then written to by this kernel's
# writers and judged again.
cc_binary(
    name = "mkfs_check",
    srcs = ["test/mkfs_check.c"],
    deps = [
        ":fat",
        ":partition",
        ":parttable",
        ":xfs",
    ],
)

sh_test(
    name = "mkfs_test",
    size = "medium",
    srcs = ["test/mkfs_test.sh"],
    args = [
        "$(rootpath :mkfs_check)",
        "$(rootpath :xfs_writecheck)",
        "$(rootpath :fat_writecheck)",
    ],
    data = [
        ":fat_writecheck",
        ":mkfs_check",
        ":xfs_writecheck",
    ],
)

# The writer judged by `xfs_repair` on filesystems `mkfs.xfs` made, with its
# default features and without. Needs both tools on the host, as the
# clang-tidy test needs clang-tidy.
cc_binary(
    name = "xfs_writecheck",
    srcs = ["test/xfs_writecheck.c"],
    deps = [":xfs"],
)

# The log replay against a log Linux wrote (scripts/make_linux_log.sh).
sh_test(
    name = "xfs_linuxlog_test",
    size = "medium",
    srcs = ["test/xfs_linuxlog_test.sh"],
    args = [
        "$(rootpath :xfs_writecheck)",
        "$(rootpath test/testdata/linux_dirty_log.img.xz)",
    ],
    data = [
        "test/testdata/linux_dirty_log.img.xz",
        ":xfs_writecheck",
    ],
)

sh_test(
    name = "xfs_write_test",
    size = "large",
    # Fifteen real mkfs.xfs images (one the board root in miniature, damaged and
    # repaired by this kernel), each judged by xfs_repair: past
    # the 900 s of "large" on a busy host (2026-12-12), so its own longer limit.
    timeout = "eternal",
    srcs = ["test/xfs_write_test.sh"],
    args = ["$(rootpath :xfs_writecheck)"],
    data = [":xfs_writecheck"],
    # The deep tier (Matt, 2026-12-24): half an hour, so not part of
    # `bazel test //kernel/...`; `bazel test //kernel:deep` runs it.
    tags = [
        "deep",
        "manual",
    ],
)

# The deep tier: the long-running component tests. Not run by a wildcard
# (they are `manual`), so an ordinary check of the tree takes minutes; run
# before a kernel release is pushed, and when the component one of them
# tests is changed (kernel/CLAUDE.md, "Test tiers").
# A power cut after every device write of a sequence of operations, on real
# mkfs.xfs images: the mount's replay must leave a whole number of the
# operations and xfs_repair nothing to say (plan K6.4).
cc_binary(
    name = "xfs_powercut",
    srcs = ["test/xfs_powercut.c"],
    deps = [":xfs"],
)

sh_test(
    name = "xfs_powercut_test",
    size = "large",
    timeout = "eternal",
    srcs = ["test/xfs_powercut_test.sh"],
    args = ["$(rootpath :xfs_powercut)"],
    data = [":xfs_powercut"],
    tags = [
        "deep",
        "manual",
    ],
)

test_suite(
    name = "deep",
    tags = ["manual"],
    tests = [
        ":xfs_powercut_test",
        ":xfs_write_test",
    ],
)

# The volume lock (L1) on real mkfs.xfs images with threads and a mutex
# standing in for the kernel lock: two volumes' reads sharing the core's scratch
# (with one lock, none, and one per volume), a live check (L2) beside a
# reader, a writer and a late reader, and R1 met by a reader. Judged by
# xfs_repair -n, so it needs xfsprogs on the host as xfs_write_test does.
cc_binary(
    name = "xfs_lock_check",
    srcs = ["test/xfs_lock_check.c"],
    linkopts = ["-pthread"],
    deps = [":xfs"],
)

sh_test(
    name = "xfs_lock_test",
    size = "small",
    srcs = ["test/xfs_lock_test.sh"],
    args = ["$(rootpath :xfs_lock_check)"],
    data = [":xfs_lock_check"],
)

cc_test(
    name = "blockscale_test",
    size = "small",
    srcs = ["test/blockscale_test.c"],
    deps = [
        ":ktest",
        ":storage",
    ],
)

cc_test(
    name = "bcache_test",
    size = "small",
    srcs = ["test/bcache_test.c"],
    deps = [
        ":ktest",
        ":storage",
    ],
)

# The cache under a device that lets a second caller in while it waits (the
# board's interrupt-driven drivers release the kernel lock): real threads, a
# fake device that holds its transfer open, and an unlocked control.
cc_test(
    name = "bcache_concurrency_test",
    size = "small",
    srcs = ["test/bcache_concurrency_test.c"],
    linkopts = ["-pthread"],
    deps = [
        ":ktest",
        ":storage",
    ],
)

# The sleeping reader/writer lock (XFS volumes, L1): real threads, a mutex
# standing in for the kernel lock, readers together, a writer alone, and a
# waiting writer closing the door to a new reader.
cc_test(
    name = "rwlock_test",
    size = "small",
    srcs = ["test/rwlock_test.c"],
    linkopts = ["-pthread"],
    deps = [
        ":ktest",
        ":storage",
    ],
)

# Sv39 translation, as pure arithmetic: no CSR is touched here, which is what
# lets it be tested on the host before any hardware installs a table.
# Loading a program, and the state it starts in. Both pure, both
# host-tested: an ELF64 parser that refuses what it cannot run, and the
# argc/argv/envp/auxv block a C runtime reads before main.
cc_library(
    name = "exec",
    srcs = [
        "src/core/elf.c",
        "src/core/shebang.c",
        "src/core/ustack.c",
    ],
    hdrs = [
        "src/core/elf.h",
        "src/core/shebang.h",
        "src/core/ustack.h",
    ],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_test(
    name = "ustack_test",
    size = "small",
    srcs = ["test/ustack_test.c"],
    deps = [
        ":exec",
        ":ktest",
    ],
)

# The IPv4 stack: Ethernet, ARP, IPv4 with a loopback path, ICMP echo, UDP, a
# DHCP client and TCP. **Carried over unchanged from the ARM project** — it is
# pure, it includes only core/ and lib/, and it was already host-tested with
# crafted and hostile frames, so the architecture it runs on is not a fact it
# knows. That is what a hexagon is for, and this is the largest piece of
# evidence that this one holds.
# The adapter under the stack: a virtio network device, which the emulator
# models. Two queues, because a receive buffer waits in the device's hands
# for a frame that may never come and must not hold up a transmit.
# The live interface: the device's frames into the stack, the stack's 10 ms
# tick, a DHCP client and a boot-time ping. Carried over from the ARM
# project; what changed is where time comes from and that waiting for a
# lease is a `wfi` rather than a kernel service this kernel does not have.
cc_library(
    name = "kernel_net",
    srcs = ["src/kernel/net.c"],
    hdrs = ["src/kernel/net.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":kernel_random",
        ":klock",
        ":net",
        ":virtio_net",
    ],
)

cc_library(
    name = "virtio_net",
    srcs = ["src/drivers/virtio_net.c"],
    hdrs = ["src/drivers/virtio_net.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":console",
        ":kernel_mem",
        ":net",
        ":drivers_virtio",
    ],
)

cc_library(
    name = "net",
    srcs = [
        "src/core/net/net_arp.c",
        "src/core/net/net_dhcp.c",
        "src/core/net/net_dhcpd.c",
        "src/core/net/net_echo.c",
        "src/core/net/net_eth.c",
        "src/core/net/net_filter.c",
        "src/core/net/net_group.c",
        "src/core/net/net_ipv4.c",
        "src/core/net/net_ipv6.c",
        "src/core/net/net_route.c",
        "src/core/net/net_share.c",
        "src/core/net/net_config.c",
        "src/core/net/net_tcp.c",
        "src/core/net/net_tcp_in.c",
        "src/core/net/net_tcp_out.c",
        "src/core/net/net_icmp.c",
        "src/core/net/net_udp.c",
        "src/core/net/net_util.c",
    ],
    hdrs = [
        # The two private headers are `hdrs` rather than `srcs` because
        # `strip_include_prefix` only rewrites the include path of headers it
        # is told about — a private header left in `srcs` is compiled against
        # its own path and is then unfindable by `#include "core/net/..."`.
        "src/core/net/net.h",
        "src/core/net/net_dhcpd.h",
        "src/core/net/net_filter.h",
        "src/core/net/net_internal.h",
        "src/core/net/net_share.h",
        "src/core/net/tcp.h",
        "src/core/net/tcp_internal.h",
        "src/core/ports.h",
    ],
    strip_include_prefix = "src",
    deps = [
        ":core_boot",
        ":kfmt",
    ],
)

# The route family's write requests (an address or a route added or taken
# away): host-built so the parser of these untrusted messages is tested.
cc_library(
    name = "netlink_change",
    srcs = ["src/kernel/netlink_change.c"],
    hdrs = [
        "src/kernel/netlink.h",
        "src/kernel/netlink_change.h",
    ],
    strip_include_prefix = "src",
    deps = [":net"],
)

cc_test(
    name = "netlink_change_test",
    size = "small",
    srcs = ["test/netlink_change_test.c"],
    deps = [
        ":ktest",
        ":net",
        ":netlink_change",
    ],
)

cc_test(
    name = "route_test",
    size = "small",
    srcs = ["test/route_test.c"],
    deps = [
        ":ktest",
        ":net",
    ],
)

# IPv6 on one link: address, Neighbor Discovery, echo, and the hostile shapes.
cc_test(
    name = "ipv6_test",
    size = "small",
    srcs = [
        "test/ipv6_test.c",
        "test/net_frames.h",
    ],
    deps = [
        ":ktest",
        ":net",
    ],
)

# IPv4 multicast and IGMPv2: joins, queries, leaves, and the hostile shapes
# (an echo request to a group, a flood of queries, a group as a source).
cc_test(
    name = "multicast_test",
    size = "small",
    srcs = [
        "test/multicast_test.c",
        "test/net_frames.h",
    ],
    deps = [
        ":ktest",
        ":net",
    ],
)

cc_test(
    name = "net_test",
    size = "small",
    srcs = [
        "test/net_frames.h",
        "test/net_test.c",
    ],
    deps = [
        ":ktest",
        ":net",
    ],
)

cc_test(
    name = "netlinks_test",
    size = "small",
    srcs = [
        "test/net_frames.h",
        "test/netlinks_test.c",
    ],
    deps = [
        ":ktest",
        ":net",
    ],
)

cc_test(
    name = "vf2_header_test",
    size = "small",
    srcs = [
        "src/core/vf2_header.h",
        "test/vf2_header_test.c",
    ],
    includes = ["src"],
    deps = [":ktest"],
)

cc_test(
    name = "netshare_test",
    size = "small",
    srcs = [
        "test/net_frames.h",
        "test/netshare_test.c",
    ],
    deps = [
        ":ktest",
        ":net",
    ],
)

cc_test(
    name = "tcp_test",
    size = "small",
    srcs = [
        "test/net_frames.h",
        "test/tcp_test.c",
    ],
    deps = [
        ":ktest",
        ":net",
    ],
)

cc_test(
    name = "tcp_hostile_test",
    size = "small",
    srcs = [
        "test/net_frames.h",
        "test/tcp_hostile_test.c",
    ],
    deps = [
        ":ktest",
        ":net",
    ],
)

cc_library(
    name = "pgtable",
    srcs = ["src/arch/riscv/pgtable.c"],
    hdrs = ["src/arch/riscv/pgtable.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

# ── host tests, which need no board and no emulator ────────────────────────

# The kernel's own memset, memcpy and memmove, compiled into the test under
# other names and compared with the host's (lib/kmem.c is the kernel's only).
cc_library(
    name = "kmem_text",
    testonly = True,
    strip_include_prefix = "src",
    textual_hdrs = ["src/lib/kmem.c"],
)

cc_test(
    name = "kmem_test",
    size = "small",
    srcs = ["test/kmem_test.c"],
    deps = [
        ":kmem_text",
        ":ktest",
    ],
)

cc_test(
    name = "kfmt_test",
    size = "small",
    srcs = ["test/kfmt_test.c"],
    deps = [
        ":kfmt",
        ":ktest",
    ],
)

cc_library(
    name = "ktest",
    testonly = True,
    hdrs = [
        "test/fdt_build.h",
        "test/ktest.h",
    ],
    strip_include_prefix = "test",
)

cc_test(
    name = "bootopts_test",
    size = "small",
    srcs = ["test/bootopts_test.c"],
    deps = [
        ":core_boot",
        ":ktest",
    ],
)

cc_test(
    name = "cmdline_test",
    size = "small",
    srcs = ["test/cmdline_test.c"],
    deps = [
        ":core_boot",
        ":ktest",
    ],
)

cc_test(
    name = "utsname_test",
    size = "small",
    srcs = ["test/utsname_test.c"],
    deps = [
        ":core_boot",
        ":ktest",
    ],
)

cc_test(
    name = "fdt_test",
    size = "small",
    srcs = ["test/fdt_test.c"],
    deps = [
        ":core_boot",
        ":ktest",
    ],
)

cc_test(
    name = "elf_test",
    size = "small",
    srcs = ["test/elf_test.c"],
    deps = [
        ":exec",
        ":ktest",
    ],
)

cc_test(
    name = "kheap_test",
    size = "small",
    srcs = ["test/kheap_test.c"],
    deps = [
        ":ktest",
        ":memory",
    ],
)

cc_test(
    name = "pgtable_test",
    size = "small",
    srcs = ["test/pgtable_test.c"],
    deps = [
        ":ktest",
        ":pgtable",
    ],
)

cc_test(
    name = "bootinfo_test",
    size = "small",
    srcs = ["test/bootinfo_test.c"],
    deps = [
        ":core_boot",
        ":ktest",
    ],
)

# The live memory: one frame allocator and one heap over what the device tree
# described. The pure parts are :memory above, which the host tests cover.
# One lock around the kernel: one hart inside it at a time, which preserves
# the property the single-hart design relied on without auditing every
# structure. The parallelism it buys is in user space.
cc_library(
    name = "klock",
    srcs = ["src/kernel/klock.c"],
    hdrs = ["src/kernel/klock.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [":arch_riscv"],
)

cc_library(
    name = "kernel_mem",
    srcs = ["src/kernel/mem.c"],
    hdrs = ["src/kernel/mem.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":memory",
        ":pgtable",
    ],
)

# Drivers for devices an emulator models faithfully. They exist so that the
# storage and network stacks — carried over with host tests but never run
# against a real device on this architecture — are exercised before the
# board's own controllers are written, which means a later failure in an SD
# or NVMe driver is in that driver rather than in the filesystem above it.
# PCI Express and the M.2 slot behind it. The bus walker assigns the memory
# windows itself, because no firmware here has: a device whose BARs are still
# zero answers configuration reads perfectly and ignores its registers.
# The board's pins. The arithmetic that maps a pin to a register is pure and
# host-tested, because the JH7110 uses a *byte* per pin where a bit would be
# conventional — and writing a bit where a byte belongs lands on a
# neighbouring pin, which no boot log would show. The register *behaviour* is
# not tested and cannot be: no emulator models this controller.
cc_library(
    name = "drivers_gpio",
    srcs = [
        "src/drivers/crg_jh7110.c",
        "src/drivers/gpio_jh7110.c",
    ],
    hdrs = [
        "src/drivers/crg_jh7110.h",
        "src/drivers/gpio_jh7110.h",
    ],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
    ],
)

# The L2 cache controller's flush: for scanout, and for memory a device shares.
cc_library(
    name = "drivers_ccache",
    srcs = ["src/drivers/ccache_jh7110.c"],
    hdrs = ["src/drivers/ccache_jh7110.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [":arch_riscv"],
)

# The display path on the board's HDMI (ROADMAP §10, docs/DISPLAY.md): the
# PMU's VOUT power domain, the L2 flush for scanout, the Innosilicon HDMI
# transmitter, the DC8200 display controller, and the bring-up that strings
# them together and proves each step by reading something back.
cc_library(
    name = "drivers_display",
    srcs = [
        "src/drivers/dc8200.c",
        "src/drivers/display_jh7110.c",
        "src/drivers/display_vsync.c",
        "src/drivers/inno_hdmi.c",
    ],
    hdrs = [
        "src/drivers/dc8200.h",
        "src/drivers/display_jh7110.h",
        "src/drivers/display_vsync.h",
        "src/drivers/inno_hdmi.h",
    ],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":display_mode",
        ":drivers_ccache",
        ":drivers_gpio",
        ":drivers_i2c",
        ":drivers_pmu",
        ":hotplug",
        ":kfmt",
        ":kms",
        ":vsync_book",
    ],
)

# The pure halves, which the host can judge.
cc_library(
    name = "gpio_offsets",
    hdrs = [
        "src/drivers/crg_jh7110.h",
        "src/drivers/gpio_jh7110.h",
    ],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

# The frequency governor's policy: pure, and until Phase 3 went looking for
# it, **not in the build at all** — carried over from the ARM project,
# compiled nowhere and tested nowhere. Its test is the policy's half of the
# ARM lesson that a fake proves the policy and nothing about the registers.
cc_library(
    name = "cpufreq",
    srcs = [
        "src/core/cpufreq.c",
        "src/core/governor.c",
    ],
    hdrs = [
        "src/core/cpufreq.h",
        "src/core/governor.h",
    ],
    strip_include_prefix = "src",
)

# ── Rule 25: the CVE regression suite ────────────────────────────────────
#
# The product class is a kernel that parses untrusted input, and it has four
# such surfaces: a filesystem on a removable card, an ELF a user supplies,
# packets off a network, and syscall arguments. Each test here is written
# from the attacker's side and asserts a *refusal*, not an absence of
# obvious breakage — a test satisfied by "it did not crash" would pass
# against a parser that read out of bounds and got away with it.
#
# Run as `bazel test //kernel:cve`.
# The `#!` line: Linux's binfmt_script rules, and a hostile script's.
cc_test(
    name = "shebang_test",
    size = "small",
    srcs = ["test/shebang_test.c"],
    deps = [
        ":exec",
        ":ktest",
    ],
)

cc_test(
    name = "shebang_cve_test",
    size = "small",
    srcs = ["test/cve/shebang_cve_test.c"],
    deps = [
        ":exec",
        ":ktest",
    ],
)

cc_test(
    name = "elf_cve_test",
    size = "small",
    srcs = ["test/cve/elf_cve_test.c"],
    deps = [
        ":exec",
        ":ktest",
    ],
)

# The EDID reader against a hostile monitor. Each block sits against a
# PROT_NONE guard page, so a read outside its 128 bytes faults the test
# rather than passing silently (the host has no sanitizer runtime for gcc).
cc_test(
    name = "edid_cve_test",
    size = "small",
    srcs = ["test/cve/edid_cve_test.c"],
    deps = [
        ":display_mode",
        ":ktest",
    ],
)

test_suite(
    name = "cve",
    tests = [
        ":bootopts_test",
        ":edid_cve_test",
        ":elf_cve_test",
        ":fdt_test",
        ":fuzz_bootopts_replay",
        ":fuzz_edid_replay",
        ":fuzz_elf_replay",
        ":fuzz_fdt_replay",
        ":fuzz_hibimage_replay",
        ":hibimage_test",
        ":fuzz_lzblock_replay",
        ":kms_test",
        ":kmsatomic_test",
        ":kmsfb_test",
        ":lzblock_test",
        ":fuzz_xfs_replay",
        ":multicast_test",
        ":netlink_change_test",
        ":partition_test",
        ":areapolicy_cve_test",
        ":hcistream_cve_test",
        ":hidboot_cve_test",
        ":pcmcheck_cve_test",
        ":portq_cve_test",
        ":ptyname_cve_test",
        ":shebang_cve_test",
        ":tcp_hostile_test",
        ":usbdesc_cve_test",
        ":usbhub_cve_test",
        ":xfs_test",
    ],
)

# The governor with a fake sensor, load and divider: that the reading
# reaches the policy and the answer reaches the divider. The registers are
# the board's to prove ("§4: the governor ...").
cc_test(
    name = "governor_test",
    size = "small",
    srcs = ["test/governor_test.c"],
    deps = [
        ":cpufreq",
        ":ktest",
    ],
)

cc_test(
    name = "cpufreq_test",
    size = "small",
    srcs = ["test/cpufreq_test.c"],
    deps = [
        ":cpufreq",
        ":ktest",
    ],
)

# The DesignWare I2C master, polled. Seven of them on this board; the one
# that matters holds the PMIC that holds the core voltage. It checks the
# block's own identity register before writing anything, which is the
# cheapest possible defence against the mistake this project has made twice
# with memory-mapped registers.
cc_library(
    name = "drivers_spi",
    srcs = ["src/drivers/spi_pl022.c"],
    hdrs = ["src/drivers/spi_pl022.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":core_boot",
        ":drivers_gpio",
    ],
)

cc_library(
    name = "drivers_usb",
    srcs = ["src/drivers/xhci.c"],
    hdrs = ["src/drivers/xhci.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":core_boot",
        ":drivers_pci",
        ":irqwait",
        ":kernel_mem",
        ":usbdesc",
        ":usbevents",
        ":usbhub",
    ],
)

# USB keyboards and mice in the boot protocol, as /dev/hid (plan E4.5).
cc_library(
    name = "kernel_hiddev",
    srcs = ["src/kernel/hiddev.c"],
    hdrs = ["src/kernel/hiddev.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":core_boot",
        ":drivers_usb",
        ":hidinput",
        ":kernel_mem",
        ":kernel_procfs",
        ":kernel_uspace",
        ":usbdesc",
    ],
)

# The kernel's side of partitioning and formatting (/proc/disks, /proc/diskctl).
cc_library(
    name = "kernel_diskctl",
    srcs = ["src/kernel/diskctl.c"],
    hdrs = ["src/kernel/diskctl.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":console",
        ":core_boot",
        ":diskcmd",
        ":fat",
        ":kernel_disk",
        ":kernel_random",
        ":kernel_volumes",
        ":kernel_wallclock",
        ":kfmt",
        ":parttable",
        ":xfs",
    ],
)

# A USB mass-storage device as a disk (plan K10.1).
# A device's configuration descriptor read whole: the one reading every USB
# class driver uses, and /proc/usbconfig.
cc_library(
    name = "kernel_usbconfig",
    srcs = ["src/kernel/usbconfig.c"],
    hdrs = ["src/kernel/usbconfig.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":core_boot",
        ":drivers_usb",
        ":kernel_mem",
        ":kfmt",
    ],
)

cc_library(
    name = "kernel_usbdisk",
    srcs = ["src/kernel/usbdisk.c"],
    hdrs = ["src/kernel/usbdisk.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":core_boot",
        ":drivers_usb",
        ":kernel_mem",
        ":kernel_usbconfig",
        ":kfmt",
        ":usbdesc",
        ":usbstor",
    ],
)

cc_library(
    name = "drivers_wdt",
    srcs = ["src/drivers/wdt_jh7110.c"],
    hdrs = ["src/drivers/wdt_jh7110.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":core_boot",
        ":drivers_gpio",
    ],
)

cc_library(
    name = "drivers_pwm",
    srcs = ["src/drivers/pwm_jh7110.c"],
    hdrs = ["src/drivers/pwm_jh7110.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":core_boot",
        ":drivers_gpio",
    ],
)

# The JH7110's video unit, a WAVE511 decoder: power, clocks, resets and its
# identity. Own code from reading StarFive's tree and Linux's wave5.
cc_library(
    name = "drivers_vpu",
    srcs = ["src/drivers/vpu_jh7110.c"],
    hdrs = ["src/drivers/vpu_jh7110.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":core_boot",
        ":drivers_gpio",
        ":drivers_pmu",
        ":kfmt",
    ],
)

# The JH7110's JPEG unit, a CODAJ12: power, clocks, resets and its registers
# (plan K10.12). Own code from reading StarFive's tree and the vendor's sources.
cc_library(
    name = "drivers_jpu",
    srcs = ["src/drivers/jpu_jh7110.c"],
    hdrs = ["src/drivers/jpu_jh7110.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":core_boot",
        ":drivers_gpio",
        ":drivers_pmu",
    ],
)

# The board's 3.5 mm jack: the JH7110's PWM-DAC (plan E3.1).
cc_library(
    name = "drivers_pwmdac",
    srcs = ["src/drivers/pwmdac_jh7110.c"],
    hdrs = ["src/drivers/pwmdac_jh7110.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":core_boot",
        ":drivers_gpio",
        ":pcmcheck",
    ],
)

cc_library(
    name = "drivers_temp",
    srcs = ["src/drivers/temp_jh7110.c"],
    hdrs = ["src/drivers/temp_jh7110.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":core_boot",
        ":drivers_gpio",
    ],
)

# The JH7110's random-number block (plan K11.2): its step over the
# registers as plain memory, host-tested, and its bring-up from the tree.
cc_library(
    name = "trng_step",
    srcs = ["src/drivers/trng_jh7110_step.c"],
    hdrs = ["src/drivers/trng_jh7110.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_test(
    name = "trng_jh7110_test",
    size = "small",
    srcs = ["test/trng_jh7110_test.c"],
    deps = [
        ":ktest",
        ":trng_step",
    ],
)

cc_library(
    name = "drivers_trng",
    srcs = ["src/drivers/trng_jh7110.c"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":core_boot",
        ":drivers_gpio",
        ":trng_step",
    ],
)

# The JH7110's crypto engine (plan K11.2): its steps over the registers,
# host-tested against a model that really hashes and encrypts, and its
# bring-up from the tree.
cc_library(
    name = "crypto_step",
    srcs = ["src/drivers/crypto_jh7110_step.c"],
    hdrs = ["src/drivers/crypto_jh7110.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

# SHA-256 by the engine when it is to be had, by the processor otherwise.
cc_library(
    name = "kernel_hwhash",
    srcs = ["src/kernel/hwhash.c"],
    hdrs = ["src/kernel/hwhash.h"],
    strip_include_prefix = "src",
    deps = [
        ":core_boot",
        ":crypto_hash",
        ":crypto_step",
    ],
)

# The same two sources with the registers played by the test's model.
cc_library(
    name = "crypto_headers",
    hdrs = [
        "src/drivers/crypto_jh7110.h",
        "src/kernel/hwhash.h",
    ],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_test(
    name = "crypto_jh7110_test",
    size = "small",
    srcs = [
        "src/drivers/crypto_jh7110_step.c",
        "src/kernel/hwhash.c",
        "test/crypto_jh7110_test.c",
    ],
    local_defines = ["CRYPTO_JH7110_MODEL"],
    deps = [
        ":crypto_hash",
        ":crypto_headers",
        ":ktest",
    ],
)

cc_library(
    name = "drivers_crypto",
    srcs = ["src/drivers/crypto_jh7110.c"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":core_boot",
        ":crypto_step",
        ":drivers_gpio",
    ],
)

cc_library(
    name = "drivers_i2c",
    srcs = ["src/drivers/i2c_dw.c"],
    hdrs = ["src/drivers/i2c_dw.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":core_boot",
        ":drivers_gpio",
    ],
)

# Frequency scaling's hardware half: one register, and the measurement that
# proved which one. The policy it serves is `core/cpufreq.c`, which is pure
# and host-tested and knows nothing about this board.
cc_library(
    name = "drivers_cpufreq",
    srcs = ["src/drivers/cpufreq_jh7110.c"],
    hdrs = ["src/drivers/cpufreq_jh7110.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":console",
        ":core_boot",
        ":cpufreq",
        ":drivers_gpio",
    ],
)

cc_test(
    name = "crg_jh7110_test",
    size = "small",
    srcs = ["test/crg_jh7110_test.c"],
    deps = [
        ":gpio_offsets",
        ":ktest",
    ],
)

cc_test(
    name = "gpio_jh7110_test",
    size = "small",
    srcs = ["test/gpio_jh7110_test.c"],
    deps = [
        ":gpio_offsets",
        ":ktest",
    ],
)

# The NVMe I/O command path without the controller: what a command carries,
# how a buffer is described (PRP entries, the list page), Flush, and the device
# lock held from building a command until its completion is consumed. Pure,
# so the queue can be faked and a second caller let in mid-transfer.
cc_library(
    name = "nvme_io",
    srcs = ["src/drivers/nvme_io.c"],
    hdrs = ["src/drivers/nvme_io.h"],
    strip_include_prefix = "src",
    deps = [
        ":console",
        ":core_boot",
    ],
)

cc_test(
    name = "nvme_io_test",
    size = "small",
    srcs = ["test/nvme_io_test.c"],
    linkopts = ["-pthread"],
    deps = [
        ":ktest",
        ":nvme_io",
    ],
)

cc_library(
    name = "drivers_pci",
    srcs = [
        "src/drivers/nvme.c",
        "src/drivers/pci.c",
        "src/drivers/sdhci.c",
    ],
    hdrs = [
        "src/drivers/nvme.h",
        "src/drivers/pci.h",
        "src/drivers/sdhci.h",
    ],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":irqwait",
        ":arch_riscv",
        ":console",
        ":drivers_sdcard",
        ":kernel_mem",
        ":nvme_io",
        ":storage",
    ],
)

# The SD controller a VisionFive 2 actually has: a DesignWare mobile-storage
# controller, not the Cadence SDHCI the documentation claimed. The card's side
# of the protocol is shared with the SDHCI path.
# The SD card's side of the conversation, with no controller in it: one copy,
# shared by the two transports that have nothing else in common.
# One partition of a disk, as a disk: GPT and MBR, so a filesystem that does
# not start at sector 0 is found.
# The regions of one user address space: what is mapped where, and with what
# rights. Pure and host-tested — and widened to 64-bit addresses, which is
# what had kept it from being used on a machine with 256 GiB of user space.
cc_library(
    name = "vma",
    srcs = ["src/core/vma.c"],
    hdrs = ["src/core/vma.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

# Which slots of a table are of a kind, a bit each: a walk of the members only (plan K4.2, stage 0).
cc_library(
    name = "slotbits",
    srcs = ["src/core/slotbits.c"],
    hdrs = ["src/core/slotbits.h"],
    strip_include_prefix = "src",
)

# Which xHCI event a wait is for, and the others kept for the poll.
cc_library(
    name = "usbevents",
    srcs = ["src/core/usbevents.c"],
    hdrs = ["src/core/usbevents.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "usbevents_test",
    size = "small",
    srcs = ["test/usbevents_test.c"],
    deps = [
        ":ktest",
        ":usbevents",
    ],
)

# USB mass storage as bytes: the Bulk-Only Transport's wrappers and the SCSI
# commands a disk needs.
cc_library(
    name = "usbstor",
    srcs = ["src/core/usbstor.c"],
    hdrs = ["src/core/usbstor.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "usbstor_test",
    size = "small",
    srcs = ["test/usbstor_test.c"],
    deps = [
        ":ktest",
        ":usbstor",
    ],
)

# What a partitioning tool asks of the kernel, as text (/proc/diskctl).
cc_library(
    name = "diskcmd",
    srcs = ["src/core/diskcmd.c"],
    hdrs = ["src/core/diskcmd.h"],
    strip_include_prefix = "src",
    deps = [
        ":core_boot",
        ":parttable",
    ],
)

cc_test(
    name = "diskcmd_test",
    size = "small",
    srcs = ["test/diskcmd_test.c"],
    deps = [
        ":diskcmd",
        ":ktest",
    ],
)

# What is on the USB, as lines of text (/proc/usb).
cc_library(
    name = "usblist",
    srcs = ["src/core/usblist.c"],
    hdrs = ["src/core/usblist.h"],
    strip_include_prefix = "src",
    deps = [":kfmt"],
)

cc_test(
    name = "usblist_test",
    size = "small",
    srcs = ["test/usblist_test.c"],
    deps = [
        ":ktest",
        ":usblist",
    ],
)

# The board's temperature sensors as one list (/proc/sensors).
cc_library(
    name = "sensorlist",
    srcs = ["src/core/sensorlist.c"],
    hdrs = ["src/core/sensorlist.h"],
    strip_include_prefix = "src",
    deps = [":kfmt"],
)

cc_test(
    name = "sensorlist_test",
    size = "small",
    srcs = ["test/sensorlist_test.c"],
    deps = [
        ":ktest",
        ":sensorlist",
    ],
)

# The GPU jobs the firmware ended, as /proc/gpujobs tells them (plan K10.14). Pure.
cc_library(
    name = "gpuended",
    srcs = ["src/core/gpuended.c"],
    hdrs = ["src/core/gpuended.h"],
    strip_include_prefix = "src",
    deps = [":kfmt"],
)

cc_test(
    name = "gpuended_test",
    size = "small",
    srcs = ["test/gpuended_test.c"],
    deps = [
        ":gpuended",
        ":ktest",
    ],
)

# A sleep in three steps that loses no wake (plan K4.2, stage 2b).
cc_library(
    name = "waitmark",
    srcs = ["src/core/waitmark.c"],
    hdrs = ["src/core/waitmark.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "waitmark_test",
    size = "small",
    srcs = ["test/waitmark_test.c"],
    deps = [
        ":ktest",
        ":waitmark",
    ],
)

cc_test(
    name = "slotbits_test",
    size = "small",
    srcs = ["test/slotbits_test.c"],
    deps = [
        ":ktest",
        ":slotbits",
    ],
)

# The soonest sleeper's deadline without asking every sleeper: a heap.
cc_library(
    name = "deadlines",
    srcs = ["src/core/deadlines.c"],
    hdrs = ["src/core/deadlines.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "deadlines_test",
    size = "small",
    srcs = ["test/deadlines_test.c"],
    deps = [
        ":deadlines",
        ":ktest",
    ],
)

# Files' contents in memory, read and written there; the filesystem behind
# ports (plans K5.3, K6.1).
cc_library(
    name = "pagecache",
    srcs = ["src/core/pagecache.c"],
    hdrs = ["src/core/pagecache.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_test(
    name = "pagecache_test",
    size = "small",
    srcs = ["test/pagecache_test.c"],
    deps = [
        ":ktest",
        ":pagecache",
    ],
)

# Which files' contents are held in memory and who uses them: the
# filesystem's cache, as bookkeeping (the kernel's half reads and frees).
cc_library(
    name = "filecache",
    srcs = ["src/core/filecache.c"],
    hdrs = ["src/core/filecache.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "filecache_test",
    size = "small",
    srcs = ["test/filecache_test.c"],
    deps = [
        ":filecache",
        ":ktest",
    ],
)

# Video timings, the display hardware's register words for them, the AVI
# infoframe and the EDID reader (§10). Pure and host-tested.
cc_library(
    name = "display_mode",
    srcs = ["src/core/display_mode.c"],
    hdrs = ["src/core/display_mode.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

# The display card's state and an atomic commit's checks (E2.9): Linux's
# refusals. Pure and host-tested.
cc_library(
    name = "kmsatomic",
    srcs = ["src/core/kmsatomic.c"],
    hdrs = ["src/core/kmsatomic.h"],
    strip_include_prefix = "src",
    deps = [
        ":core_boot",
        ":kms",
    ],
)

cc_test(
    name = "kmsatomic_test",
    size = "small",
    srcs = ["test/kmsatomic_test.c"],
    deps = [
        ":kmsatomic",
        ":ktest",
    ],
)

# Dumb buffers' geometry and framebuffers' checks (E2.8): Linux's refusals in
# Linux's order. Pure and host-tested.
cc_library(
    name = "kmsfb",
    srcs = ["src/core/kmsfb.c"],
    hdrs = ["src/core/kmsfb.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_test(
    name = "kmsfb_test",
    size = "small",
    srcs = ["test/kmsfb_test.c"],
    deps = [
        ":kmsfb",
        ":ktest",
    ],
)

# The display card's objects, properties and requests (E2.7): answered as
# Linux's vkms answers them. Pure and host-tested.
cc_library(
    name = "kms",
    srcs = ["src/core/kms.c"],
    hdrs = ["src/core/kms.h"],
    strip_include_prefix = "src",
    deps = [
        ":core_boot",
        ":display_mode",
    ],
)

cc_test(
    name = "kms_test",
    size = "small",
    srcs = ["test/kms_test.c"],
    deps = [
        ":kms",
        ":ktest",
    ],
)

# The hibernation codec: the LZ4 block format, our own code (S2.1). Pure,
# host-tested and fuzzed; its decompressor reads an untrusted image.
cc_library(
    name = "lzblock",
    srcs = ["src/core/lzblock.c"],
    hdrs = ["src/core/lzblock.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "lzblock_test",
    size = "small",
    srcs = ["test/lzblock_test.c"],
    deps = [
        ":ktest",
        ":lzblock",
    ],
)

# What a process is to the display, by the access it holds (E2.12,
# display-plan.md §10.2). Pure and host-tested.
cc_library(
    name = "proclabels",
    srcs = ["src/core/proclabels.c"],
    hdrs = ["src/core/proclabels.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "proclabels_test",
    size = "small",
    srcs = ["test/proclabels_test.c"],
    deps = [
        ":ktest",
        ":proclabels",
    ],
)

# The address-space calls programs made lately, for a fault to be set beside
# (2026-12-27). Pure and host-tested.
cc_library(
    name = "spacelog",
    srcs = ["src/core/spacelog.c"],
    hdrs = ["src/core/spacelog.h"],
    strip_include_prefix = "src",
)

cc_test(
    name = "spacelog_test",
    size = "small",
    srcs = ["test/spacelog_test.c"],
    deps = [
        ":ktest",
        ":spacelog",
    ],
)

# Whether a monitor is there, from the hot-plug line's readings, a bounce
# not counted (E2.11). Pure and host-tested.
cc_library(
    name = "hotplug",
    srcs = ["src/core/hotplug.c"],
    hdrs = ["src/core/hotplug.h"],
    strip_include_prefix = "src",
)

# A framebuffer's geometry and the fbdev structs that describe it (§10).
# Pure and host-tested: the mode comes from the command line.
cc_library(
    name = "fbinfo",
    srcs = ["src/core/fbinfo.c"],
    hdrs = ["src/core/fbinfo.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_library(
    name = "volinfo",
    srcs = ["src/core/volinfo.c"],
    hdrs = ["src/core/volinfo.h"],
    strip_include_prefix = "src",
    deps = [
        ":fat",
        ":xfs",
    ],
)

cc_library(
    name = "partition",
    srcs = ["src/core/partition.c"],
    hdrs = ["src/core/partition.h"],
    strip_include_prefix = "src",
    deps = [":storage"],
)

# Writing a partition table, DOS or GPT (plan K10.7): the reader's other half.
cc_library(
    name = "parttable",
    srcs = ["src/core/parttable.c"],
    hdrs = ["src/core/parttable.h"],
    strip_include_prefix = "src",
    deps = [
        ":partition",
        ":storage",
    ],
)

cc_library(
    name = "drivers_sdcard",
    srcs = ["src/drivers/sdcard.c"],
    hdrs = ["src/drivers/sdcard.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_library(
    name = "drivers_dwmmc",
    srcs = ["src/drivers/dwmmc.c"],
    hdrs = ["src/drivers/dwmmc.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":irqwait",
        ":arch_riscv",
        ":console",
        ":core_boot",
        ":drivers_gpio",
        ":drivers_sdcard",
        ":storage",
    ],
)

# A block device over memory the boot loader fetched: the fixture that lets a
# test filesystem be mounted on real hardware without rewriting the card.
cc_library(
    name = "drivers_ramdisk",
    srcs = ["src/drivers/ramdisk.c"],
    hdrs = ["src/drivers/ramdisk.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",":storage"],
)

cc_library(
    name = "drivers_virtio",
    srcs = [
        "src/drivers/virtio.c",
        "src/drivers/virtio_blk.c",
    ],
    hdrs = [
        "src/drivers/virtio.h",
        "src/drivers/virtio_blk.h",
    ],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":kernel_mem",
        ":storage",
    ],
)

# User mode: an address space of its own, and the way in and out of it.
cc_library(
    name = "kernel_uspace",
    srcs = [
        "src/arch/riscv/hibctx.S",
        "src/arch/riscv/hibtramp.S",
        "src/arch/riscv/switch.S",
        "src/kernel/hibernate.c",
        "src/kernel/hibresume.c",
        "src/kernel/syspower.c",
        "src/arch/riscv/uspace_entry.S",
        "src/kernel/sched.c",
        "src/kernel/backtrace.c",
        "src/kernel/chardev.c",
        "src/kernel/drm_syncobj.c",
        "src/kernel/drm_calls.c",
        "src/kernel/drm_trace.c",
        "src/kernel/drmcore.c",
        "src/kernel/syncfile.c",
        "src/kernel/kmsbuf.c",
        "src/kernel/kmsblob.c",
        "src/kernel/kmscommit.c",
        "src/kernel/kmstiming.c",
        "src/kernel/slowopen.c",
        "src/kernel/kmsdev.c",
        "src/kernel/drmdev.c",
        "src/kernel/pvr_bo.c",
        "src/kernel/pvr_ctx.c",
        "src/kernel/pvr_freelist.c",
        "src/kernel/pvr_prime.c",
        "src/kernel/pvr_query.c",
        "src/kernel/pvr_sched.c",
        "src/kernel/pvr_submit.c",
        "src/kernel/pvr_uobj.c",
        "src/kernel/pvr_tables.c",
        "src/kernel/pvr_target.c",
        "src/kernel/pvr_vmctx.c",
        "src/kernel/pvrdev.c",
        "src/kernel/vpu_cmd.c",
        "src/kernel/vpu_node.c",
        "src/kernel/vpu_pictures.c",
        "src/kernel/vpu_session.c",
        "src/kernel/vpudev.c",
        "src/kernel/jpudev.c",
        "src/kernel/jpunode.c",
        "src/kernel/jpu_selftest.c",
        "src/kernel/fbdev.c",
        "src/kernel/fdobjects.c",
        "src/kernel/labels.c",
        "src/kernel/displaypause.c",
        "src/kernel/virtualvsync.c",
        "src/kernel/memfd.c",
        "src/kernel/i2cdev.c",
        "src/kernel/freezetest.c",
        "src/kernel/irqthread.c",
        "src/kernel/kdl_cmds.c",
        "src/kernel/spidev.c",
        "src/kernel/pwmdev.c",
        "src/kernel/gpiodev.c",
        "src/kernel/pcmdev.c",
        "src/kernel/usbaudio.c",
        "src/kernel/usbbt.c",
        "src/kernel/usbbulk.c",
        "src/kernel/usbraw.c",
        "src/kernel/usbwifi.c",
        "src/kernel/usbvideo.c",
        "src/kernel/namedarea.c",
        "src/kernel/membership.c",
        "src/kernel/ports.c",
        "src/kernel/watchdog.c",
        "src/kernel/flock.c",
        "src/kernel/perm.c",
        "src/kernel/areafile.c",
        "src/kernel/testarea.c",
        "src/kernel/testdev.c",
        "src/kernel/testirq.c",
        "src/kernel/tty.c",
        "src/kernel/pty.c",
        "src/kernel/sock_tcp.c",
        "src/kernel/sys_priv.c",
        "src/kernel/sys_info.c",
        "src/kernel/sys_io.c",
        "src/kernel/sys_proc.c",
        "src/kernel/sys_sched.c",
        "src/kernel/sys_socket.c",
        "src/kernel/sys_stat.c",
        "src/kernel/sys_thread.c",
        "src/kernel/sys_time.c",
        "src/kernel/seccomp.c",
        "src/kernel/filepages.c",
        "src/kernel/shmem.c",
        "src/kernel/sock_netlink.c",
        "src/kernel/sock_unix.c",
        "src/kernel/unix_rights.c",
        "src/kernel/fastcall.c",
        "src/kernel/statcache.c",
        "src/kernel/vdso.c",
        "src/kernel/filecache.c",
        "src/kernel/sock_icmp.c",
        "src/kernel/sock_udp.c",
        "src/kernel/socket.c",
        "src/kernel/file.c",
        "src/kernel/pollwait.c",
        "src/kernel/signal.c",
        "src/kernel/syscall.c",
        "src/kernel/uspace.c",
    ],
    hdrs = [
        "src/arch/riscv/hibctx.h",
        "src/arch/riscv/hibtramp.h",
        "src/arch/riscv/sigframe.h",
        "src/kernel/hibernate.h",
        "src/kernel/hibresume.h",
        "src/kernel/syspower.h",
        "src/kernel/backtrace.h",
        "src/kernel/chardev.h",
        "src/kernel/drm_syncobj.h",
        "src/kernel/drm_calls.h",
        "src/kernel/drm_trace.h",
        "src/kernel/drmcore.h",
        "src/kernel/syncfile.h",
        "src/kernel/kmsbuf.h",
        "src/kernel/kmscommit.h",
        "src/kernel/kmstiming.h",
        "src/kernel/slowopen.h",
        "src/kernel/kmsdev.h",
        "src/kernel/drmdev.h",
        "src/kernel/pvr_bo.h",
        "src/kernel/pvr_ctx.h",
        "src/kernel/pvr_freelist.h",
        "src/kernel/pvr_prime.h",
        "src/kernel/pvr_query.h",
        "src/kernel/pvr_sched.h",
        "src/kernel/pvr_submit.h",
        "src/kernel/pvr_uobj.h",
        "src/kernel/pvr_tables.h",
        "src/kernel/pvr_target.h",
        "src/kernel/pvr_vmctx.h",
        "src/kernel/pvrdev.h",
        "src/kernel/vpu_cmd.h",
        "src/kernel/vpu_node.h",
        "src/kernel/vpu_pictures.h",
        "src/kernel/vpu_session.h",
        "src/kernel/vpudev.h",
        "src/kernel/jpudev.h",
        "src/kernel/fbdev.h",
        "src/kernel/labels.h",
        "src/kernel/displaypause.h",
        "src/kernel/virtualvsync.h",
        "src/kernel/i2cdev.h",
        "src/kernel/freezetest.h",
        "src/kernel/irqthread.h",
        "src/kernel/kdl_cmds.h",
        "src/kernel/spidev.h",
        "src/kernel/pwmdev.h",
        "src/kernel/gpiodev.h",
        "src/core/vf2_header.h",
        "src/kernel/pcmdev.h",
        "src/kernel/usbaudio.h",
        "src/kernel/usbbt.h",
        "src/kernel/usbbulk.h",
        "src/kernel/usbraw.h",
        "src/kernel/usbwifi.h",
        "src/kernel/usbvideo.h",
        "src/kernel/namedarea.h",
        "src/kernel/membership.h",
        "src/kernel/ports.h",
        "src/kernel/watchdog.h",
        "src/kernel/fdobjects.h",
        "src/kernel/memfd.h",
        "src/kernel/flock.h",
        "src/kernel/perm.h",
        "src/kernel/areafile.h",
        "src/kernel/testarea.h",
        "src/kernel/testdev.h",
        "src/kernel/testirq.h",
        "src/kernel/tty.h",
        "src/kernel/pty.h",
        "src/kernel/socket.h",
        "src/kernel/unix_rights.h",
        "src/kernel/fastcall.h",
        "src/kernel/statcache.h",
        "src/kernel/vdso.h",
        "src/kernel/filecache.h",
        "src/kernel/file.h",
        "src/kernel/pollwait.h",
        "src/kernel/signal.h",
        "src/kernel/sched.h",
        "src/kernel/seccomp.h",
        "src/kernel/filepages.h",
        "src/kernel/shmem.h",
        "src/kernel/abiput.h",
        "src/kernel/syscall.h",
        "src/kernel/uspace.h",
    ],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":kernel_fschange",
        ":kernel_kcost",
        ":access",
        ":arch_riscv",
        ":area",
        ":areapolicy",
        ":bpf",
        ":caps",
        ":console",
        ":cpumap",
        ":deadlines",
        ":drivers_dmac",
        ":drivers_pvr",
        ":drivers_usb",
        ":drivers_jpu",
        ":drivers_vpu",
        ":exec",
        ":fair",
        ":fbinfo",
        ":filecache",
        ":futexop",
        ":handles",
        ":hibimage",
        ":gpuended",
        ":hcistream",
        ":usbraw",
        ":wifiusb",
        ":wififrame",
        ":jpeghdr",
        ":jpuplan",
        ":kernel_areas",
        ":kernel_kdl",
        ":kernel_usbconfig",
        ":kernel_mem",
        ":kernel_net",
        ":kernel_procfs",
        ":kernel_random",
        ":kernel_swap",
        ":kernel_volumes",
        ":kernel_wallclock",
        ":kernel_xfs",
        ":klock",
        ":kms",
        ":kmsatomic",
        ":kmsfb",
        ":kobject",
        ":ksyms",
        ":lzblock",
        ":net",
        ":netlink_change",
        ":pagecache",
        ":pathres",
        ":pcmcheck",
        ":pgtable",
        ":portq",
        ":proclabels",
        ":ptyname",
        ":filelock",
        ":reclock",
        ":sensorlist",
        ":sigperm",
        ":sigrules",
        ":slotbits",
        ":spacelog",
        ":syncobj",
        ":tty",
        ":unwind",
        ":usbaudio",
        ":usbdesc",
        ":usbevents",
        ":usblist",
        ":usbstor",
        ":uvc",
        ":vfs",
        ":vma",
        ":vpubuf",
        ":vsync_book",
        ":waitmark",
    ],
)


# A generator for AT_RANDOM and anything else that wants unpredictable
# bytes. Carried over; what seeds it is a question for later (the ARM
# project ended up harvesting interrupt arrival times, because its seed was
# constant under emulation).
# **Waiting for a device instead of watching it.** Above `arch_riscv` and
# `klock` both, because it needs the interrupt controller from one and the
# ability to let go of the lock from the other — and `klock` already depends
# on `arch_riscv`, so a library needing both cannot live inside either.
#
# The scheduler is *installed* rather than depended on (`irqwait_set_sleeper`),
# which is what keeps this below the scheduler and so usable by a driver.
cc_library(
    name = "irqwait",
    srcs = ["src/kernel/irqwait.c"],
    hdrs = ["src/kernel/irqwait.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":klock",
        ":storage",  # rwlock's layout, for the stuck report
    ],
)

cc_library(
    name = "kernel_random",
    srcs = ["src/kernel/random.c"],
    hdrs = ["src/kernel/random.h"],
    strip_include_prefix = "src",
    deps = [
        ":crypto_hash",
        ":entropy",
    ],
)

# **The entropy pool, on its own.** It was part of `kernel_random`, which
# the architecture layer may not depend on — and the architecture layer is
# where the samples come from, because the trap path is the only place that
# sees how long real work took. Splitting it lets the sampler and the
# consumer both depend on the pool without the lower layer depending on the
# higher one.
cc_library(
    name = "entropy",
    srcs = ["src/kernel/entropy.c"],
    hdrs = ["src/kernel/entropy.h"],
    strip_include_prefix = "src",
    deps = [":crypto_hash"],
)

# Ed25519 signature verification (and the field and SHA-512 under it), for
# netboot offers signed by the server. Pure, host-tested against RFC 8032.
cc_library(
    name = "crypto_sign",
    srcs = [
        "src/lib/ed25519.c",
        "src/lib/fe25519.c",
        "src/lib/sha512.c",
    ],
    hdrs = [
        "src/lib/ed25519.h",
        "src/lib/fe25519.h",
        "src/lib/sha512.h",
    ],
    strip_include_prefix = "src",
)

# The MKNB netboot client (core/net/netboot.h): pure, host-tested against
# a fake server and hostile datagrams.
cc_library(
    name = "netboot",
    srcs = ["src/core/net/netboot.c"],
    hdrs = ["src/core/net/netboot.h"],
    strip_include_prefix = "src",
    deps = [
        ":crypto_hash",
        ":crypto_sign",
        ":net",
    ],
)

# The netboot client on the live interface, and the image as the root disk.
cc_library(
    name = "kernel_netboot",
    srcs = ["src/kernel/netboot.c"],
    hdrs = ["src/kernel/netboot.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":crypto_hash",
        ":kernel_mem",
        ":kernel_net",
        ":kernel_random",
        ":netboot",
    ],
)

# SHA-256, which the entropy pool reads itself through.
cc_library(
    name = "crypto_hash",
    srcs = ["src/lib/sha256.c"],
    hdrs = ["src/lib/sha256.h"],
    strip_include_prefix = "src",
)

# The live block device and the cache over it.
# What this machine actually is, measured: the numbers the scheduler's
# design depends on (docs/ROADMAP.md, and the scheduler plan's Phase 0).
cc_library(
    name = "kernel_probe",
    srcs = ["src/kernel/probe.c"],
    hdrs = ["src/kernel/probe.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":core_boot",
        ":cpufreq",
        ":drivers_cpufreq",
        ":drivers_gpio",
        ":drivers_i2c",
    ],
)

cc_library(
    name = "kernel_wallclock",
    srcs = ["src/kernel/wallclock.c"],
    hdrs = ["src/kernel/wallclock.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":core_boot",
    ],
)

cc_library(
    name = "kernel_procfs",
    srcs = [
        "src/kernel/procfs.c",
        "src/kernel/synthfs.c",
    ],
    hdrs = [
        "src/kernel/procfs.h",
        "src/kernel/synthfs.h",
    ],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":core_boot",
        ":kernel_mem",
        ":taskpath",
        ":vfs",
    ],
)

# The frequency governor on the housekeeping beat: load from the
# scheduler's per-hart accounting, sensor and divider from the composition
# root.
cc_library(
    name = "kernel_govern",
    srcs = ["src/kernel/govern.c"],
    hdrs = ["src/kernel/govern.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":cpufreq",
        ":kernel_uspace",
    ],
)

# The layout of /dev/system_info alone, for the programs that map it.
cc_library(
    name = "sysinfo_layout",
    hdrs = ["src/core/sysinfo.h"],
    strip_include_prefix = "src",
    visibility = ["//userland/ui/apps/tasks:__pkg__"],
)

# The generated files that describe the running process and the machine.
cc_library(
    name = "kernel_procfiles",
    srcs = [
        "src/kernel/aliastest.c",
        "src/kernel/cpuwhy.c",
        "src/kernel/netpolicy.c",
        "src/kernel/kprof.c",
        "src/kernel/pcsample.c",
        "src/kernel/procfiles.c",
        "src/kernel/procnet.c",
        "src/kernel/proctext.c",
        "src/kernel/sysarea.c",
    ],
    hdrs = [
        "src/core/sysinfo.h",
        "src/kernel/aliastest.h",
        "src/kernel/cpuwhy.h",
        "src/kernel/kprof.h",
        "src/kernel/pcsample.h",
        "src/kernel/procfiles.h",
        "src/kernel/netpolicy.h",
        "src/kernel/procnet.h",
        "src/kernel/proctext.h",
        "src/kernel/sysarea.h",
    ],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":kernel_kcost",
        ":kernel_areas",
        ":klock",
        ":arch_riscv",
        ":core_boot",
        ":drivers_ccache",
        ":kernel_disk",
        ":kernel_net",
        ":net",
        ":kernel_procfs",
        ":kernel_uspace",
        ":kernel_volumes",
        ":kernel_wallclock",
        ":kfmt",
        ":loadavg",
        ":vfs",
        ":vma",
    ],
)

cc_library(
    name = "kernel_disk",
    srcs = ["src/kernel/disk.c"],
    hdrs = ["src/kernel/disk.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":console",
        ":drivers_dwmmc",
        ":drivers_pci",
        ":drivers_ramdisk",
        ":irqwait",
        ":kobject",
        ":drivers_virtio",
        ":kernel_mem",
        ":partition",
        ":storage",
        ":volinfo",
        ":xfs",
    ],
)

# The board's own Ethernet. Everything its register map, PHY and clocks
# needed was measured by the probe below first — CLAUDE.md §3 records what,
# and why a driver written before that would have been the wrong driver.
cc_library(
    name = "drivers_dwmac",
    srcs = ["src/drivers/dwmac.c"],
    hdrs = ["src/drivers/dwmac.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":core_boot",
        ":drivers_gpio",
        ":kernel_mem",
    ],
)

# Reconnaissance for the board's own Ethernet: which of the two controllers,
# which DesignWare register generation, which PHY, and whether it clocks.
# Reads only; the driver follows once the board has answered.
cc_library(
    name = "dwmac_probe",
    srcs = ["src/drivers/dwmac_probe.c"],
    hdrs = ["src/drivers/dwmac_probe.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":console",
        ":core_boot",
        ":drivers_gpio",
    ],
)

# The mount table: which filesystem is mounted where, and automount by the
# filesystem's label. ROOT becomes /, the FAT boot partition /boot, anything
# else a volume under /volumes.
cc_library(
    name = "kernel_volumes",
    srcs = [
        "src/kernel/fatmount.c",
        "src/kernel/volumes.c",
        "src/kernel/xfsboot.c",
    ],
    hdrs = [
        "src/kernel/fatmount.h",
        "src/kernel/volumes.h",
        "src/kernel/xfsboot.h",
    ],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":console",
        ":fat",
        ":irqwait",
        ":kernel_disk",
        ":kernel_mem",
        ":kernel_wallclock",
        ":kfmt",
        ":vfs",
        ":xfs",
    ],
)

# The filesystem port and the mount table: FAT volumes and netfs exports are
# mounted here; the root XFS stays the kernel's own. Pure, host-tested.
# Resolving `.`, `..` and links a component at a time. Pure, host-tested.
cc_library(
    name = "pathres",
    srcs = ["src/core/pathres.c"],
    hdrs = ["src/core/pathres.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_library(
    name = "overlay",
    srcs = ["src/core/overlay.c"],
    hdrs = ["src/core/overlay.h"],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

cc_library(
    name = "vfs",
    srcs = ["src/core/vfs.c"],
    hdrs = ["src/core/vfs.h"],
    strip_include_prefix = "src",
    deps = [
        ":core_boot",
        ":xfs",
    ],
)

# netfs: a directory on the workstation (tools/netfs), read and
# written as a filesystem. The protobuf codec and the client are pure and
# host-tested; the kernel supplies the TCP transport.
cc_library(
    name = "netfs",
    srcs = [
        "src/core/netfs.c",
        "src/core/pb.c",
    ],
    hdrs = [
        "src/core/netfs.h",
        "src/core/pb.h",
    ],
    strip_include_prefix = "src",
    deps = [":core_boot"],
)

# The netfs transport over the kernel's TCP, and the boot-time mount.
cc_library(
    name = "kernel_netfs_tcp",
    srcs = ["src/kernel/netfs_tcp.c"],
    hdrs = ["src/kernel/netfs_tcp.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":arch_riscv",
        ":console",
        ":kernel_net",
        ":kernel_uspace",
        ":kernel_xfs",
        ":net",
        ":netfs",
    ],
)

# One count of everything that can change what a filesystem answers (kernel/fschange.h): on its own, below
# every layer that changes something and every one that keeps an answer.
cc_library(
    name = "kernel_fschange",
    srcs = ["src/kernel/fschange.c"],
    hdrs = ["src/kernel/fschange.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
)

# Cycles of named stretches of kernel code (kernel/kcost.h): on its own, so that any layer may time itself.
cc_library(
    name = "kernel_kcost",
    srcs = ["src/kernel/kcost.c"],
    hdrs = ["src/kernel/kcost.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":core_boot",
        ":kfmt",
        ":xfs",
    ],
)

# The filesystem on the disk: the carried-over XFS over the live cache.
cc_library(
    name = "kernel_xfs",
    srcs = [
        "src/kernel/netfsmount.c",
        "src/kernel/overlayfs.c",
        "src/kernel/xfsmount.c",
    ],
    hdrs = [
        "src/kernel/netfsmount.h",
        "src/kernel/overlayfs.h",
        "src/kernel/xfsmount.h",
    ],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":console",
        ":crypto_hash",
        ":kernel_disk",
        ":kernel_fschange",
        ":kernel_hwhash",
        ":kernel_kcost",
        ":kernel_mem",
        ":netfs",
        ":vfs",
        ":kernel_wallclock",
        ":kernel_volumes",
        ":fat",
        ":overlay",
        ":xfs",
    ],
)

# Swap: pages kept in a file on the filesystem, the way Windows keeps a page
# file. It needs the filesystem only to find the file's blocks — swapping
# overwrites them and changes no metadata — and the block cache to move the
# pages.
cc_library(
    name = "kernel_swap",
    srcs = ["src/kernel/swap.c"],
    hdrs = ["src/kernel/swap.h"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":console",
        ":kernel_disk",
        ":kernel_xfs",
    ],
)

# ── the kernel ─────────────────────────────────────────────────────────────

# memset and friends: the kernel links no libc, and the compiler emits calls
# to these for a structure initialiser. Kernel-only — the host tests above
# use the host's, which is why this is not in :kfmt.
cc_library(
    name = "kmem",
    srcs = ["src/lib/kmem.c"],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
)

cc_library(
    name = "arch_riscv",
    srcs = [
        "src/arch/riscv/mmu.c",
        "src/arch/riscv/plic.c",
        "src/arch/riscv/fp.S",
        "src/arch/riscv/fp.c",
        "src/arch/riscv/sbi.c",
        "src/arch/riscv/sbifw.c",
        "src/arch/riscv/smp.c",
        "src/arch/riscv/start.S",
        "src/arch/riscv/timer.c",
        "src/arch/riscv/trap.c",
        "src/arch/riscv/trap_entry.S",
        "src/arch/riscv/vdso.S",
        "src/kernel/irq.c",
    ],
    hdrs = [
        "src/arch/riscv/frame.h",
        "src/arch/riscv/layout.h",
        "src/arch/riscv/mmu.h",
        "src/arch/riscv/plic.h",
        "src/arch/riscv/cache.h",
        "src/arch/riscv/fp.h",
        "src/arch/riscv/sbi.h",
        "src/arch/riscv/sbifw.h",
        "src/arch/riscv/smp.h",
        "src/arch/riscv/spinlock.h",
        "src/arch/riscv/timer.h",
        "src/arch/riscv/trap.h",
        "src/kernel/irq.h",
    ],
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":entropy",
        ":console",
        ":kobject",
        ":pgtable",
    ],
    # _start is referenced by nothing, so without this the linker drops it
    # from the archive and the image boots into whatever follows.
    alwayslink = True,
)

cc_library(
    name = "board_jh7110",
    srcs = [
        "src/board/jh7110/console.c",
        "src/board/jh7110/main.c",
        "src/board/jh7110/selftest.c",
        "src/board/jh7110/uart.c",
        "src/board/jh7110/usertest.S",
    ],
    hdrs = [
        "src/board/jh7110/console.h",
        "src/board/jh7110/selftest.h",
        "src/board/jh7110/uart.h",
        "src/board/jh7110/version.h",
    ],
    # The series comes from the monorepo's single constant (Rule 28). It has
    # to be defined on the target that compiles main.c, not on the binary:
    # a local_define does not reach a dependency.
    local_defines = ['MINIKERN_VERSION=\\"%s\\"' % RIO_VERSION] + select({
        ":hardened": ["MINIKERN_HARDENED"],
        "//conditions:default": [],
    }),
    strip_include_prefix = "src",
    target_compatible_with = ["//kernel/platforms:riscv64"],
    deps = [
        ":bootlogo",
        ":bootprogress",
        ":kernel_areas",
        ":kernel_kdl",
        ":kernel_probe",
        ":kdl_io",
        ":crypto_hash",
        ":arch_riscv",
        ":console",
        ":core_boot",
        ":drivers_display",
        ":drivers_i2c",
        ":drivers_pwm",
        ":drivers_jpu",
        ":drivers_vpu",
        ":drivers_pwmdac",
        ":drivers_dmac",
        ":drivers_temp",
        ":drivers_crypto",
        ":drivers_trng",
        ":gpuended",
        ":hcistream",
        ":usbraw",
        ":wifiusb",
        ":wififrame",
        ":jpeghdr",
        ":jpuplan",
        ":kernel_procfs",
        ":drivers_usb",
        ":kernel_hiddev",
        ":kernel_usbconfig",
        ":kernel_usbdisk",
        ":kernel_diskctl",
        ":drivers_spi",
        ":drivers_wdt",
        ":drivers_gpio",
        ":drivers_pci",
        ":drivers_virtio",
        ":kernel_disk",
        ":kernel_mem",
        ":kernel_govern",
        ":kernel_procfiles",
        ":kernel_netboot",
        ":kernel_netfs_tcp",
        ":kernel_net",
        ":kernel_swap",
        ":kernel_uspace",
        ":virtio_net",
        ":drivers_dwmac",
        ":dwmac_probe",
        ":kernel_volumes",
        ":kernel_xfs",
    ],
    alwayslink = True,
)

kernel_binary(
    name = "kernel",
    srcs = [],
    deps = [
        ":arch_riscv",
        ":board_jh7110",
        ":drivers_gpio",
        ":drivers_pci",
        ":drivers_virtio",
        ":kernel_disk",
        ":kernel_mem",
        ":kernel_swap",
        ":kernel_uspace",
        ":kernel_xfs",
        ":kmem",
    ],
)

# The same kernel for a real VisionFive 2: linked at DRAM's base plus 2 MiB,
# which on this board is 0x40200000 rather than QEMU's 0x80200000, and emitted
# as a flat image because that is what a loader's `booti` takes.
kernel_binary(
    name = "kernel_board",
    srcs = [],
    binary = True,
    load_address = "0x40200000",
    tags = ["manual"],
    deps = [
        ":arch_riscv",
        ":board_jh7110",
        ":drivers_gpio",
        ":drivers_pci",
        ":drivers_virtio",
        ":kernel_disk",
        ":kernel_mem",
        ":kernel_swap",
        ":kernel_uspace",
        ":kernel_xfs",
        ":kmem",
    ],
)

# **The board link, emitted as an ELF so it has symbols.** Identical to
# `kernel_board` in every input and link option but `--oformat=binary`, so an
# address printed by the running kernel resolves here exactly. Needed because
# the image a loader takes is flat and carries no symbol table, and the QEMU
# kernel is linked at a different address with a different layout — resolving
# a board address against it gives a plausible symbol rather than the right
# one, which is worse than no answer.
kernel_binary(
    name = "kernel_board_elf",
    srcs = [],
    load_address = "0x40200000",
    tags = ["manual"],
    deps = [
        ":arch_riscv",
        ":board_jh7110",
        ":drivers_gpio",
        ":drivers_pci",
        ":drivers_virtio",
        ":kernel_disk",
        ":kernel_mem",
        ":kernel_swap",
        ":kernel_uspace",
        ":kernel_xfs",
        ":kmem",
    ],
)

kernel_image(
    name = "minikern_board",
    kernel = ":kernel_board",
    tags = ["manual"],
)

# The symbol-bearing twin, through the same board transition. `nm` on this
# resolves an address the running board printed.
kernel_image(
    name = "minikern_board_elf",
    kernel = ":kernel_board_elf",
    tags = ["manual"],
)

kernel_image(
    name = "minikern",
    kernel = ":kernel",
    tags = ["manual"],
)

# ── a user program ─────────────────────────────────────────────────────────
#
# An ordinary static ELF64, built with the same toolchain at a user address
# and depending on nothing from the kernel. It reads the state the kernel
# started it in — argc, argv, the environment, the auxiliary vector — and
# reports it, so the test checks the kernel's work from outside rather than
# trusting the kernel's own account of it.

# Four threads and a shared counter, with no runtime between the kernel and
# the result: the reproducer for the four-hart race (CLAUDE.md, docs/ROADMAP.md
# §0). It **passes** — raw clone, atomics and a futex mutex are all correct
# at this scale — which is what narrowed the remaining fault to something a
# Go runtime does that this does not.
# Resolves a name from user space, which is the roadmap's DNS item: the
# resolver's address was learned from DHCP and stored where nothing in user
# space could read it. Exits with a bitmask of the steps that passed.
# Two threads talking over a unix-domain socket, which is the roadmap's
# "nothing local can talk over a socket". Exits with a bitmask of the checks
# that passed.
# Asks the kernel what interfaces exist, over netlink — the roadmap's "no way
# for a program to ask what interfaces exist". It parses the replies by
# stepping the message lengths, because a test that only checked bytes came
# back would pass against an encoder whose lengths are wrong.
user_binary(
    name = "netlinkask",
    srcs = [
        "src/userland/netlink/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "netlinkask.elf",
    program = ":netlinkask",
)

# A private file mapping in 2 MiB pages. Exits with a bitmask of the checks
# that passed.
user_binary(
    name = "hugefile",
    srcs = [
        "src/userland/hugefile/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "hugefile.elf",
    program = ":hugefile",
)

# Transparent huge pages, and the page-by-page operations on them. Exits
# with a bitmask of the checks that passed.
user_binary(
    name = "thp",
    srcs = [
        "src/userland/start.S",
        "src/userland/thp/main.c",
    ],
)

user_image(
    name = "thp.elf",
    program = ":thp",
)

# `nanosleep` interrupted by a signal: EINTR and the time left. Exits with a
# bitmask of the checks that passed.
user_binary(
    name = "sleepintr",
    srcs = [
        "src/userland/race/clone.S",
        "src/userland/sleepintr/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "sleepintr.elf",
    program = ":sleepintr",
)

# A signal to the process taken by the thread that can take it: the
# process-wide pending set. Exits with a bitmask of the checks that passed.
user_binary(
    name = "sigshared",
    srcs = [
        "src/userland/race/clone.S",
        "src/userland/sigshared/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "sigshared.elf",
    program = ":sigshared",
)

# Saved ids: a privilege drop undone through the saved uid, and one that
# cannot be. Exits with a bitmask of the checks that passed.
user_binary(
    name = "ids",
    srcs = [
        "src/userland/ids/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "ids.elf",
    program = ":ids",
)

# W^X: a mapping that is writable and executable is refused at `mmap` and
# `mprotect`, and the write-then-flip a JIT does still works. Exits with a
# bitmask of the checks that passed, 63 for all six.
user_binary(
    name = "wx",
    srcs = [
        "src/userland/start.S",
        "src/userland/wx/main.c",
    ],
)

user_image(
    name = "wx.elf",
    program = ":wx",
)

# /dev/watchdog from a process: the timeout read and set, keep-alives, a
# second holder refused, and the magic close that hands the feeding back.
# Exits with a bitmask of the checks that passed, 63 for all six.
user_binary(
    name = "wdog",
    srcs = [
        "src/userland/start.S",
        "src/userland/wdog/main.c",
    ],
)

user_image(
    name = "wdog.elf",
    program = ":wdog",
)

# Dirty rectangles on /dev/fb0: a band drawn and marked, an off-screen and
# a bad-pointer rectangle, a second mark after a flush. 15 for all four.
user_binary(
    name = "fbdirty",
    srcs = [
        "src/userland/fbdirty/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "fbdirty.elf",
    program = ":fbdirty",
)

# What the CPU does to a 1080p frame: the best of eight clears and copies,
# in MB/s — the baseline display acceleration is weighed against.
user_binary(
    name = "memspeed",
    srcs = [
        "src/userland/memspeed/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "memspeed.elf",
    program = ":memspeed",
)

# The overlay plane from a program: a card drawn in /dev/fb0's overlay area
# and shown scaled 2×, a request past the area and a bad pointer refused,
# taken down, then left up for close to take down. 15 for all four.
user_binary(
    name = "fboverlay",
    srcs = [
        "src/userland/fboverlay/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "fboverlay.elf",
    program = ":fboverlay",
)

# /dev/i2c-5 from a program, read-only: the PMIC's id and core-rail
# registers through I2C_RDWR, and the shapes it must refuse. 127.
user_binary(
    name = "i2cdev",
    srcs = [
        "src/userland/i2cdev/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "i2cdev.elf",
    program = ":i2cdev",
)

# /dev/spidev0.0 through the operator's jumper (minikern.spi.jumper): bytes
# sent come back; the settings and the refusals. 63; 39 without the routing.
user_binary(
    name = "spidev",
    srcs = [
        "src/userland/spidev/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "spidev.elf",
    program = ":spidev",
)

# /dev/pwmchip0 (Linux 6.13's PWM character device): request, round, set,
# read back, free, and the refusals. 127.
user_binary(
    name = "pwmdev",
    srcs = [
        "src/userland/pwmdev/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "pwmdev.elf",
    program = ":pwmdev",
)

# A line typed at the console, read by a blocked program: woken by the UART's
# receive interrupt now that nothing polls it. Exits with the line's length.
user_binary(
    name = "ttyread",
    srcs = [
        "src/userland/ttyread/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "ttyread.elf",
    program = ":ttyread",
)

# Rule 25's syscall surface, second program: the signal frame placed and
# read through a hostile stack pointer, descriptor-table exhaustion, and a
# path argument unmapped by another thread while the call reads it. Each
# hostile case runs in a child; the parent surviving to report is the
# kernel surviving. Exits with a bitmask of the checks that passed, 127.
user_binary(
    name = "sigframe",
    srcs = [
        "src/userland/race/clone.S",
        "src/userland/sigframe/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "sigframe.elf",
    program = ":sigframe",
)

# `/dev/fb0` as a file: read, write and lseek move one position through the
# pixels, and only root and the video group may open it. Exits with a
# bitmask of the checks that passed, 127 for all seven.
user_binary(
    name = "fbrw",
    srcs = [
        "src/userland/fbrw/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "fbrw.elf",
    program = ":fbrw",
)

# `fstrim` through FITRIM: the system-call contract around a trim, on a
# RAM-disk XFS so no real drive is touched. Exits with a bitmask of the
# checks that passed.
user_binary(
    name = "fstrim",
    srcs = [
        "src/userland/fstrim/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "fstrim.elf",
    program = ":fstrim",
)

# XFSCHECK's contract from a program (ROADMAP §3 L2): the live check of the
# root, a report in kernel memory EFAULT, a non-root caller EPERM. The exit
# status is a bitmask of the checks that passed.
user_binary(
    name = "xfscheckprog",
    srcs = [
        "src/userland/start.S",
        "src/userland/xfscheck/main.c",
    ],
)

user_image(
    name = "xfscheck.elf",
    program = ":xfscheckprog",
)

user_binary(
    name = "unixsock",
    srcs = [
        "src/userland/start.S",
        "src/userland/unixsock/main.c",
    ],
)

user_image(
    name = "unixsock.elf",
    program = ":unixsock",
)

user_binary(
    name = "resolve",
    srcs = [
        "src/userland/resolve/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "resolve.elf",
    program = ":resolve",
)

user_binary(
    name = "race",
    srcs = [
        "src/userland/race/clone.S",
        "src/userland/race/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "race.elf",
    program = ":race",
)

# Does a real fork isolate the two processes? Written to be the proof rather
# than a demonstration: both sides write the same addresses and each checks
# it sees only its own.
user_binary(
    name = "waitloop",
    srcs = [
        "src/userland/start.S",
        "src/userland/waitloop/main.c",
    ],
)

user_image(
    name = "waitloop.elf",
    program = ":waitloop",
)

user_binary(
    name = "forktest",
    srcs = [
        "src/userland/forktest/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "forktest.elf",
    program = ":forktest",
)

# One busy thread and nothing else, for measuring the preemption model: with
# no competition there is no slice to end, so the timer interrupt count this
# produces is the model's own overhead.
user_binary(
    name = "spin",
    srcs = [
        "src/userland/spin/main.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "spin.elf",
    program = ":spin",
)

user_binary(
    name = "init",
    srcs = [
        "src/userland/init.c",
        "src/userland/start.S",
    ],
)

user_image(
    name = "init.elf",
    program = ":init",
)

# ── the emulator ───────────────────────────────────────────────────────────
#
# Unlike the board this kernel targets, QEMU's virt machine models everything
# the kernel needs: SBI (through OpenSBI), the PLIC, the CLINT and virtio. So
# the whole bring-up is verifiable here, which is the opposite of the
# position the ARM project ended in with three stubbed registers.

sh_test(
    name = "boot_qemu_test",
    size = "medium",
    srcs = ["test/boot_qemu_test.sh"],
    args = ["$(rootpath :minikern)"],
    data = [":minikern"],
    tags = ["manual"],
)

# P0.3: the trap path, proved by taking deliberate faults.
sh_test(
    name = "selftest_qemu_test",
    size = "medium",
    srcs = ["test/selftest_qemu_test.sh"],
    args = ["$(rootpath :minikern)"],
    data = [":minikern"],
    tags = ["manual"],
)

# P4.1: a real block device, and the first thing on this architecture to
# exercise the carried-over buffer cache against one.
sh_test(
    name = "disk_qemu_test",
    size = "medium",
    srcs = ["test/disk_qemu_test.sh"],
    args = ["$(rootpath :minikern)"],
    data = [":minikern"],
    tags = ["manual"],
)

# P4.4: XFS on a real device — the whole stack, judged against filesystems
# the vendor's own tools made and call clean.
sh_test(
    name = "xfs_qemu_test",
    size = "large",
    srcs = ["test/xfs_qemu_test.sh"],
    args = ["$(rootpath :minikern)"],
    data = [":minikern"],
    tags = ["manual"],
)

# P2: user mode — a process, its own address space, and syscalls.
sh_test(
    name = "user_qemu_test",
    size = "medium",
    srcs = ["test/user_qemu_test.sh"],
    args = ["$(rootpath :minikern)"],
    data = [":minikern"],
    tags = ["manual"],
)

# P2.1: the whole machine — firmware to a program's own account of how it
# was started.
sh_test(
    name = "init_qemu_test",
    size = "large",
    srcs = ["test/init_qemu_test.sh"],
    args = [
        "$(rootpath :minikern)",
        "$(rootpath :init.elf)",
    ],
    data = [
        ":init.elf",
        ":minikern",
    ],
    tags = ["manual"],
)

# P2.4: the goal. A stock gc Go binary for linux/riscv64, built by the
# ordinary Go rules and knowing nothing about this kernel, running unchanged.
sh_test(
    name = "go_qemu_test",
    size = "large",
    srcs = ["test/go_qemu_test.sh"],
    args = [
        "$(rootpath :minikern)",
        "$(rootpath //kernel/src/userland/gotest:gotest)",
    ],
    data = [
        ":minikern",
        "//kernel/src/userland/gotest:gotest",
    ],
    tags = ["manual"],
)

# §0's reproducer: the four-hart race, hammered until it shows.
#
# Not a gate — the thing it looks for is known to be there — but the
# instrument that makes a question about it answerable in minutes rather than
# a day. See `test/race_qemu_test.sh`.
sh_test(
    name = "race_qemu_test",
    size = "large",
    srcs = ["test/race_qemu_test.sh"],
    args = [
        "$(rootpath :minikern)",
        "$(rootpath //kernel/src/userland/racestress:racestress)",
    ],
    data = [
        ":minikern",
        "//kernel/src/userland/racestress:racestress",
    ],
    tags = ["manual"],
)

# P3: four harts, and a Go program using all of them.
sh_test(
    name = "smp_qemu_test",
    size = "large",
    srcs = ["test/smp_qemu_test.sh"],
    args = [
        "$(rootpath :minikern)",
        "$(rootpath //kernel/src/userland/gotest:gotest)",
    ],
    data = [
        ":minikern",
        "//kernel/src/userland/gotest:gotest",
    ],
    tags = ["manual"],
)

# P5: the network — the carried-over stack on a new adapter.
sh_test(
    name = "net_qemu_test",
    size = "large",
    srcs = ["test/net_qemu_test.sh"],
    args = ["$(rootpath :minikern)"],
    data = [":minikern"],
    tags = ["manual"],
)

# P7: Go's net package, which needs the descriptor layer, a real epoll and
# sockets over the carried-over stack.
sh_test(
    name = "netgo_qemu_test",
    size = "large",
    srcs = ["test/netgo_qemu_test.sh"],
    args = [
        "$(rootpath :minikern)",
        "$(rootpath //kernel/src/userland/netgo:netgo)",
    ],
    data = [
        ":minikern",
        "//kernel/src/userland/netgo:netgo",
    ],
    tags = ["manual"],
)

# Static analysis, in SonarQube's place — and a better fit than it, because
# these can be told the target triple and the absence of a libc, where Sonar's
# rules are tuned for application code and argue with memory-mapped registers,
# inline assembly and bare-metal patterns. (The server also has no C analyser
# at all: 27 languages, none of them C.)
#
# Tagged `manual` for the same reason the packaging targets are: they shell out
# to host tools that are not on every machine, and the whole-tree green check
# has to stay green. The consequence is the same too — run them explicitly,
# with `bazel test //kernel:analysis`.
sh_test(
    name = "clang_tidy_test",
    size = "large",
    srcs = ["test/clang_tidy_test.sh"],
    data = ["//third_party/c/powervr:analysis_headers"] + glob([
        "src/**/*.c",
        "src/**/*.h",
    ]),
    tags = [
        "external",
        "manual",
    ],
)

sh_test(
    name = "clang_analyze_test",
    size = "large",
    srcs = ["test/clang_analyze_test.sh"],
    data = ["//third_party/c/powervr:analysis_headers"] + glob([
        "src/**/*.c",
        "src/**/*.h",
    ]),
    tags = [
        "external",
        "manual",
    ],
)

sh_test(
    name = "cppcheck_test",
    size = "large",
    srcs = ["test/cppcheck_test.sh"],
    data = ["//third_party/c/powervr:analysis_headers"] + glob([
        "src/**/*.c",
        "src/**/*.h",
    ]),
    tags = [
        "external",
        "manual",
    ],
)

test_suite(
    name = "analysis",
    tags = ["manual"],
    tests = [
        ":clang_analyze_test",
        ":clang_tidy_test",
        ":cppcheck_test",
    ],
)

# The board suite: every self-test this kernel has, on the real VisionFive 2.
#
# **`manual`, and for a stronger reason than the QEMU targets.** Those need a
# host tool; this needs the physical board attached to this machine, powered
# through the operator's relay on `/dev/ttyACM0`, its console on
# `/dev/ttyUSB0`, and a web server handing out the image. It is the gate that
# matters — the emulator agrees with whatever you believed — and it is the one
# a wildcard build must never reach for.
#
# `test/hil/board.py` is one boot; `test/hil/suite.py` is the cases. Python
# and `pyserial` because the harness talks to two serial ports and waits on
# prompts, which is not work for the kernel's own toolchain; it is an external
# instrument in the same category as `sonar-scanner`, and nothing built or
# tested here depends on it.
sh_test(
    name = "hil_test",
    size = "enormous",
    srcs = ["test/hil_test.sh"],
    data = [
        "test/hil/board.py",
        "test/hil/image.py",
        "test/hil/suite.py",
    ],
    tags = [
        "external",
        "manual",
    ],
)

test_suite(
    name = "qemu_tests",
    tags = ["manual"],
    tests = [
        ":boot_qemu_test",
        ":disk_qemu_test",
        ":go_qemu_test",
        ":init_qemu_test",
        ":net_qemu_test",
        ":netgo_qemu_test",
        ":selftest_qemu_test",
        ":smp_qemu_test",
        ":user_qemu_test",
        ":xfs_qemu_test",
    ],
)

# The first program built against a C library (musl, ROADMAP §10): stdio,
# malloc and the soft-float `long double` path. Exits 0 when all pass.
musl_binary(
    name = "musl_hello",
    srcs = ["src/userland/musl_hello/main.c"],
)

user_image(
    name = "musl_hello.elf",
    program = ":musl_hello",
)

# The virtual framebuffer from a program's side (ROADMAP §10): /dev/fb0
# opened, described and mapped shared by an ordinary fbdev client built
# against musl. Exits with a bitmask of the checks that passed (255 = all).
musl_binary(
    name = "fbtest",
    srcs = ["src/userland/fbtest/main.c"],
)

user_image(
    name = "fbtest.elf",
    program = ":fbtest",
)

# A test card and a moving square on /dev/fb0, for a person at the monitor:
# the HDMI check a log cannot make (ROADMAP §10).
musl_binary(
    name = "fbdemo",
    srcs = ["src/userland/fbdemo/main.c"],
)

user_image(
    name = "fbdemo.elf",
    program = ":fbdemo",
)

# ---------------------------------------------------------------------------
# Fuzzing (ROADMAP §9)
#
# Four harnesses, one per parser that reads input from outside the kernel:
# an ELF a user supplies, the firmware's device tree, a monitor's EDID and
# the start of an XFS disk. Each is built twice from the same source:
#
#   <name>_replay  a cc_test that feeds every committed input under
#                  //testdata/fuzz/kernel/<Name>/
#                  through the harness — the regression gate, run by every
#                  `bazel test`, part of the `cve` suite;
#   <name>         the libFuzzer binary, `manual` because it is run by
#                  hand: `gen_fuzz_c.sh <name> [secs]` builds it with the
#                  whole tree instrumented (coverage, ASan, UBSan) — a flag
#                  on the command line, since a `copts` here would reach
#                  only the harness — and moves any crasher into the corpus.
#
# The corpus is the monorepo's central one, staged by the same rule the Go
# fuzz tests use.
fuzz_corpus(
    name = "fuzz_corpus",
    package = "kernel",
)

cc_library(
    name = "fuzz_replay",
    testonly = True,
    srcs = ["test/fuzz/replay.c"],
    hdrs = ["test/fuzz/fuzz.h"],
    strip_include_prefix = "test/fuzz",
)

FUZZ_HARNESSES = {
    "fuzz_bootopts": ("FuzzBootopts", [":core_boot"]),
    "fuzz_edid": ("FuzzEdid", [":display_mode"]),
    "fuzz_elf": ("FuzzElf", [":exec"]),
    "fuzz_fdt": ("FuzzFdt", [":core_boot"]),
    "fuzz_hibimage": ("FuzzHibimage", [":hibimage"]),
    "fuzz_lzblock": ("FuzzLzblock", [":lzblock"]),
    "fuzz_xfs": ("FuzzXfs", [
        ":crypto",
        ":storage",
        ":xfs",
    ]),
}

[cc_test(
    name = name + "_replay",
    size = "small",
    srcs = ["test/fuzz/%s.c" % name],
    args = ["$(rootpath :fuzz_corpus)/" + corpus],
    data = [":fuzz_corpus"],
    deps = deps + [":fuzz_replay"],
) for name, (corpus, deps) in FUZZ_HARNESSES.items()]

[cc_binary(
    name = name,
    testonly = True,
    srcs = [
        "test/fuzz/%s.c" % name,
        "test/fuzz/fuzz.h",
    ],
    copts = ["-Ikernel/test/fuzz"],
    linkopts = ["-fsanitize=fuzzer"],
    tags = ["manual"],
    deps = deps,
) for name, (corpus, deps) in FUZZ_HARNESSES.items()]

# The two headers that say what /dev/gpio answers, for the library's test
# that holds its own copy of the layout to them (userland/gpio).
filegroup(
    name = "gpio_abi_headers",
    srcs = [
        "src/core/vf2_header.h",
        "src/kernel/gpiodev.h",
    ],
    visibility = ["//userland/gpio:__pkg__"],
)
