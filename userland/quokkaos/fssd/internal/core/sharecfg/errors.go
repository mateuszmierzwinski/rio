package sharecfg

import "errors"

// The share configuration's refusals; the panel shows them as they are.
var (
	ErrInvalidName     = errors.New("a share name is 1-63 characters: a letter or digit, then letters, digits, '_', '.' or '-'")
	ErrInvalidPath     = errors.New("the directory is not a valid path on the drive")
	ErrNoDrive         = errors.New("choose a drive")
	ErrDriveNotMounted = errors.New("the drive is not mounted")
	ErrNoDirectory     = errors.New("no such directory on the drive")
	ErrUnknownProtocol = errors.New("unknown protocol")
	ErrUnknownUser     = errors.New("a grant names a user that does not exist")
	ErrInvalidAccess   = errors.New("a grant is read or write")
	ErrExists          = errors.New("a share with that name already exists")
	ErrNotFound        = errors.New("no such share")
	ErrBootNeedsTFTP   = errors.New("the boot share must be offered over TFTP")
	ErrOverlap         = errors.New("the directory overlaps another share on the same drive (one is inside the other)")
)
