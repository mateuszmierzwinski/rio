// Package areafiles is areactl's adapters (plan X1.4): the configuration
// directory (/etc/rio/areas.d/*.conf), a program's SHA-256 read from its
// file, and the kernel's policy device (/dev/area-policy), a line a write.
package areafiles

import (
	"bufio"
	"crypto/sha256"
	"io"
	"os"
	"path/filepath"
	"sort"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/areas"
)

// Dir reads every *.conf in a directory, in name order (00-core.conf first).
type Dir struct{ Path string }

// NewDir returns the directory's Configs.
func NewDir(path string) areas.Configs { return Dir{Path: path} }

// Lines are the lines of every file, numbered from 1.
func (d Dir) Lines() ([]areas.ConfLine, error) {
	names, err := filepath.Glob(filepath.Join(d.Path, "*.conf"))
	if err != nil {
		return nil, err
	}
	sort.Strings(names)
	var out []areas.ConfLine
	for _, name := range names {
		lines, err := linesOf(name)
		if err != nil {
			return nil, err
		}
		out = append(out, lines...)
	}
	return out, nil
}

func linesOf(name string) ([]areas.ConfLine, error) {
	f, err := os.Open(name) // #nosec G304 -- the configuration directory's own files
	if err != nil {
		return nil, err
	}
	defer func() { _ = f.Close() }()
	var out []areas.ConfLine
	s := bufio.NewScanner(f)
	s.Buffer(make([]byte, 0, 4096), 16*1024)
	for n := 1; s.Scan(); n++ {
		out = append(out, areas.ConfLine{File: filepath.Base(name), Number: n, Text: s.Text()})
	}
	return out, s.Err()
}

// Files hashes programs from the filesystem.
type Files struct{}

// NewHasher returns the filesystem's Hasher.
func NewHasher() areas.Hasher { return Files{} }

// Hash is the SHA-256 of the file's bytes, read in pieces.
func (Files) Hash(path string) ([32]byte, error) {
	var sum [32]byte
	f, err := os.Open(path) // #nosec G304 -- a program named by root's configuration
	if err != nil {
		return sum, err
	}
	defer func() { _ = f.Close() }()
	h := sha256.New()
	if _, err := io.Copy(h, f); err != nil {
		return sum, err
	}
	copy(sum[:], h.Sum(nil))
	return sum, nil
}

// Device writes policy lines to the kernel, a line a write.
type Device struct{ Path string }

// NewPolicy returns the device's Policy.
func NewPolicy(path string) areas.Policy { return Device{Path: path} }

// Write sends one line; the kernel answers it whole.
func (d Device) Write(line string) error {
	f, err := os.OpenFile(d.Path, os.O_WRONLY, 0)
	if err != nil {
		return err
	}
	_, werr := f.WriteString(strings.TrimRight(line, "\n") + "\n")
	cerr := f.Close()
	if werr != nil {
		return werr
	}
	return cerr
}
