package drives

import "errors"

// The drives' refusals; the panel shows them as they are.
var (
	ErrNotFound    = errors.New("no such drive")
	ErrMounted     = errors.New("the drive is already mounted")
	ErrNotMounted  = errors.New("the drive is not mounted")
	ErrSystemDrive = errors.New("the system drive cannot be unmounted")
	ErrUnsupported = errors.New("the drive's filesystem is not supported")
	ErrBusy        = errors.New("the drive is in use: close the files open on it and try again")
	ErrPermission  = errors.New("fssd is not allowed to mount drives (it must run as root)")
	ErrHostMode    = errors.New("mounting is not available on a development host")
	ErrMountFailed = errors.New("the drive could not be mounted")
	ErrUnmount     = errors.New("the drive could not be unmounted")
	ErrList        = errors.New("cannot read the system's volume list")
)
