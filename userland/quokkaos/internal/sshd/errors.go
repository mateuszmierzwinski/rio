package sshd

import "errors"

// ErrUnknownKey is a login with a key the authorized_keys file does not hold.
var ErrUnknownKey = errors.New("sshd: public key not authorized")

// ErrNoKeys is an authorized_keys file with no usable key: refusing to start
// beats a server nobody can log in to.
var ErrNoKeys = errors.New("sshd: authorized_keys holds no key")
