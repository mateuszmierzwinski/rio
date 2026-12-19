# A9.2, 2026-12-19: Khronos' Vulkan conformance tests on the Linux oracle, one process, 50 minutes:
#   api.smoke.* (8), api.info.* (10490), compute.pipeline.basic.* (81; called compute.basic.* when the plan was written),
#   memory.* (6364). Of 16943: 12299 Pass, 4644 NotSupported (a feature this driver does not offer), no failure, no
#   crash, no GPU reset. This is a subset and no claim of conformance.
# results.txt.xz is "<status> <case>", sorted by case: the bar for minikern (D5). Built by tools/linux/build_cts.sh,
# run by tools/linux/run_cts.sh.
