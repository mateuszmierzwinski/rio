// Package rclinks edits runlevel membership on disk — the symlinks
// /etc/runlevels/<level>/<name> → /etc/init.d/<name> and the mask markers
// /etc/runlevels/masked/<name> — for rc-update and rc. It works with init
// not running, which is what makes it usable from a rescue shell. Every
// name and level is checked first, so none can step out of its directory.
package rclinks

import (
	"errors"
	"fmt"
	"os"
	"path"
	"sort"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/runlevel"
)

// Errors the edits report.
var (
	ErrBadName    = errors.New("not a valid service or runlevel name")
	ErrNoService  = errors.New("no such service")
	ErrNotEnabled = errors.New("not in that runlevel")
)

// Links edits the runlevels under a root.
type Links struct{ Root runlevel.Root }

// Add puts a service in a runlevel. A service that does not exist is
// refused rather than given the broken link init would log at every boot.
func (l Links) Add(name, level string) error {
	if err := checkNames(name, level); err != nil {
		return err
	}
	target := l.Root.ServicePath(name)
	if _, err := os.Stat(target); err != nil {
		return fmt.Errorf("%s: %w", name, ErrNoService)
	}
	if err := os.MkdirAll(path.Join(l.Root.Runlevels, level), 0o755); err != nil { // #nosec G301 -- runlevels are world-readable, as /etc is
		return err
	}
	link := l.Root.LevelPath(level, name)
	if err := os.Remove(link); err != nil && !os.IsNotExist(err) {
		return err
	}
	return os.Symlink(target, link)
}

// Del takes a service out of a runlevel.
func (l Links) Del(name, level string) error {
	if err := checkNames(name, level); err != nil {
		return err
	}
	if err := os.Remove(l.Root.LevelPath(level, name)); err != nil {
		if os.IsNotExist(err) {
			return fmt.Errorf("%s: %w %s", name, ErrNotEnabled, level)
		}
		return err
	}
	return nil
}

// Mask forbids a service entirely, even as a dependency.
func (l Links) Mask(name string) error {
	if err := checkNames(name, "masked"); err != nil {
		return err
	}
	if err := os.MkdirAll(path.Join(l.Root.Runlevels, "masked"), 0o755); err != nil { // #nosec G301 -- as Add
		return err
	}
	f, err := os.OpenFile(l.Root.MaskPath(name), os.O_CREATE|os.O_WRONLY, 0o644) // #nosec G302 G304 -- a marker, checked name
	if err != nil {
		return err
	}
	return f.Close()
}

// Unmask allows a masked service again.
func (l Links) Unmask(name string) error {
	if err := checkNames(name, "masked"); err != nil {
		return err
	}
	if err := os.Remove(l.Root.MaskPath(name)); err != nil && !os.IsNotExist(err) {
		return err
	}
	return nil
}

// Show is each service's runlevels, for rc-update show.
func (l Links) Show(files runlevel.Files) map[string][]string {
	out := map[string][]string{}
	for _, level := range runlevel.Order {
		names, _ := runlevel.Enabled(files, l.Root, level)
		for _, n := range names {
			out[n] = append(out[n], level)
		}
	}
	for _, levels := range out {
		sort.Strings(levels)
	}
	return out
}

// checkNames refuses a name or level that is not a plain name.
func checkNames(name, level string) error {
	if !runlevel.ValidName(name) || !runlevel.ValidName(level) {
		return fmt.Errorf("%q in %q: %w", name, level, ErrBadName)
	}
	return nil
}
