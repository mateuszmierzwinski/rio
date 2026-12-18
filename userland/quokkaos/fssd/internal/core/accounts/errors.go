package accounts

import "errors"

// The accounts' refusals. The panel maps each to a status and shows the
// message as it is: none carries a secret.
var (
	ErrSetupDone     = errors.New("setup has already been completed")
	ErrInvalidName   = errors.New("a user name is 1-32 characters: a lowercase letter, then lowercase letters, digits, '_', '.' or '-'")
	ErrWeakPassword  = errors.New("a password is 8 to 72 bytes long")
	ErrExists        = errors.New("a user with that name already exists")
	ErrNotFound      = errors.New("no such user")
	ErrWrongPassword = errors.New("the current password is wrong")
	ErrLastAdmin     = errors.New("the last administrator cannot be removed or demoted")
	ErrRandom        = errors.New("cannot generate a random key")
)
