// Single-precision math that does not raise the binary's glibc floor.
//
// glibc 2.43 introduced NEW SYMBOL VERSIONS for several single-precision libm
// entry points — `sqrtf`, `atan2f`, `log10f` among them. A binary built on that
// glibc which calls them records `libm.so.6(GLIBC_2.43)` as a dependency, and an
// RPM carrying that requirement cannot be installed on any older distribution:
//
//     nothing provides libm.so.6(GLIBC_2.43)(64bit) needed by audiologic-…
//
// which reads as a broken package rather than what it is — a build host newer
// than the target. The DOUBLE-precision entry points are still versioned at
// GLIBC_2.2.5, so routing through them keeps a released artifact installable
// everywhere while computing the same values. Declaring `Requires: glibc >= 2.43`
// would not help: it renames the failure on a machine whose repositories have no
// such glibc.
//
// Cost is one conversion each way and, for `atan2`, a few nanoseconds — at the
// rate these are called (per bin per frame at most, ~96k/s) that is far below
// measurable. `sqrt` needs no wrapper: with `-fno-math-errno` the compiler emits
// the hardware instruction instead of calling libm at all, which is both faster
// and dependency-free, so the DSP targets set that flag.
//
// These are NOT inline, and that is the whole point. Compiled into a header, the
// call sites built with -ffast-math had `(float)log10((double)x)` narrowed
// straight back to `log10f` by GCC's unsafe-math optimisations — the wrapper
// looked correct in the source and the forbidden symbol was still in the binary.
// Defining them in one translation unit compiled WITHOUT -ffast-math makes the
// property hold no matter what flags the caller uses.
//
// Check after any toolchain change — this is invisible until an install fails on
// another machine:
//
//     objdump -T bazel-bin/…/audiologicd | grep -oE 'GLIBC_[0-9.]+' | sort -uV | tail -1
#ifndef SRC_C_AUDIOLOGIC_SRC_CORE_DSP_PORTABLE_MATH_H_
#define SRC_C_AUDIOLOGIC_SRC_CORE_DSP_PORTABLE_MATH_H_

#include "third_party/c/audiologic/core/dsp/types.h"

namespace audiologic {

// Atan2 is std::atan2 for floats, computed in double so the binary does not
// depend on `atan2f@GLIBC_2.43`.
f32 Atan2(f32 y, f32 x);

// Log10 is std::log10 for floats, computed in double for the same reason.
f32 Log10(f32 v);

// Db converts a linear amplitude ratio to decibels — where most of these log10
// calls came from, named so the 20× is not repeated at every call site.
f32 Db(f32 ratio);

}  // namespace audiologic

#endif  // SRC_C_AUDIOLOGIC_SRC_CORE_DSP_PORTABLE_MATH_H_
