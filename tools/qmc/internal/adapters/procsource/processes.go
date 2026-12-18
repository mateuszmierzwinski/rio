package procsource

import (
	"sort"

	"mattmierzwinski.com/rio/tools/qmc/internal/metrics"
)

// Processes reads the board's process table from minikern's
// /proc/ps/by-pid tree: one directory per pid holding pid, ppid, name,
// state, memory_bytes, time_alive and fds_opened, one value per file.
func Processes(tree Tree, dir string) metrics.ProcessLister {
	return &processSource{tree: tree, dir: dir}
}

// Name is the directory this source lists.
func (s *processSource) Name() string { return s.dir }

// Processes is the table, sorted by pid.
//
// A directory that cannot be listed is the reason there is no table. A
// process whose files cannot be read is left out rather than failing the
// table: it exited between the listing and the read, which on a running
// board is ordinary. Entries that are not pids are skipped.
func (s *processSource) Processes() ([]metrics.Process, error) {
	names, err := s.tree.ReadDir(s.dir)
	if err != nil {
		return nil, err
	}
	out := make([]metrics.Process, 0, min(len(names), maxProcesses))
	for _, pid := range names {
		if len(out) == maxProcesses {
			break
		}
		if _, err := count(pid); err != nil {
			continue
		}
		if p, err := s.readProcess(pid); err == nil {
			out = append(out, p)
		}
	}
	sort.Slice(out, func(i, j int) bool { return out[i].PID < out[j].PID })
	return out, nil
}

// readProcess is one pid's row, or the first file that could not be read.
func (s *processSource) readProcess(pid string) (metrics.Process, error) {
	at := s.dir + "/" + pid + "/"
	name, err := s.line(at + fileName)
	if err != nil {
		return metrics.Process{}, err
	}
	state, err := s.line(at + fileState)
	if err != nil {
		return metrics.Process{}, err
	}
	n, err := s.counts(at, filePID, filePPID, fileMemory, fileAlive, fileFDs)
	if err != nil {
		return metrics.Process{}, err
	}
	return metrics.Process{
		PID: n[0], PPID: n[1], Name: processName(name), State: state,
		MemoryBytes: n[2], AliveSec: n[3], FDs: n[4],
	}, nil
}

// line is a file's first line, trimmed.
func (s *processSource) line(path string) (string, error) {
	data, err := s.tree.ReadFile(path)
	if err != nil {
		return "", err
	}
	return firstLine(string(data)), nil
}

// counts is several files of one directory, each read as a whole number,
// in the order named.
func (s *processSource) counts(at string, files ...string) ([]uint64, error) {
	out := make([]uint64, 0, len(files))
	for _, f := range files {
		text, err := s.line(at + f)
		if err != nil {
			return nil, err
		}
		v, err := count(text)
		if err != nil {
			return nil, err
		}
		out = append(out, v)
	}
	return out, nil
}
