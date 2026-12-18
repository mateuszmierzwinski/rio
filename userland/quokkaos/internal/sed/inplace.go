package sed

import (
	"crypto/rand"
	"errors"
	"io"
	"io/fs"
	"os"
	"path"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// Limits of -i's file handling.
const (
	maxLinkHops  = 40  // --follow-symlinks: as the kernel's ELOOP
	tempAttempts = 100 // names tried for the temporary file
)

// runInPlace edits each file in place, one stream each: the output goes to
// a temporary file in the file's directory, renamed over it at the end.
func (m *machine) runInPlace(files []string) {
	if len(files) == 0 {
		m.err = ErrNoInputFiles
		return
	}
	for _, f := range files {
		if m.stopped {
			return
		}
		m.editFile(f)
	}
}

// editFile runs the script over one file and replaces it with the result;
// a file that fails half-way is left untouched.
func (m *machine) editFile(name string) {
	target, fi, err := m.editTarget(name)
	if err != nil {
		return
	}
	tmp, f, err := m.createTemp(path.Dir(target))
	if err != nil {
		m.panicWith("couldn't open temporary file", path.Join(path.Dir(target), "sedXXXXXX"), err)
		return
	}
	m.out = newOutput(f, f, m.sep)
	in := newInputStream(m.env, []string{target}, m.sep)
	m.runCycles(in)
	werr := m.out.close()
	m.out = m.stdout
	if werr != nil || m.err != nil || in.fatal {
		_ = m.env.FS.Remove(tmp)
		m.panicWith("couldn't write", tmp, werr)
		return
	}
	m.commit(target, tmp, fi)
}

// editTarget is the path -i replaces and its file's details. Without
// --follow-symlinks a link is replaced by a regular file, as GNU's default
// is, and its target is left alone; with it the target is edited.
func (m *machine) editTarget(name string) (string, fs.FileInfo, error) {
	if name == coreutils.Stdin {
		m.panicWith(couldntEdit, name, ErrNotRegular)
		return "", nil, ErrNotRegular
	}
	target, err := m.resolveTarget(name)
	if err != nil {
		m.panicWith(couldntEdit, name, err)
		return "", nil, err
	}
	fi, err := m.env.FS.Stat(target)
	if err != nil {
		m.badInput = true
		coreutils.Report(m.env, "sed", &fileError{op: "can't read", name: name, err: coreutils.CleanErr(err)})
		return "", nil, err
	}
	if !fi.Mode().IsRegular() {
		m.panicWith(couldntEdit, name, ErrNotRegular)
		return "", nil, ErrNotRegular
	}
	return target, fi, nil
}

// resolveTarget is name, or with --follow-symlinks the file its links
// lead to.
func (m *machine) resolveTarget(name string) (string, error) {
	if !m.opts.followSymlinks {
		return name, nil
	}
	p := name
	for range maxLinkHops {
		fi, err := m.env.FS.Lstat(p)
		if err != nil || fi.Mode()&fs.ModeSymlink == 0 {
			return p, nil
		}
		t, err := m.env.FS.Readlink(p)
		if err != nil {
			return "", err
		}
		if !path.IsAbs(t) {
			t = path.Join(path.Dir(p), t)
		}
		p = t
	}
	return "", ErrTooManyLinks
}

// createTemp makes a new, empty file in dir with an unpredictable name,
// never one that exists already (O_EXCL; a link there is not followed).
func (m *machine) createTemp(dir string) (string, io.WriteCloser, error) {
	for range tempAttempts {
		name := path.Join(dir, "sed"+rand.Text()[:8])
		if _, err := m.env.FS.Lstat(name); err == nil {
			continue
		}
		f, err := m.env.FS.OpenFile(name, os.O_WRONLY|os.O_CREATE|os.O_EXCL, 0o600)
		if errors.Is(err, fs.ErrExist) {
			continue
		}
		return name, f, err
	}
	return "", nil, fs.ErrExist
}

// commit gives the temporary file the original's mode and owner, keeps a
// backup when -i has a suffix, and renames it over the original.
func (m *machine) commit(target, tmp string, fi fs.FileInfo) {
	_ = m.env.FS.Chmod(tmp, fi.Mode().Perm())
	meta := coreutils.MetaOf(fi)
	_ = m.env.FS.Chown(tmp, meta.UID, meta.GID)
	if m.opts.suffix != "" {
		backup := backupName(target, m.opts.suffix)
		if err := m.env.FS.Rename(target, backup); err != nil {
			_ = m.env.FS.Remove(tmp)
			m.panicWith("cannot rename", target, err)
			return
		}
	}
	if err := m.env.FS.Rename(tmp, target); err != nil {
		_ = m.env.FS.Remove(tmp)
		m.panicWith("cannot rename", tmp, err)
	}
}

// panicWith reports a file sed could not handle and makes the exit
// status GNU's 4; a nil err is already reported elsewhere.
func (m *machine) panicWith(op, name string, err error) {
	m.panicked = true
	if err != nil {
		coreutils.Report(m.env, "sed", &fileError{op: op, name: name, err: coreutils.CleanErr(err)})
	}
}

// couldntEdit is GNU sed's message lead when -i cannot edit a file.
const couldntEdit = "couldn't edit"
