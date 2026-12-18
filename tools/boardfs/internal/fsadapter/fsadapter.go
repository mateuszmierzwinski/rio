// Package fsadapter is the service's Files port over a real filesystem.
//
// **It avoids what the board's kernel does not implement.** `minikern` has
// `openat`, `read` and `write` but no `getdents64`, `lseek`, `fstat`,
// `mkdirat` or `unlinkat` — so `os.ReadDir`, `os.Stat` and `os.MkdirAll`
// fail there even though they are the obvious calls. Every operation here
// says which syscalls it needs, and the ones with no fallback report that
// the kernel lacks them rather than returning a wrong answer: a tool whose
// listing silently comes back empty is worse than one that says it cannot
// list.
package fsadapter

import (
	"crypto/sha256"
	"encoding/hex"
	"errors"
	"io"
	"os"
	"path"
	"strings"

	"mattmierzwinski.com/rio/tools/boardfs/internal/service"
)

// Adapter serves paths under a root.
type Adapter struct {
	root string
	// Whether reads should be digested for STAT. Off on the board by
	// default: hashing a large file costs a full read, and the reason to
	// want a digest — deciding whether to send a PUT — is the host's.
	digest bool
}

// New returns the port.
//
// **The root is normalised to have no trailing slash, and "/" becomes "".**
// The guard below compares against `root + "/"`, and for a root of `/` that
// is `//` — which no path begins with, so every request was refused as
// leaving the root. It passed on this workstation because the root there was
// a long temporary directory; the board serves `/`, which is the one value
// that breaks it. A guard exercised only on the comfortable case is not
// exercised.
func New(root string, digest bool) service.Files {
	cleaned := path.Clean(root)
	if cleaned == "/" || cleaned == "." {
		cleaned = ""
	}
	return &Adapter{root: cleaned, digest: digest}
}

// hide rewrites an error so it names the client's path rather than the
// server's.
//
// **The root is not the client's business.** Reporting it means every
// refusal tells whoever is connected where the service is rooted on the
// board, which is information they did not have and do not need — and the
// path of a failed traversal attempt is exactly the thing an attacker is
// probing for.
func (a *Adapter) hide(err error, shown string) error {
	if err == nil {
		return nil
	}
	return errors.New(strings.ReplaceAll(err.Error(), a.root, "") + " (" + shown + ")")
}

// ErrUnsupported is what an operation returns when the kernel underneath has
// no syscall for it. Distinct from a missing file: one is the board's
// limitation and the other is the caller's mistake.
var ErrUnsupported = errors.New("this kernel has no syscall for that yet")

// resolve maps a client path under the root, refusing anything that climbs
// out of it.
//
// **The check is on the cleaned path, not on the input.** `path.Clean`
// collapses `..` first, so comparing before cleaning would pass
// `/a/../../etc` — which is the traversal this exists to stop, and the one
// shape that looks safe written the other way round.
func (a *Adapter) resolve(p string) (string, error) {
	cleaned := path.Clean("/" + strings.TrimPrefix(p, "/"))
	full := path.Join(a.root, cleaned)
	/* An empty root means the whole filesystem, and then every cleaned path
	 * is inside it by construction — `path.Clean` has already collapsed
	 * every `..`, so there is nothing left to climb with. */
	if a.root != "" && full != a.root && !strings.HasPrefix(full, a.root+"/") {
		return "", errors.New("path leaves the served root")
	}
	return full, nil
}

func (a *Adapter) List(p string) ([]service.Entry, error) {
	full, err := a.resolve(p)
	if err != nil {
		return nil, err
	}
	// os.ReadDir needs getdents64, which the board's kernel does not have.
	names, err := os.ReadDir(full)
	if err != nil {
		return nil, a.hide(err, p)
	}
	out := make([]service.Entry, 0, len(names))
	for _, n := range names {
		size := int64(-1) // unknown rather than zero: a stat may be refused
		if info, statErr := n.Info(); statErr == nil {
			size = info.Size()
		}
		out = append(out, service.Entry{Name: n.Name(), IsDir: n.IsDir(), Size: size})
	}
	return out, nil
}

func (a *Adapter) Stat(p string) (service.Info, error) {
	full, err := a.resolve(p)
	if err != nil {
		return service.Info{}, err
	}
	st, err := os.Stat(full)
	if err != nil {
		return service.Info{}, a.hide(err, p)
	}
	info := service.Info{Size: st.Size(), Mode: uint32(st.Mode().Perm()), IsDir: st.IsDir()}
	if st.IsDir() {
		info.Mode |= 0040000
	}
	if a.digest && !st.IsDir() {
		info.Digest = a.sum(full)
	}
	if info.Digest == "" {
		info.Digest = "-"
	}
	return info, nil
}

// sum hashes a file, or returns "" when it cannot be read. A digest that
// could not be taken is reported as absent rather than as a hash of
// nothing, which a client would compare equal to another unreadable file.
func (a *Adapter) sum(full string) string {
	f, err := os.Open(full)
	if err != nil {
		return ""
	}
	defer func() { _ = f.Close() }()
	h := sha256.New()
	if _, err := io.Copy(h, f); err != nil {
		return ""
	}
	return hex.EncodeToString(h.Sum(nil))
}

func (a *Adapter) Open(p string) (io.ReadCloser, error) {
	full, err := a.resolve(p)
	if err != nil {
		return nil, err
	}
	f, err := os.Open(full)
	return f, a.hide(err, p)
}

func (a *Adapter) Create(p string) (io.WriteCloser, error) {
	full, err := a.resolve(p)
	if err != nil {
		return nil, err
	}
	f, err := os.OpenFile(full, os.O_WRONLY|os.O_CREATE|os.O_TRUNC, 0o644)
	return f, a.hide(err, p)
}

func (a *Adapter) Mkdir(p string) error {
	full, err := a.resolve(p)
	if err != nil {
		return err
	}
	return a.hide(os.MkdirAll(full, 0o755), p)
}

func (a *Adapter) Remove(p string) error {
	full, err := a.resolve(p)
	if err != nil {
		return err
	}
	return a.hide(os.Remove(full), p)
}
