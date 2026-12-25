package stats

import "errors"

// ErrNotSystemInfo is a picture that does not start as the kernel's
// system-information area does, or is of a version this code does not know.
var ErrNotSystemInfo = errors.New("stats: not a system-information area of a known version")

// ErrSystemInfoCut is a picture whose tables reach past its end, or whose
// records are shorter than the fields read from them.
var ErrSystemInfoCut = errors.New("stats: the system-information area's tables do not fit it")
