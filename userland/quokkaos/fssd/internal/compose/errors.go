package compose

import (
	"errors"
	"fmt"
)

// ErrBuild is a stack that could not be assembled; the wrapped cause names
// the part (never a secret).
var ErrBuild = errors.New("compose: cannot build fssd")

// buildError wraps the cause of a failed assembly step in ErrBuild, so a
// caller can tell a build failure from any other while errors.Is still
// finds the cause.
func buildError(cause error) error {
	return fmt.Errorf("%w: %w", ErrBuild, cause)
}
