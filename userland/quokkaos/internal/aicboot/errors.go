package aicboot

import "errors"

// Sentinel errors of readying an AIC8800 that waits for its firmware.
var (
	// ErrNotAPatchTable is a patch table file without the maker's tag, or cut short.
	ErrNotAPatchTable = errors.New("aicboot: not an AIC patch table file")
	// ErrBlockTooLong is more data than one block write carries.
	ErrBlockTooLong = errors.New("aicboot: more than a block of data")
	// ErrNoRomFix is a chip that needs the ROM's mending words and a file of them that is missing or misshapen.
	ErrNoRomFix = errors.New("aicboot: this chip needs rom_fix_u03_20.bin, which the firmware's fetch script makes")
	// ErrNoAnswer is a request the chip did not confirm in time.
	ErrNoAnswer = errors.New("aicboot: the chip did not answer")
	// ErrEmptyFile is a firmware file with nothing in it.
	ErrEmptyFile = errors.New("aicboot: an empty firmware file")
)
