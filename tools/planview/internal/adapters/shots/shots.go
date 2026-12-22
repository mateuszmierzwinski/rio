// SPDX-License-Identifier: MIT

// Package shots finds the newest screenshots of the desktop in the
// repository's working tree, for the dashboard to show (plan E4.3's look,
// commented on in the browser).
package shots

import (
	"errors"
	"os"
	"path"
	"path/filepath"
	"slices"
	"strings"
	"time"
)

// Shot is one picture: its path relative to the repository, slash-separated,
// and when it was written.
type Shot struct {
	Path  string
	Taken time.Time
}

// Finder lists the newest pictures of one directory.
type Finder interface {
	// Latest is up to n pictures, newest first. A directory that is not there
	// has none.
	Latest(n int) ([]Shot, error)
}

// ErrOutside is a directory that is not under refs/, where the panel may read.
var ErrOutside = errors.New("screenshots must be under refs/")

var pictures = []string{".png", ".jpg", ".jpeg"}

type finder struct {
	root string
	dir  string // relative, slash-separated, under refs/
}

// New is the finder of dir (relative to the repository at root).
func New(root, dir string) (Finder, error) {
	clean := path.Clean(filepath.ToSlash(dir))
	if !strings.HasPrefix(clean, "refs/") || strings.Contains(clean, "..") {
		return nil, ErrOutside
	}
	return &finder{root: root, dir: clean}, nil
}

func (f *finder) Latest(n int) ([]Shot, error) {
	entries, err := os.ReadDir(filepath.Join(f.root, filepath.FromSlash(f.dir)))
	if errors.Is(err, os.ErrNotExist) {
		return nil, nil
	}
	if err != nil {
		return nil, err
	}
	var shots []Shot
	for _, e := range entries {
		if s, ok := f.shotOf(e); ok {
			shots = append(shots, s)
		}
	}
	slices.SortFunc(shots, newestFirst)
	return shots[:min(n, len(shots))], nil
}

// shotOf is a picture that is a plain file (never a link, which could lead
// out of the repository).
func (f *finder) shotOf(e os.DirEntry) (Shot, bool) {
	if !e.Type().IsRegular() || !slices.Contains(pictures, strings.ToLower(path.Ext(e.Name()))) {
		return Shot{}, false
	}
	info, err := e.Info()
	if err != nil {
		return Shot{}, false
	}
	return Shot{Path: f.dir + "/" + e.Name(), Taken: info.ModTime()}, true
}

// newestFirst orders by the time written, then by name (the names start
// with their date), newest first.
func newestFirst(a, b Shot) int {
	if c := b.Taken.Compare(a.Taken); c != 0 {
		return c
	}
	return strings.Compare(b.Path, a.Path)
}
