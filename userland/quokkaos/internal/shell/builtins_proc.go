package shell

import (
	"fmt"
	"io"
	"os"
	"path/filepath"
	"sort"
	"strconv"
	"strings"
)

// procByPID and procByName are minikern's process directories (one value per file).
const (
	procByPID  = "/proc/ps/by-pid"
	procByName = "/proc/ps/by-name"
)

// psCmd lists the running processes.
type psCmd struct{}

func (psCmd) Help() string { return "ps                  list processes (pid, parent, name)" }
func (psCmd) Run(s *Shell, _ []string, out, errOut io.Writer) int {
	pids, err := listPIDs()
	if err != nil {
		return s.fail(errOut, "ps", err)
	}
	_, _ = fmt.Fprintln(out, "  PID  PPID NAME")
	for _, pid := range pids {
		dir := filepath.Join(procByPID, strconv.Itoa(pid))
		_, _ = fmt.Fprintf(out, "%5d %5s %s\n", pid, readValue(filepath.Join(dir, "ppid")), readValue(filepath.Join(dir, "name")))
	}
	return 0
}

// listPIDs are the live process ids, ascending.
func listPIDs() ([]int, error) {
	entries, err := os.ReadDir(procByPID)
	if err != nil {
		return nil, err
	}
	var pids []int
	for _, e := range entries {
		if pid, err := strconv.Atoi(e.Name()); err == nil {
			pids = append(pids, pid)
		}
	}
	sort.Ints(pids)
	return pids, nil
}

// readValue is a one-value /proc file's content, "?" when unreadable.
func readValue(path string) string {
	data, err := os.ReadFile(path) // #nosec G304 -- a fixed /proc path
	if err != nil {
		return "?"
	}
	return strings.TrimSpace(string(data))
}

// pidsOf is one pid, or every pid running under a program name.
func pidsOf(target string) ([]int, error) {
	if pid, err := strconv.Atoi(target); err == nil {
		return []int{pid}, nil
	}
	entries, err := os.ReadDir(filepath.Join(procByName, filepath.Base(target)))
	if err != nil || len(entries) == 0 {
		return nil, fmt.Errorf("no such process")
	}
	var pids []int
	for _, e := range entries {
		if pid, err := strconv.Atoi(e.Name()); err == nil {
			pids = append(pids, pid)
		}
	}
	return pids, nil
}

// firstErr keeps the first error of two.
func firstErr(a, b error) error {
	if a != nil {
		return a
	}
	return b
}
