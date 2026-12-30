// Package rtlbt readies a Realtek Bluetooth controller: its radio hears
// nothing until the maker's patch is loaded into it after every power-up.
//
// Written from facts only (Matt, 2026-12-30: Linux's GPL-only driver may be
// read for the protocol, no code copied). The facts:
//
//   - A controller in its ROM state says so by its version: maker 0x005d
//     and an LMP subversion that is the chip's name (0x8761).
//   - Vendor command 0xfc6d returns the ROM's version, one byte.
//   - The patch file begins "Realtech", then the patch's version (32 bits)
//     and how many patches it holds (16 bits); then, for all of them, their
//     chip numbers (16 bits each), their lengths (16 bits each) and where
//     each begins in the file (32 bits each). The patch for a chip is the
//     one numbered ROM version + 1. All numbers low byte first.
//   - The file ends with the bytes 51 04 fd 77; before them, read backwards,
//     are instructions of a kind byte, a length byte and data. Kind 0 with
//     length 1 names the project the file is for (14 is the 8761B).
//   - What is sent is the patch with its last four bytes replaced by the
//     file's version, and after it the configuration file if there is one.
//   - It goes by vendor command 0xfc20 in pieces of at most 252 bytes, each
//     led by a counter: 0, 1, ... 0x7f, then 1 again; the last piece has the
//     counter's top bit set.
//
// Pure: the firmware is bytes handed in, and the pieces are handed back.
// The files are Realtek's (linux-firmware, rtl_bt/), fetched to the board
// and never part of this repository.
package rtlbt

import "mattmierzwinski.com/rio/userland/quokkaos/internal/hci"

// The maker's commands.
const (
	OpROMVersion hci.Opcode = 0xfc6d
	OpDownload   hci.Opcode = 0xfc20
)

// FragmentBytes is the most of the patch one download command carries.
const FragmentBytes = 252

// Manufacturer is Realtek's company number, as a controller reports it.
const Manufacturer uint16 = 0x005d

// Chip is one controller this package knows how to ready.
type Chip struct {
	Name          string
	LMPSubversion uint16 // what its ROM reports
	HCIRevision   uint16
	Project       byte   // what its patch file says it is for
	PatchFile     string // under the firmware directory
	ConfigFile    string // may be absent
}

// Patch is what is to be sent to one controller.
type Patch struct {
	Version uint32
	Body    []byte
}
