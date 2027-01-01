package ipp

import "errors"

// What a message that is not IPP, or is more than this package will hold, is refused with.
var (
	ErrTruncated   = errors.New("ipp: the message ends before it is whole")
	ErrTooLarge    = errors.New("ipp: the message's attributes are larger than is taken")
	ErrNoGroup     = errors.New("ipp: an attribute before any group")
	ErrBadTag      = errors.New("ipp: a tag that is none of IPP's")
	ErrNoName      = errors.New("ipp: a further value with no attribute before it")
	ErrNotFound    = errors.New("ipp: no such attribute")
	ErrWrongLength = errors.New("ipp: a value of the wrong length for its kind")
)
