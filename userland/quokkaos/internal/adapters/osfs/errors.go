package osfs

import "errors"

// errNotEmptiable is a directory EmptyDir refuses: the root, an empty path or
// a relative one — a mistake there would empty the wrong tree.
var errNotEmptiable = errors.New("osfs: refusing to empty a directory that is not an absolute, non-root path")
