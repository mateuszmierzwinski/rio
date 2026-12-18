load("@rules_cc//cc:defs.bzl", "cc_binary", "cc_test")

# tests/cxx (plan B3a.2): the C++ runtime's needs, as one program and a
# dlopen'd library. Linked dynamically against libstdc++ and libgcc_s, as Mesa
# will be (one C++ runtime per process, B3a). For the board:
#   bazel build --platforms=//platforms:riscv64_linux_musl //tests/cxx:all

CXX_COPTS = ["-Wall", "-Wextra", "-Werror", "-fPIC"]

cc_binary(
    name = "libplugin.so",
    srcs = ["plugin.cc"],
    copts = CXX_COPTS,
    linkshared = True,
)

cc_binary(
    name = "cxx_test",
    srcs = ["cxx_test.cc"],
    copts = CXX_COPTS,
    data = [":libplugin.so"],
    linkopts = ["-pthread", "-ldl", "-rdynamic"],
)

# The same program as a host test (glibc, x86-64): the checks must hold on any
# correct C++ runtime before they are asked of minikern.
cc_test(
    name = "cxx_host_test",
    size = "small",
    srcs = ["cxx_test.cc"],
    args = ["$(rootpath :libplugin.so)"],
    copts = CXX_COPTS,
    data = [":libplugin.so"],
    linkopts = ["-pthread", "-ldl", "-rdynamic"],
)
