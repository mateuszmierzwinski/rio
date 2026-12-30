package rtlbt

import "errors"

// Sentinel errors of reading a patch file.
var (
	// ErrNotAPatchFile is a file without the maker's signature at both ends, or cut short.
	ErrNotAPatchFile = errors.New("rtlbt: not a Realtek patch file")
	// ErrWrongProject is a patch file made for another chip.
	ErrWrongProject = errors.New("rtlbt: the patch file is for another chip")
	// ErrNoPatch is a file with no patch for this ROM version.
	ErrNoPatch = errors.New("rtlbt: the file has no patch for this ROM version")
)
