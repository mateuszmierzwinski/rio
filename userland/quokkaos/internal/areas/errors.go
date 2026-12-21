package areas

import "errors"

var (
	// ErrMember is a member that is neither rw= nor ro= an absolute path.
	ErrMember = errors.New("areas: a member must be rw= or ro= an absolute path")
	// ErrEntry is a line that is not "area <name> size=<n> <members>" or "drop <name>".
	ErrEntry = errors.New("areas: not an area or drop entry")
)
