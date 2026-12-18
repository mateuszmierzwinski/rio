// Package service answers netfs requests against a Store. It knows the
// operations and the errno mapping, and nothing about sockets, framing or
// the host filesystem.
package service

import (
	"context"
	"io/fs"
	"syscall"

	pb "mattmierzwinski.com/rio/tools/netfs/proto/netfspb"
)

// MaxIO bounds one READ or WRITE, and a LIST's default byte budget.
const MaxIO = 65536

// MaxPath is PATH_MAX: a longer path is refused before os.Root walks it.
const MaxPath = 4096

// Service dispatches requests to the handler for their operation. It is
// also the gRPC NetFS server: Call is the same dispatch.
type Service struct {
	pb.UnimplementedNetFSServer
	store    Store
	policy   Policy
	handlers map[pb.Op]Handler
}

// New builds a Service over store, bounded by policy.
func New(store Store, policy Policy) *Service {
	return &Service{store: store, policy: policy, handlers: map[pb.Op]Handler{
		pb.Op_OP_STAT:     statHandler{},
		pb.Op_OP_READ:     readHandler{},
		pb.Op_OP_LIST:     listHandler{},
		pb.Op_OP_WRITE:    writeHandler{},
		pb.Op_OP_MKDIR:    mkdirHandler{},
		pb.Op_OP_UNLINK:   unlinkHandler{},
		pb.Op_OP_TRUNCATE: truncateHandler{},
		pb.Op_OP_RENAME:   renameHandler{},
		pb.Op_OP_READLINK: readlinkHandler{},
		pb.Op_OP_CHMOD:    chmodHandler{},
	}}
}

// mutating are the operations a read-only policy refuses.
var mutating = map[pb.Op]bool{
	pb.Op_OP_WRITE: true, pb.Op_OP_MKDIR: true, pb.Op_OP_UNLINK: true,
	pb.Op_OP_TRUNCATE: true, pb.Op_OP_RENAME: true, pb.Op_OP_CHMOD: true,
}

// Answer runs req.
func (s *Service) Answer(req *pb.Request) *pb.Response {
	h, ok := s.handlers[req.GetOp()]
	if !ok {
		return failed(syscall.ENOSYS)
	}
	if len(req.GetPath()) > MaxPath || len(req.GetTo()) > MaxPath {
		return failed(syscall.ENAMETOOLONG)
	}
	if s.policy.ReadOnly && mutating[req.GetOp()] {
		return failed(syscall.EROFS)
	}
	return h.Handle(s.store, s.policy, req)
}

// Call is the gRPC face of Answer.
func (s *Service) Call(_ context.Context, req *pb.Request) (*pb.Response, error) {
	return s.Answer(req), nil
}

// failed is a response carrying only an errno.
func failed(e syscall.Errno) *pb.Response {
	return &pb.Response{Status: -int32(e)}
}

// result is the response for an operation that returns only an error.
func result(err error) *pb.Response {
	return &pb.Response{Status: errno(err)}
}

type statHandler struct{}

// Handle reports a file's status.
func (statHandler) Handle(s Store, _ Policy, req *pb.Request) *pb.Response {
	fi, err := s.Stat(clean(req.GetPath()))
	if err != nil {
		return result(err)
	}
	nlink := uint32(1)
	if fi.IsDir() {
		nlink = 2
	}
	return &pb.Response{Stat: &pb.Stat{Mode: modeOf(fi.Mode()), Nlink: nlink,
		Size: uint64(fi.Size()), Mtime: fi.ModTime().Unix()}}
}

type readHandler struct{}

// Handle reads up to MaxIO bytes at the offset.
func (readHandler) Handle(s Store, _ Policy, req *pb.Request) *pb.Response {
	off, ok := offsetOf(req.GetOffset())
	if !ok {
		return failed(syscall.EINVAL)
	}
	b, err := s.ReadAt(clean(req.GetPath()), off, min(int(req.GetLength()), MaxIO))
	if err != nil {
		return result(err)
	}
	return &pb.Response{Status: int32(len(b)), Data: b}
}

