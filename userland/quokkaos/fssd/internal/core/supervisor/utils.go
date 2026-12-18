package supervisor

import (
	"errors"
	"syscall"
)

// The sentences a failed server is reported with.
const (
	textPortInUse  = "the port is already in use"
	textPermission = "permission denied: ports below 1024 need fssd to run as root"
	textNoAddress  = "the address is not available on this machine"
	textFailed     = "the server could not start"
	textStopped    = "the server stopped unexpectedly"
)

// Sanitize is the panel's sentence for a server error: the error is
// classified, never shown, so no path or system detail reaches the page.
func Sanitize(err error) string {
	switch {
	case errors.Is(err, syscall.EADDRINUSE):
		return textPortInUse
	case errors.Is(err, syscall.EACCES), errors.Is(err, syscall.EPERM):
		return textPermission
	case errors.Is(err, syscall.EADDRNOTAVAIL):
		return textNoAddress
	default:
		return textFailed
	}
}
