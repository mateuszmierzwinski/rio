package sftp

import (
	"encoding/binary"
	"io/fs"
	"path"
	"strconv"
	"strings"
)

// reader decodes one request's fields in order; the first short read makes
// every later one fail, so a handler checks err once at the end.
type reader struct {
	buf []byte
	err error
}

// uint32 reads a big-endian uint32.
func (r *reader) uint32() uint32 {
	if r.err != nil || len(r.buf) < 4 {
		r.err = ErrBadPacket
		return 0
	}
	v := binary.BigEndian.Uint32(r.buf)
	r.buf = r.buf[4:]
	return v
}

// uint64 reads a big-endian uint64.
func (r *reader) uint64() uint64 {
	if r.err != nil || len(r.buf) < 8 {
		r.err = ErrBadPacket
		return 0
	}
	v := binary.BigEndian.Uint64(r.buf)
	r.buf = r.buf[8:]
	return v
}

// bytes reads a length-prefixed byte string.
func (r *reader) bytes() []byte {
	n := r.uint32()
	if r.err != nil || uint64(n) > uint64(len(r.buf)) {
		r.err = ErrBadPacket
		return nil
	}
	v := r.buf[:n]
	r.buf = r.buf[n:]
	return v
}

// string reads a length-prefixed string.
func (r *reader) string() string { return string(r.bytes()) }

// attrs reads an ATTRS structure (its extended pairs are read and dropped).
func (r *reader) attrs() attributes {
	a := attributes{flags: r.uint32()}
	if a.flags&attrSize != 0 {
		a.size = r.uint64()
	}
	if a.flags&attrUIDGID != 0 {
		a.uid, a.gid = r.uint32(), r.uint32()
	}
	if a.flags&attrPermissions != 0 {
		a.permissions = r.uint32()
	}
	if a.flags&attrACModTime != 0 {
		a.atime, a.mtime = r.uint32(), r.uint32()
	}
	if a.flags&attrExtended != 0 {
		for n := r.uint32(); n > 0 && r.err == nil; n-- {
			r.bytes()
			r.bytes()
		}
	}
	return a
}

// builder encodes a reply.
type builder struct{ buf []byte }

func (b *builder) byte(v byte) *builder { b.buf = append(b.buf, v); return b }

func (b *builder) uint32(v uint32) *builder {
	b.buf = binary.BigEndian.AppendUint32(b.buf, v)
	return b
}

func (b *builder) uint64(v uint64) *builder {
	b.buf = binary.BigEndian.AppendUint64(b.buf, v)
	return b
}

func (b *builder) bytes(v []byte) *builder {
	b.uint32(uint32(len(v)))
	b.buf = append(b.buf, v...)
	return b
} // #nosec G115 -- bounded by maxPacket

func (b *builder) string(v string) *builder { return b.bytes([]byte(v)) }

// attrs encodes an ATTRS structure.
func (b *builder) attrs(a attributes) *builder {
	b.uint32(a.flags &^ attrExtended)
	if a.flags&attrSize != 0 {
		b.uint64(a.size)
	}
	if a.flags&attrUIDGID != 0 {
		b.uint32(a.uid).uint32(a.gid)
	}
	if a.flags&attrPermissions != 0 {
		b.uint32(a.permissions)
	}
	if a.flags&attrACModTime != 0 {
		b.uint32(a.atime).uint32(a.mtime)
	}
	return b
}

// framed is the packet with its uint32 length in front.
func (b *builder) framed() []byte {
	return append(binary.BigEndian.AppendUint32(nil, uint32(len(b.buf))), b.buf...) // #nosec G115 -- bounded by maxPacket
}

// toAttributes turns file information into SFTP attributes.
func toAttributes(fi fs.FileInfo) attributes {
	mtime := uint32(fi.ModTime().Unix()) // #nosec G115 -- the protocol's 32-bit times
	return attributes{flags: attrSize | attrPermissions | attrACModTime, size: uint64(max(fi.Size(), 0)),
		permissions: posixMode(fi.Mode()), atime: mtime, mtime: mtime}
}

// posixMode is a Go file mode as POSIX st_mode bits.
func posixMode(m fs.FileMode) uint32 {
	bits := uint32(m.Perm())
	if m&fs.ModeSetuid != 0 {
		bits |= 0o4000
	}
	if m&fs.ModeSetgid != 0 {
		bits |= 0o2000
	}
	if m&fs.ModeSticky != 0 {
		bits |= 0o1000
	}
	switch {
	case m.IsDir():
		return bits | modeDir
	case m&fs.ModeSymlink != 0:
		return bits | modeSymlink
	}
	return bits | modeRegular
}

// longName is the ls -l line OpenSSH's client shows for an entry.
func longName(fi fs.FileInfo) string {
	return lsMode(fi.Mode()) + "    1 root     root     " + padLeft(fi.Size(), 8) + " " + fi.ModTime().Format("Jan _2 15:04") + " " + fi.Name()
}

// padLeft right-aligns a number in width columns.
func padLeft(n int64, width int) string {
	s := strconv.FormatInt(n, 10)
	return strings.Repeat(" ", max(width-len(s), 0)) + s
}

// resolve turns a client path into an absolute, cleaned one: relative paths
// start at home, and .. never climbs above /.
func resolve(home, p string) string {
	if !strings.HasPrefix(p, "/") {
		p = home + "/" + p
	}
	return path.Clean("/" + p)
}

// lsMode is a mode as ls prints it: Go writes a link's L, ls an l.
func lsMode(m fs.FileMode) string {
	s := m.String()
	if m&fs.ModeSymlink != 0 {
		return "l" + s[1:]
	}
	return s
}
