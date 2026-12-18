# gazelle:prefix mattmierzwinski.com/rio/tools/qmc

# QMC — the Quokka Management Console: a text-mode console for a StarFive
# VisionFive 2 running minikern, and `qmcd`, the daemon on the board that
# answers it.
#
# **Neither is part of the kernel and neither is ever shipped as one.** They
# are ordinary Go programs — qmcd a static linux/riscv64 binary the kernel
# loads like any other, qmc a program for this workstation — and they are
# kept here, under src/go, rather than anywhere near
# kernel, so that nothing can mistake them for
# kernel source. The project is self-contained but for the shared termkit
# widgets, so it can be split into its own repository later.
#
# BUILD files here are hand-maintained; gazelle is never run (ORG.md §3).
package(default_visibility = ["//tools/qmc:__subpackages__"])

exports_files(["go.mod"])
