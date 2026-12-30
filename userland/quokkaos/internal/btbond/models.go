// Package btbond is a paired Bluetooth device's keys as they are kept on
// disk, so the device connects again without pairing again: text of
// `name=hex` lines, written and read here. Pure.
//
// The file holds a secret (the long-term key): whoever keeps it gives it
// to root alone. A file read back is treated as any file: a line that is
// not one of ours, a value of the wrong length or a missing key makes the
// whole file no bond.
package btbond

// MaxFile bounds a bond file: ours are under 200 bytes.
const MaxFile = 1024
