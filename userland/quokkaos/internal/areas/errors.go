package areas

import "errors"

var (
	// ErrMember is a member whose role (rw=, ro=, owner=, send=) is not
	// followed by an absolute path.
	ErrMember = errors.New("areas: a member must be rw=, ro=, owner= or send= an absolute path")
	// ErrEntry is a line that is not "area <name> size=<n> <members>",
	// "port <name> <members>" or "drop <name>".
	ErrEntry = errors.New("areas: not an area, port or drop entry")
)
