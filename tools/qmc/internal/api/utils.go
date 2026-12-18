package api

import (
	"mattmierzwinski.com/rio/tools/qmc/internal/metrics"
	"mattmierzwinski.com/rio/tools/qmc/internal/proto"
)

// The transforms between the core's shapes and the wire's. They are pure
// and transport-agnostic: output.go delivers, this file only converts.

// wireSnapshot is a core snapshot as the document the console reads.
func wireSnapshot(snap metrics.Snapshot) proto.Snapshot {
	out := proto.Snapshot{
		Board:         snap.Board,
		UptimeNS:      snap.UptimeNS,
		Metrics:       make([]proto.Metric, 0, len(snap.Readings)),
		Processes:     wireProcesses(snap.Processes),
		ProcessesNote: snap.ProcessesNote,
	}
	for _, r := range snap.Readings {
		out.Metrics = append(out.Metrics, wireMetric(r))
	}
	return out
}

// wireMetric is one reading on the wire.
//
// An unavailable reading is sent with a zero value *and* Available false.
// The zero is not a measurement and the flag is what says so — a console
// that reads the number without the flag is the bug this whole design
// exists to prevent, which is why the note travels with it.
func wireMetric(r metrics.Reading) proto.Metric {
	return proto.Metric{
		Key:       r.Key,
		Label:     r.Label,
		Unit:      r.Unit,
		Scope:     r.Scope,
		Source:    r.Source,
		Available: r.Available,
		Value:     r.Value,
		Note:      r.Note,
	}
}

// wireProcesses is the process table on the wire. No table stays nil, so
// the field is omitted rather than sent as an empty board.
func wireProcesses(list []metrics.Process) []proto.Process {
	if list == nil {
		return nil
	}
	out := make([]proto.Process, 0, len(list))
	for _, p := range list {
		out = append(out, proto.Process{
			PID: p.PID, PPID: p.PPID, Name: p.Name, State: p.State,
			MemoryBytes: p.MemoryBytes, AliveSec: p.AliveSec, FDs: p.FDs,
		})
	}
	return out
}
