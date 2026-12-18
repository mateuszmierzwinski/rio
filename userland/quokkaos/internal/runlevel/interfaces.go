// Package runlevel is where a service's name, its instance and its place in
// a runlevel are decided.
//
// Everything here goes through the Files port, which is the adapter seam:
// the real one is the filesystem, and a fake one in the tests makes every
// rule — instance resolution, conf.d pairing, masking, a broken symlink —
// testable on a host. That matters more here than elsewhere, because the
// symlink syscalls this design rests on are **not implemented by the kernel
// yet** (see docs/syscall-gaps.md), so the adapter is the one place that has
// to change when they arrive.
package runlevel

// Files is the filesystem as this package needs it.
//
// Narrow on purpose: four operations, each of which the kernel either has or
// is recorded as lacking. A wider port would hide which parts of this design
// are blocked.
type Files interface {
	// List is the names in a directory, without "." or "..".
	List(dir string) ([]string, error)
	// ReadLink is a symlink's target, or an error if it is not a symlink.
	ReadLink(path string) (string, error)
	// Exists says whether a path resolves, following symlinks — which is
	// how a broken symlink is told from an absent one.
	Exists(path string) bool
	// ReadFile is a file's contents.
	ReadFile(path string) ([]byte, error)
}
