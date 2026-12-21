package main

import (
	"fmt"
	"os"
	"strings"
	"syscall"
)

// The kernel's files (minikern, as on Linux).
const (
	statePath  = "/sys/power/state"
	diskPath   = "/sys/power/disk"
	reportPath = "/proc/hibernate"
)

// modes are the words /sys/power/disk takes: what follows the image.
var modes = map[string]bool{"shutdown": true, "reboot": true, "test": true}

// hibernator puts the machine into its image and reports what came of it.
type hibernator struct {
	p power
}

// newHibernator returns a hibernator over the given kernel calls.
func newHibernator(p power) *hibernator {
	return &hibernator{p: p}
}

// Do syncs, sets the mode when one is given (empty keeps the kernel's), and
// asks for the hibernation. It returns once the machine runs again — from
// the image, or at once in test mode — or when the kernel refused, and then
// gives /proc/hibernate's state and result.
func (h *hibernator) Do(mode string) (string, error) {
	if !h.p.IsRoot() {
		return "", errNotRoot
	}
	if mode != "" && !modes[mode] {
		return "", errUnknownMode
	}
	h.p.Sync()
	if mode != "" {
		if err := h.p.WriteFile(diskPath, mode); err != nil {
			return "", fmt.Errorf("setting the mode: %w", err)
		}
	}
	err := h.p.WriteFile(statePath, "disk")
	report, _ := h.p.ReadFile(reportPath)
	return outcome(report), err
}

// outcome picks the state and result lines out of /proc/hibernate's text.
func outcome(report string) string {
	var kept []string
	for _, line := range strings.Split(report, "\n") {
		if strings.HasPrefix(line, "state: ") || strings.HasPrefix(line, "result: ") {
			kept = append(kept, line)
		}
	}
	return strings.Join(kept, ", ")
}

// linuxPower is the real thing.
type linuxPower struct{}

// Sync asks the kernel to write every filesystem's dirty blocks.
func (linuxPower) Sync() { syscall.Sync() }

// WriteFile writes text to an existing kernel file in one write.
func (linuxPower) WriteFile(path, text string) error {
	f, err := os.OpenFile(path, os.O_WRONLY, 0) // #nosec G304 -- one of the fixed kernel paths above
	if err != nil {
		return err
	}
	_, err = f.WriteString(text)
	if cerr := f.Close(); err == nil {
		err = cerr
	}
	return err
}

// ReadFile reads a kernel file whole.
func (linuxPower) ReadFile(path string) (string, error) {
	b, err := os.ReadFile(path) // #nosec G304 -- a fixed kernel path
	return string(b), err
}

// IsRoot says whether the effective user is root.
func (linuxPower) IsRoot() bool { return os.Geteuid() == 0 }
