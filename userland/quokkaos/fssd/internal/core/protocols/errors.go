package protocols

import "errors"

// The settings' refusals; the panel shows them as they are.
var (
	ErrUnknownProtocol = errors.New("unknown protocol")
	ErrInvalidPort     = errors.New("a port is a number from 1 to 65535")
	ErrPortTaken       = errors.New("the port is used by another protocol or the panel")
	ErrInvalidPassive  = errors.New("the passive range is two ports from 1024 to 65535, at most 1000 apart, that no other protocol uses")
	ErrInvalidHost     = errors.New("the public host is an IPv4 address or a host name")
	ErrInvalidRegion   = errors.New("the region is 1-32 lowercase letters, digits or '-'")
)
