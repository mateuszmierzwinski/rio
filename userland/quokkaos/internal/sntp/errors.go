package sntp

import "errors"

// Why a reply is not believed.
var (
	ErrShort       = errors.New("sntp: reply shorter than a packet")
	ErrNotServer   = errors.New("sntp: reply is not from a server")
	ErrUnsynced    = errors.New("sntp: server is not synchronised")
	ErrKissOfDeath = errors.New("sntp: server asked to be left alone")
	ErrNotOurs     = errors.New("sntp: reply does not answer our request")
	ErrImplausible = errors.New("sntp: reply's time is not plausible")
)
