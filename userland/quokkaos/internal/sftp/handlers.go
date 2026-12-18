package sftp

import (
	"io"
	"io/fs"
	"os"
	"time"
)

// handlers answer each request type (built once; Rule 6.1).
var handlers = map[byte]requestHandler{
	fxpOpen: openHandler{}, fxpClose: closeHandler{}, fxpRead: readHandler{}, fxpWrite: writeHandler{},
	fxpLstat: statHandler{follow: false}, fxpStat: statHandler{follow: true}, fxpFstat: fstatHandler{},
	fxpSetstat: setstatHandler{}, fxpFsetstat: fsetstatHandler{}, fxpOpendir: opendirHandler{},
	fxpReaddir: readdirHandler{}, fxpRemove: removeHandler{}, fxpMkdir: mkdirHandler{}, fxpRmdir: removeHandler{},
	fxpRealpath: realpathHandler{}, fxpRename: renameHandler{}, fxpReadlink: readlinkHandler{},
	fxpSymlink: symlinkHandler{}, fxpExtended: extendedHandler{},
}

// openFlagBits pairs each SSH_FXF_* modifier with os.OpenFile's flag.
var openFlagBits = map[uint32]int{openAppend: os.O_APPEND, openCreat: os.O_CREATE, openTrunc: os.O_TRUNC, openExcl: os.O_EXCL}

// openFlags turns SSH_FXF_* flags into os.OpenFile's.
func openFlags(pflags uint32) int {
	flag := os.O_RDONLY
	switch {
	case pflags&openRead != 0 && pflags&openWrite != 0:
		flag = os.O_RDWR
	case pflags&openWrite != 0:
		flag = os.O_WRONLY
	}
	for bit, osFlag := range openFlagBits {
		if pflags&bit != 0 {
			flag |= osFlag
		}
	}
	return flag
}

// permOr is the permissions an ATTRS sets, or fallback.
func permOr(a attributes, fallback fs.FileMode) fs.FileMode {
	if a.flags&attrPermissions != 0 {
		return fs.FileMode(a.permissions & 0o7777)
	}
	return fallback
}

// openHandler serves OPEN.
type openHandler struct{}

func (openHandler) handle(s *session, id uint32, r *reader) []byte {
	p, pflags, attrs := s.path(r), r.uint32(), r.attrs()
	if r.err != nil {
		return errorReply(id, r.err)
	}
	f, err := s.fs.OpenFile(p, openFlags(pflags), permOr(attrs, 0o644))
	if err != nil {
		return errorReply(id, err)
	}
	name, err := s.add(&openHandle{path: p, file: f})
	if err != nil {
		_ = f.Close()
		return errorReply(id, err)
	}
	return handleReply(id, name)
}

// closeHandler serves CLOSE.
type closeHandler struct{}

func (closeHandler) handle(s *session, id uint32, r *reader) []byte {
	name := r.string()
	if r.err != nil {
		return errorReply(id, r.err)
	}
	return errorReply(id, s.release(name))
}

// fileHandle reads a handle field and finds its open file.
func (s *session) fileHandle(r *reader) (*openHandle, error) {
	name := r.string()
	if r.err != nil {
		return nil, r.err
	}
	h, err := s.lookup(name)
	if err == nil && h.file == nil {
		return nil, ErrUnknownHandle
	}
	return h, err
}

// readHandler serves READ: at most maxReadLength bytes, EOF past the end.
type readHandler struct{}

func (readHandler) handle(s *session, id uint32, r *reader) []byte {
	h, err := s.fileHandle(r)
	off, n := r.uint64(), r.uint32()
	if err == nil {
		err = r.err
	}
	if err != nil {
		return errorReply(id, err)
	}
	buf := make([]byte, min(n, maxReadLength))
	got, err := h.file.ReadAt(buf, int64(off)) // #nosec G115 -- a file offset
	if got > 0 {
		return dataReply(id, buf[:got])
	}
	if err == nil {
		err = io.EOF
	}
	return errorReply(id, err)
}

// writeHandler serves WRITE.
type writeHandler struct{}

func (writeHandler) handle(s *session, id uint32, r *reader) []byte {
	h, err := s.fileHandle(r)
	off, data := r.uint64(), r.bytes()
	if err == nil {
		err = r.err
	}
	if err == nil {
		_, err = h.file.WriteAt(data, int64(off)) // #nosec G115 -- a file offset
	}
	return errorReply(id, err)
}

// statHandler serves STAT (following links) and LSTAT.
type statHandler struct{ follow bool }

func (h statHandler) handle(s *session, id uint32, r *reader) []byte {
	p := s.path(r)
	if r.err != nil {
		return errorReply(id, r.err)
	}
	stat := s.fs.Lstat
	if h.follow {
		stat = s.fs.Stat
	}
	fi, err := stat(p)
	if err != nil {
		return errorReply(id, err)
	}
	return attrsReply(id, toAttributes(fi))
}

// fstatHandler serves FSTAT.
type fstatHandler struct{}

func (fstatHandler) handle(s *session, id uint32, r *reader) []byte {
	h, err := s.fileHandle(r)
	if err != nil {
		return errorReply(id, err)
	}
	fi, err := h.file.Stat()
	if err != nil {
		return errorReply(id, err)
	}
	return attrsReply(id, toAttributes(fi))
}

// setstatHandler serves SETSTAT.
type setstatHandler struct{}

func (setstatHandler) handle(s *session, id uint32, r *reader) []byte {
	p, a := s.path(r), r.attrs()
	if r.err != nil {
		return errorReply(id, r.err)
	}
	return errorReply(id, s.apply(p, a, nil))
}

// fsetstatHandler serves FSETSTAT.
type fsetstatHandler struct{}

func (fsetstatHandler) handle(s *session, id uint32, r *reader) []byte {
	h, err := s.fileHandle(r)
	a := r.attrs()
	if err == nil {
		err = r.err
	}
	if err != nil {
		return errorReply(id, err)
	}
	return errorReply(id, s.apply(h.path, a, h.file))
}

// apply sets the attributes an ATTRS carries (through f when the file is open).
func (s *session) apply(p string, a attributes, f File) error {
	var err error
	if a.flags&attrSize != 0 {
		err = s.truncate(p, int64(a.size), f) // #nosec G115 -- a file size
	}
	if err == nil && a.flags&attrPermissions != 0 {
		err = s.fs.Chmod(p, fs.FileMode(a.permissions&0o7777))
	}
	if err == nil && a.flags&attrACModTime != 0 {
		err = s.fs.Chtimes(p, time.Unix(int64(a.atime), 0), time.Unix(int64(a.mtime), 0))
	}
	return err
}

// truncate sets a file's size, through its open file when there is one.
func (s *session) truncate(p string, size int64, f File) error {
	if f != nil {
		return f.Truncate(size)
	}
	return s.fs.Truncate(p, size)
}