type listHandler struct{}

// Handle returns entries from index Offset on, within Length bytes of
// names (MaxIO when 0); Status is how many. A directory with more entries
// than the policy allows is refused rather than listed in full each call.
func (listHandler) Handle(s Store, p Policy, req *pb.Request) *pb.Response {
	entries, err := s.List(clean(req.GetPath()))
	if err != nil {
		return result(err)
	}
	if p.MaxEntries > 0 && len(entries) > p.MaxEntries {
		return failed(syscall.E2BIG)
	}
	room := int(req.GetLength())
	if room == 0 || room > MaxIO {
		room = MaxIO
	}
	resp := &pb.Response{}
	used := 0
	for i := req.GetOffset(); i < uint64(len(entries)); i++ {
		e := entries[i]
		if used+len(e.Name())+8 > room {
			break
		}
		used += len(e.Name()) + 8
		resp.Entries = append(resp.Entries, &pb.DirEntry{Name: e.Name(), Mode: modeOf(e.Type())})
	}
	resp.Status = int32(len(resp.Entries))
	return resp
}

type writeHandler struct{}

// Handle writes at the offset, within MaxIO and the policy's file size.
func (writeHandler) Handle(s Store, p Policy, req *pb.Request) *pb.Response {
	off, ok := offsetOf(req.GetOffset())
	if !ok || len(req.GetData()) > MaxIO {
		return failed(syscall.EINVAL)
	}
	if !withinFile(off, int64(len(req.GetData())), p.MaxFile) {
		return failed(syscall.EFBIG)
	}
	n, err := s.WriteAt(clean(req.GetPath()), off, req.GetData())
	if err != nil {
		return result(err)
	}
	return &pb.Response{Status: int32(n)}
}

type mkdirHandler struct{}

// Handle creates a directory and its parents.
func (mkdirHandler) Handle(s Store, _ Policy, req *pb.Request) *pb.Response {
	return result(s.MkdirAll(clean(req.GetPath())))
}

type unlinkHandler struct{}

// Handle removes a file or an empty directory.
func (unlinkHandler) Handle(s Store, _ Policy, req *pb.Request) *pb.Response {
	return result(s.Remove(clean(req.GetPath())))
}

type truncateHandler struct{}

// Handle sets a file's size, within the policy's file size.
func (truncateHandler) Handle(s Store, p Policy, req *pb.Request) *pb.Response {
	size, ok := offsetOf(req.GetOffset())
	if !ok {
		return failed(syscall.EINVAL)
	}
	if !withinFile(size, 0, p.MaxFile) {
		return failed(syscall.EFBIG)
	}
	return result(s.Truncate(clean(req.GetPath()), size))
}

type renameHandler struct{}

// Handle moves a file within the export.
func (renameHandler) Handle(s Store, _ Policy, req *pb.Request) *pb.Response {
	return result(s.Rename(clean(req.GetPath()), clean(req.GetTo())))
}

type readlinkHandler struct{}

// Handle returns a link's target in Data, its length in Status; EINVAL for
// a path that is not a link, as readlink(2) answers.
func (readlinkHandler) Handle(s Store, _ Policy, req *pb.Request) *pb.Response {
	target, err := s.Readlink(clean(req.GetPath()))
	if err != nil {
		return result(err)
	}
	return &pb.Response{Status: int32(len(target)), Data: []byte(target)}
}

type chmodHandler struct{}

// Handle sets a file's permission bits. Setuid, setgid and sticky are
// refused (EPERM), not dropped: a board client must not be able to make a
// setuid file owned by the account netfsd runs as on this workstation, and
// a bit asked for and silently not stored would be a lie.
func (chmodHandler) Handle(s Store, _ Policy, req *pb.Request) *pb.Response {
	if req.GetMode()&^uint32(fs.ModePerm) != 0 {
		return failed(syscall.EPERM)
	}
	return result(s.Chmod(clean(req.GetPath()), fs.FileMode(req.GetMode())))
}
