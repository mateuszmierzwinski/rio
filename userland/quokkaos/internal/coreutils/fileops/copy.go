package fileops

import (
	"context"
	"errors"
	"io"
	"io/fs"
	"os"
	"strings"
	"syscall"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// copier copies files, links and trees as cp does; mv uses it, with
// everything preserved, when a rename would cross file systems.
type copier struct {
	ctx  context.Context
	env  *coreutils.Env
	name string
	o    cpOptions
}

// ctxReader is a reader that stops once its context ends, so a copy of a
// device or a huge file can be interrupted.
type ctxReader struct {
	ctx context.Context
	r   io.Reader
}

// Read reads from the underlying reader unless the context has ended.
func (c ctxReader) Read(p []byte) (int, error) {
	if err := c.ctx.Err(); err != nil {
		return 0, err
	}
	return c.r.Read(p)
}

// copyTop copies one operand pair, after the checks GNU makes on operands:
// a directory needs -r, and a directory is never copied into itself.
func (c copier) copyTop(t transfer) int {
	sfi, err := c.statSource(t.src, true)
	if err != nil {
		return fail(c.env, c.name, "cannot stat", t.src, err)
	}
	if sfi.IsDir() && !c.o.recursive {
		return failPlain(c.env, c.name, "-r not specified; omitting directory "+coreutils.QuoteAlways(t.src))
	}
	if sfi.IsDir() && isInside(canonical(c.env.FS, t.src), canonical(c.env.FS, t.dst)) {
		return failPlain(c.env, c.name, "cannot copy a directory, "+coreutils.QuoteAlways(t.src)+", into itself, "+coreutils.QuoteAlways(t.dst))
	}
	return c.copyItem(t.src, t.dst, sfi)
}

// statSource is a source's info: links followed under -L, and on the
// command line when neither -r nor -P (or -d, -a) was given.
func (c copier) statSource(p string, operand bool) (fs.FileInfo, error) {
	if c.o.deref || (operand && !c.o.noDeref && !c.o.recursive) {
		return c.env.FS.Stat(p)
	}
	return c.env.FS.Lstat(p)
}

// copyItem copies one file, link or directory.
func (c copier) copyItem(src, dst string, sfi fs.FileInfo) int {
	switch {
	case isSymlink(sfi):
		return c.copyLink(src, dst, sfi)
	case sfi.IsDir():
		return c.copyDir(src, dst, sfi)
	}
	return c.copyFile(src, dst, sfi)
}

// copyFile copies a regular file (or makes a link to it under -l or -s),
// unless the destination is to be kept.
func (c copier) copyFile(src, dst string, sfi fs.FileInfo) int {
	dfi, derr := c.env.FS.Stat(dst)
	if derr != nil && exists(c.env.FS, dst) && !c.o.force {
		return failPlain(c.env, c.name, "not writing through dangling symlink "+coreutils.QuoteAlways(dst))
	}
	if derr == nil {
		if skip, status := c.keepExisting(src, dst, sfi, dfi); skip {
			return status
		}
	}
	if c.o.hardLink || c.o.symLink {
		return c.makeLink(src, dst)
	}
	if status := c.writeCopy(src, dst, sfi); status != 0 {
		return status
	}
	return c.finish(src, dst, sfi)
}

// keepExisting decides about a destination that exists: the same file and
// a directory are refused, -n keeps it, -u keeps it unless older.
func (c copier) keepExisting(src, dst string, sfi, dfi fs.FileInfo) (bool, int) {
	switch {
	case sameFile(sfi, dfi) && !c.o.symLink:
		return true, failPlain(c.env, c.name, coreutils.QuoteAlways(src)+" and "+coreutils.QuoteAlways(dst)+" are the same file")
	case dfi.IsDir():
		return true, failPlain(c.env, c.name, "cannot overwrite directory "+coreutils.QuoteAlways(dst)+" with non-directory")
	case c.o.noClobber:
		return true, 0
	case c.o.update && !sfi.ModTime().After(dfi.ModTime()):
		return true, 0
	}
	return false, 0
}

// writeCopy copies src's bytes into dst, created with src's permissions;
// under -f a destination that cannot be opened is removed and tried again.
func (c copier) writeCopy(src, dst string, sfi fs.FileInfo) int {
	in, err := c.env.FS.Open(src)
	if err != nil {
		return fail(c.env, c.name, "cannot open", src, err)
	}
	defer func() { _ = in.Close() }()
	out, err := c.openDest(dst, sfi.Mode().Perm())
	if err != nil {
		return fail(c.env, c.name, "cannot create regular file", dst, err)
	}
	_, err = io.Copy(out, ctxReader{ctx: c.ctx, r: in})
	if cerr := out.Close(); err == nil {
		err = cerr
	}
	if err != nil {
		return fail(c.env, c.name, errWritingPhrase, dst, err)
	}
	return 0
}

// openDest opens a copy's destination for writing, truncated.
func (c copier) openDest(dst string, perm fs.FileMode) (io.WriteCloser, error) {
	const flags = os.O_WRONLY | os.O_CREATE | os.O_TRUNC
	out, err := c.env.FS.OpenFile(dst, flags, perm)
	if err != nil && c.o.force {
		_ = c.env.FS.Remove(dst)
		out, err = c.env.FS.OpenFile(dst, flags, perm)
	}
	return out, err
}

// makeLink is cp -l (a hard link) or cp -s (a symbolic link) in place of
// a copy; an existing destination is replaced only under -f.
func (c copier) makeLink(src, dst string) int {
	if c.o.force && exists(c.env.FS, dst) {
		_ = c.env.FS.Remove(dst)
	}
	if c.o.hardLink {
		if err := c.env.FS.Link(src, dst); err != nil {
			return fail(c.env, c.name, "cannot create hard link "+coreutils.QuoteAlways(dst)+" to", src, err)
		}
		return c.announce(src, dst)
	}
	if !strings.HasPrefix(src, "/") && strings.Contains(dst, "/") {
		return failPlain(c.env, c.name, coreutils.QuoteAlways(dst)+": can make relative symbolic links only in current directory")
	}
	if err := c.env.FS.Symlink(src, dst); err != nil {
		return fail(c.env, c.name, "cannot create symbolic link", dst, err)
	}
	return c.announce(src, dst)
}

// copyLink copies a symbolic link as a link (-P, -d, -a, or under -r).
func (c copier) copyLink(src, dst string, sfi fs.FileInfo) int {
	target, err := c.env.FS.Readlink(src)
	if err != nil {
		return fail(c.env, c.name, "cannot read symbolic link", src, err)
	}
	if dfi, err := c.env.FS.Lstat(dst); err == nil {
		if skip, status := c.keepExisting(src, dst, sfi, dfi); skip {
			return status
		}
		_ = c.env.FS.Remove(dst)
	}
	if err := c.env.FS.Symlink(target, dst); err != nil {
		return fail(c.env, c.name, "cannot create symbolic link", dst, err)
	}
	return c.finish(src, dst, sfi)
}

// copyDir copies a directory and everything in it; it is made writable
// while it is filled and given its mode afterwards.
func (c copier) copyDir(src, dst string, sfi fs.FileInfo) int {
	dfi, err := c.env.FS.Stat(dst)
	created := err != nil
	switch {
	case created:
		if err := c.env.FS.Mkdir(dst, sfi.Mode().Perm()|0o700); err != nil {
			return fail(c.env, c.name, "cannot create directory", dst, err)
		}
	case !dfi.IsDir():
		return failPlain(c.env, c.name, "cannot overwrite non-directory "+coreutils.QuoteAlways(dst)+" with directory "+coreutils.QuoteAlways(src))
	}
	c.announce(src, dst)
	status := c.copyEntries(src, dst)
	if created && !c.o.preserve.mode {
		_ = c.env.FS.Chmod(dst, toFileMode(fromFileMode(sfi.Mode())))
	}
	return status | c.preserve(dst, sfi)
}

// copyEntries copies each entry of directory src into dst.
func (c copier) copyEntries(src, dst string) int {
	entries, err := c.env.FS.ReadDir(src)
	if err != nil {
		return fail(c.env, c.name, "cannot access", src, err)
	}
	status := 0
	for _, e := range entries {
		if c.ctx.Err() != nil {
			return failPlain(c.env, c.name, c.ctx.Err().Error())
		}
		from := joinPath(src, e.Name())
		cfi, err := c.statSource(from, false)
		if err != nil {
			status |= fail(c.env, c.name, "cannot stat", from, err)
			continue
		}
		status |= c.copyItem(from, joinPath(dst, e.Name()), cfi)
	}
	return status
}

// finish keeps what -p asked for and prints the -v line.
func (c copier) finish(src, dst string, sfi fs.FileInfo) int {
	status := c.preserve(dst, sfi)
	c.announce(src, dst)
	return status
}

// announce prints cp -v's line, 'src' -> 'dst'.
func (c copier) announce(src, dst string) int {
	if c.o.verbose {
		sayArrow(c.env, src, "->", dst)
	}
	return 0
}

// preserve copies the mode, owner and times -p or --preserve asked for
// from sfi onto dst. Owners a non-root user may not set are skipped
// silently, as GNU does; a link keeps its own mode and times.
func (c copier) preserve(dst string, sfi fs.FileInfo) int {
	p, link := c.o.preserve, isSymlink(sfi)
	meta := coreutils.MetaOf(sfi)
	if p.owner {
		if err := c.env.FS.Lchown(dst, meta.UID, meta.GID); err != nil && !errors.Is(err, syscall.EPERM) {
			return fail(c.env, c.name, "failed to preserve ownership for", dst, err)
		}
	}
	if p.mode && !link {
		if err := c.env.FS.Chmod(dst, toFileMode(fromFileMode(sfi.Mode()))); err != nil {
			return fail(c.env, c.name, "preserving permissions for", dst, err)
		}
	}
	if p.times && !link {
		if err := c.env.FS.Chtimes(dst, meta.Atime, sfi.ModTime()); err != nil {
			return fail(c.env, c.name, "preserving times for", dst, err)
		}
	}
	return 0
}
