package runlevel

import "fmt"

// BrokenLinkError is a symlink whose target is not there.
//
// It names the link and what it pointed at, because the target is what
// identifies the package that went away.
type BrokenLinkError struct {
	Path   string
	Target string
}

func (e *BrokenLinkError) Error() string {
	return fmt.Sprintf("%s is a broken symlink to %s; skipping it", e.Path, e.Target)
}
