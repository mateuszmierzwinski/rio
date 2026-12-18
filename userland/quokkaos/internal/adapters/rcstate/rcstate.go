// Package rcstate keeps service states and stored values in a directory,
// OpenRC's layout: <dir>/<state>/<name> marks a state, and
// <dir>/options/<name>/<key> holds a value. It implements
// openrc.StateStore. Names are checked by the caller (openrc.ValidName)
// and again here, so no path can step out of the directory.
package rcstate

import (
	"errors"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/openrc"
)

// errBadName is a name that is not a plain service or key name.
var errBadName = errors.New("rcstate: not a valid name")

// Dir is a state directory, /run/openrc on a running system.
type Dir struct{ Path string }

// Mark puts a service in a state, clearing any other; Stopped clears all.
func (d Dir) Mark(name string, st openrc.State) error {
	if !openrc.ValidName(name) {
		return errBadName
	}
	for _, s := range openrc.AllStates {
		_ = os.Remove(filepath.Join(d.Path, string(s), name))
	}
	if st == openrc.Stopped {
		return nil
	}
	dir := filepath.Join(d.Path, string(st))
	if err := os.MkdirAll(dir, 0o755); err != nil { // #nosec G301 -- /run/openrc is world-readable state, as in OpenRC
		return err
	}
	return writeNoFollow(filepath.Join(dir, name), "")
}

// StateOf is the service's state, Stopped when none is marked.
func (d Dir) StateOf(name string) openrc.State {
	if !openrc.ValidName(name) {
		return openrc.Stopped
	}
	for _, s := range openrc.AllStates {
		if fi, err := os.Lstat(filepath.Join(d.Path, string(s), name)); err == nil && fi.Mode().IsRegular() {
			return s
		}
	}
	return openrc.Stopped
}

// SetValue stores a value for a service.
func (d Dir) SetValue(name, key, value string) error {
	if !openrc.ValidName(name) || !openrc.ValidName(key) {
		return errBadName
	}
	dir := filepath.Join(d.Path, "options", name)
	if err := os.MkdirAll(dir, 0o755); err != nil { // #nosec G301 -- as Mark
		return err
	}
	return writeNoFollow(filepath.Join(dir, key), value)
}

// Value reads a stored value.
func (d Dir) Value(name, key string) (string, bool) {
	if !openrc.ValidName(name) || !openrc.ValidName(key) {
		return "", false
	}
	p := filepath.Join(d.Path, "options", name, key)
	if fi, err := os.Lstat(p); err != nil || !fi.Mode().IsRegular() {
		return "", false
	}
	data, err := os.ReadFile(p) // #nosec G304 -- a checked name under the state directory
	return strings.TrimSuffix(string(data), "\n"), err == nil
}

// List is the services in a state, sorted.
func (d Dir) List(st openrc.State) []string {
	entries, err := os.ReadDir(filepath.Join(d.Path, string(st)))
	if err != nil {
		return nil
	}
	var out []string
	for _, e := range entries {
		if openrc.ValidName(e.Name()) && e.Type().IsRegular() {
			out = append(out, e.Name())
		}
	}
	sort.Strings(out)
	return out
}

// writeNoFollow replaces a file's content without following a symbolic
// link planted where the file should be.
func writeNoFollow(p, content string) error {
	_ = os.Remove(p)
	f, err := os.OpenFile(p, os.O_WRONLY|os.O_CREATE|os.O_EXCL|syscall.O_NOFOLLOW, 0o644) // #nosec G302 G304 -- state is world-readable, path checked
	if err != nil {
		return err
	}
	if _, err := f.WriteString(content); err != nil {
		_ = f.Close()
		return err
	}
	return f.Close()
}
