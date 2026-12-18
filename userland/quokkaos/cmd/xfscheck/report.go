package main

import (
	"bytes"
	"encoding/binary"
	"fmt"
	"io"
)

// reportBytes is the size of minikern's struct xfscheck_report
// (src/kernel/fdobjects.c): rc, fixes, 21 counts, 104 bytes of reason.
const reportBytes = 288

// countNames are the report's counts, in the kernel's order (struct
// xfs_repair_report, src/core/xfs/xfs.h).
var countNames = [...]string{
	"header_faults", "groups_damaged", "groups_rebuilt", "chunks_found",
	"records_salvaged", "inodes_unfound", "chunks", "inodes_checked",
	"inodes_bad", "free_inodes_reset", "extents_freed", "blocks_freed",
	"files_recovered", "blocks_recovered", "dirs_salvaged", "entries_salvaged",
	"entries_removed", "orphans_linked", "nlinks_fixed", "dotdot_fixed",
	"arena_needed",
}

// errnoUClean is EUCLEAN on linux/riscv64: the check found something.
const errnoUClean = 117

// report is what the kernel's check found.
type report struct {
	RC      int64
	Fixes   uint64
	Counts  [len(countNames)]uint64
	Refused string
}

// decodeReport reads the kernel's little-endian layout.
func decodeReport(raw [reportBytes]byte) report {
	var r report
	r.RC = int64(binary.LittleEndian.Uint64(raw[0:8])) // #nosec G115 -- the kernel writes a signed rc as two's complement; this reinterprets, it does not narrow
	r.Fixes = binary.LittleEndian.Uint64(raw[8:16])
	for i := range r.Counts {
		r.Counts[i] = binary.LittleEndian.Uint64(raw[16+8*i:])
	}
	reason := raw[16+8*len(countNames):]
	if n := bytes.IndexByte(reason, 0); n >= 0 {
		reason = reason[:n]
	}
	r.Refused = string(reason)
	return r
}

// verdict is one line saying what the check (or the repair) concluded.
func (r report) verdict(repair bool) string {
	switch {
	case r.RC == 0 && r.Fixes == 0:
		return "clean: nothing to repair"
	case r.RC == 0 && repair:
		return fmt.Sprintf("REPAIRED: %d thing(s), the volume in use throughout", r.Fixes)
	case r.RC == -errnoUClean:
		return fmt.Sprintf("DAMAGED: %d thing(s) to repair (minikern.xfs_repair=1 at boot repairs them)", r.Fixes)
	default:
		return fmt.Sprintf("the check did not finish (rc %d): %s", r.RC, r.Refused)
	}
}

// print writes the verdict, then every count that is not zero. Write errors
// are not reported: w is the program's stdout, and the exit status carries
// the verdict whether or not the text arrived.
func (r report) print(w io.Writer, path string, repair bool) {
	_, _ = fmt.Fprintf(w, "xfscheck: %s: %s\n", path, r.verdict(repair))
	for i, name := range countNames {
		if r.Counts[i] != 0 {
			_, _ = fmt.Fprintf(w, "  %-18s %d\n", name, r.Counts[i])
		}
	}
}
