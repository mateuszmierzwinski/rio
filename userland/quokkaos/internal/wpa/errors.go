package wpa

import "errors"

// Sentinel errors of the key handshake.
var (
	// ErrNotAKeyFrame is a frame that is no EAPOL-Key frame of an RSN network, or is cut short.
	ErrNotAKeyFrame = errors.New("wpa: not an EAPOL key frame")
	// ErrBadMIC is a frame whose integrity code is wrong: another's, or the password is.
	ErrBadMIC = errors.New("wpa: the frame's integrity code is wrong")
	// ErrReplayed is a frame whose counter is not above the last one's.
	ErrReplayed = errors.New("wpa: a frame that came before")
	// ErrUnwrap is key data that does not unwrap: the wrong key, or damaged.
	ErrUnwrap = errors.New("wpa: the key data does not unwrap")
	// ErrNoGroupKey is unwrapped key data with no group key in it.
	ErrNoGroupKey = errors.New("wpa: no group key in the key data")
	// ErrUnexpected is a frame the handshake has no use for where it stands.
	ErrUnexpected = errors.New("wpa: a frame the handshake does not expect")
	// ErrNotThisKind is a handshake that wants a cipher or key agreement this package does not do.
	ErrNotThisKind = errors.New("wpa: only WPA2 with a pre-shared key and CCMP is done here")
	// ErrPassphrase is a passphrase that is not 8 to 63 characters.
	ErrPassphrase = errors.New("wpa: a passphrase is 8 to 63 characters")
)
