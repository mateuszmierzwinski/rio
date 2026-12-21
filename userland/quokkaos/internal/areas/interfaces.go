// Package areas is areactl's core (plan X1.4, docs/kernel/shared-areas.md
// §4): the system's and the installed packages' named-area entries, from
// /etc/rio/areas.d, made into the kernel's policy lines with each member's
// hash taken from the program as installed. It knows nothing of files or
// devices: both are behind the ports below (CLAUDE.md Rule 1.2).
package areas

// Configs gives every entry line of the configuration, in order.
type Configs interface {
	Lines() ([]ConfLine, error)
}

// Hasher measures a program: the SHA-256 of the file at an absolute path.
type Hasher interface {
	Hash(path string) ([32]byte, error)
}

// Policy takes one kernel policy line (no new line), or refuses it.
type Policy interface {
	Write(line string) error
}

// Loader loads every entry and says what became of each.
type Loader interface {
	Load() (Report, error)
}
