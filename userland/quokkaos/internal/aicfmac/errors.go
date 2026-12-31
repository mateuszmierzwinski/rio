package aicfmac

import "errors"

// Sentinel errors of speaking to an AIC8800 whose firmware runs.
var (
	// ErrShortAnswer is a confirmation with fewer bytes than its message has.
	ErrShortAnswer = errors.New("aicfmac: the firmware's answer is too short")
	// ErrRefused is a request the firmware answered with a status that is not success.
	ErrRefused = errors.New("aicfmac: the firmware refused")
	// ErrNotAResult is a scan result too short to hold a beacon.
	ErrNotAResult = errors.New("aicfmac: not a scan result")
)
