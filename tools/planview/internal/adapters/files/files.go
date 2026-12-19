// SPDX-License-Identifier: MIT

// Package files keeps the review log and the documents in the repository's
// working tree.
package files

import (
	"errors"
	"fmt"
	"io/fs"
	"os"
	"path"
	"path/filepath"
	"regexp"
	"slices"
	"strings"
	"syscall"

	"mattmierzwinski.com/rio/tools/planview/internal/review"
)

const (
	logName        = "docs/plan/reviews.csv"
	attachmentsDir = "docs/plan/attachments"
	maxDocument    = 10 << 20
	maxSameName    = 100
)

// Where documents are, and the kinds that are shown. Nothing else of the
// repository can be read through the panel: not its sources, not its tokens.
var (
	readable   = []string{"docs/", "refs/", "kernel/docs/", "patches/"}
	extensions = []string{".md", ".txt", ".pdf", ".png", ".jpg", ".jpeg", ".csv", ".json", ".log", ".patch"}
	plainName  = regexp.MustCompile(`^[A-Za-z0-9][A-Za-z0-9._-]{0,99}$`)
	plainRow   = regexp.MustCompile(`^[A-Za-z0-9][A-Za-z0-9.-]{0,31}$`)
)

// Lock takes the plan's lock for one change to it, against this program
// running twice (the panel, and -update on the command line). It is on the
// directory, so there is no lock file to leave behind.
func Lock(dir string) (unlock func(), err error) {
	d, err := os.Open(dir)
	if err != nil {
		return nil, err
	}
	if err := syscall.Flock(int(d.Fd()), syscall.LOCK_EX); err != nil {
		_ = d.Close()
		return nil, err
	}
	return func() { _ = d.Close() }, nil // closing gives the lock back
}

// ── the log ───────────────────────────────────────────────────────────────

type log struct{ root string }

// NewLog returns the log of the repository at root.
func NewLog(root string) review.Log { return &log{root: root} }

func (l *log) path() string { return filepath.Join(l.root, filepath.FromSlash(logName)) }

func (l *log) Read() ([]review.Entry, error) {
	data, err := os.ReadFile(l.path())
	if errors.Is(err, fs.ErrNotExist) {
		return nil, nil
	}
	if err != nil {
		return nil, err
	}
	return review.ParseLog(data)
}

// Append writes to the end of the file only: what was decided stays as it is.
func (l *log) Append(e review.Entry) error {
	line, err := review.FormatEntry(e)
	if err != nil {
		return err
	}
	unlock, err := Lock(filepath.Dir(l.path()))
	if err != nil {
		return err
	}
	defer unlock()
	f, err := os.OpenFile(l.path(), os.O_WRONLY|os.O_APPEND|os.O_CREATE, 0o644)
	if err != nil {
		return err
	}
	if info, err := f.Stat(); err == nil && info.Size() == 0 {
		line = append([]byte(strings.Join(review.LogHeader, ",")+"\n"), line...)
	}
	_, err = f.Write(line)
	return errors.Join(err, f.Sync(), f.Close())
}

// ── documents ─────────────────────────────────────────────────────────────

type documents struct{ root string }

// NewDocuments returns the documents of the repository at root.
func NewDocuments(root string) review.Documents { return &documents{root: root} }

// allowed reports whether name is a clean path to a document that may be
// shown.
func allowed(name string) bool {
	if name != path.Clean(name) || !fs.ValidPath(name) || strings.Contains(name, "/.") {
		return false
	}
	return slices.Contains(extensions, strings.ToLower(path.Ext(name))) &&
		slices.ContainsFunc(readable, func(dir string) bool { return strings.HasPrefix(name, dir) })
}

// throughALink reports whether any part of name is a symbolic link. os.Root
// follows none out of the repository, but one inside it would still lead from
// a place that is shown to one that is not.
func throughALink(root *os.Root, name string) bool {
	for at := name; at != "."; at = path.Dir(at) {
		if info, err := root.Lstat(at); err != nil || info.Mode()&fs.ModeSymlink != 0 {
			return true
		}
	}
	return false
}

// Read goes through os.Root, and through no link.
func (d *documents) Read(name string) ([]byte, error) {
	if !allowed(name) {
		return nil, review.ErrNoDocument
	}
	root, err := os.OpenRoot(d.root)
	if err != nil {
		return nil, err
	}
	defer func() { _ = root.Close() }()
	if throughALink(root, name) {
		return nil, review.ErrNoDocument
	}
	info, err := root.Stat(name)
	if err != nil || !info.Mode().IsRegular() || info.Size() > maxDocument {
		return nil, review.ErrNoDocument
	}
	data, err := root.ReadFile(name)
	if err != nil {
		return nil, review.ErrNoDocument
	}
	return data, nil
}

func (d *documents) Add(row, name string, data []byte) (string, error) {
	ext := strings.ToLower(path.Ext(name))
	if !plainName.MatchString(name) || !slices.Contains(extensions, ext) || len(data) == 0 || len(data) > maxDocument {
		return "", review.ErrBadName
	}
	if !plainRow.MatchString(row) {
		return "", review.ErrNoRow
	}
	root, err := os.OpenRoot(d.root)
	if err != nil {
		return "", err
	}
	defer func() { _ = root.Close() }()
	dir := attachmentsDir + "/" + row
	if err := root.MkdirAll(dir, 0o755); err != nil {
		return "", err
	}
	if throughALink(root, dir) {
		return "", review.ErrNoRow
	}
	stem := strings.TrimSuffix(name, path.Ext(name))
	for n := 1; n <= maxSameName; n++ {
		to := dir + "/" + stem + ext
		if n > 1 {
			to = fmt.Sprintf("%s/%s-%d%s", dir, stem, n, ext)
		}
		f, err := root.OpenFile(to, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0o644)
		if errors.Is(err, fs.ErrExist) {
			continue
		}
		if err != nil {
			return "", err
		}
		_, err = f.Write(data)
		return to, errors.Join(err, f.Close())
	}
	return "", review.ErrBadName
}

// List walks the documents under docs/ and the patches: what one attaches. The
// captures under refs/ can be attached by typing their path.
func (d *documents) List() ([]string, error) {
	var out []string
	for _, dir := range []string{"docs", "kernel/docs", "patches"} {
		err := fs.WalkDir(os.DirFS(d.root), dir, func(name string, e fs.DirEntry, err error) error {
			if err == nil && e.Type().IsRegular() && allowed(name) && path.Ext(name) != ".json" {
				out = append(out, name)
			}
			return nil // a folder that cannot be read is not listed
		})
		if err != nil {
			return nil, err
		}
	}
	slices.Sort(out)
	return out, nil
}
