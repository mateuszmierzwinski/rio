package uploads

import "errors"

// The uploads' refusals; the panel shows them as they are.
var (
	ErrNotFound   = errors.New("no such upload")
	ErrBadSize    = errors.New("the upload size is invalid")
	ErrNoSpace    = errors.New("the upload is larger than the space left on the drive")
	ErrTooMany    = errors.New("too many uploads in progress; finish or cancel one first")
	ErrBadRange   = errors.New("the chunk's range is invalid: chunks start at a multiple of the chunk size and are one chunk long (the last may be shorter)")
	ErrShortChunk = errors.New("the chunk's body does not match its range")
	ErrIncomplete = errors.New("not every chunk has arrived yet")
	ErrBadPath    = errors.New("the upload's path is not a file name in an existing directory")
	ErrRandom     = errors.New("cannot generate an upload id")
	ErrJournal    = errors.New("cannot record the upload")
)
