package sftp

import (
	"errors"
	"io"
	"io/fs"
)

// statusReply is a STATUS packet.
func statusReply(id, code uint32, msg string) []byte {
	b := &builder{}
	return b.byte(fxpStatus).uint32(id).uint32(code).string(msg).string("").framed()
}

// errorReply is the STATUS a failed operation answers with.
func errorReply(id uint32, err error) []byte {
	if err == nil {
		return statusReply(id, statusOK, "")
	}
	return statusReply(id, statusFor(err), messageFor(err))
}

// statusFor maps an error to its SFTP status code.
func statusFor(err error) uint32 {
	switch {
	case errors.Is(err, io.EOF):
		return statusEOF
	case errors.Is(err, fs.ErrNotExist):
		return statusNoSuchFile
	case errors.Is(err, fs.ErrPermission):
		return statusPermissionDenied
	case errors.Is(err, ErrBadPacket):
		return statusBadMessage
	case errors.Is(err, errOpUnsupported):
		return statusOpUnsupported
	}
	return statusFailure
}

// messageFor is the short text a STATUS carries (never file contents).
func messageFor(err error) string {
	switch statusFor(err) {
	case statusEOF:
		return "end of file"
	case statusNoSuchFile:
		return "no such file"
	case statusPermissionDenied:
		return "permission denied"
	case statusBadMessage:
		return "bad message"
	case statusOpUnsupported:
		return "operation unsupported"
	}
	return err.Error()
}

// handleReply is a HANDLE packet.
func handleReply(id uint32, handle string) []byte {
	b := &builder{}
	return b.byte(fxpHandle).uint32(id).string(handle).framed()
}

// dataReply is a DATA packet.
func dataReply(id uint32, data []byte) []byte {
	b := &builder{}
	return b.byte(fxpData).uint32(id).bytes(data).framed()
}

// attrsReply is an ATTRS packet.
func attrsReply(id uint32, a attributes) []byte {
	b := &builder{}
	return b.byte(fxpAttrs).uint32(id).attrs(a).framed()
}

// nameReply is a NAME packet.
func nameReply(id uint32, entries []nameEntry) []byte {
	b := (&builder{}).byte(fxpName).uint32(id).uint32(uint32(len(entries))) // #nosec G115 -- at most dirBatch
	for _, e := range entries {
		b.string(e.name).string(e.longName).attrs(e.attrs)
	}
	return b.framed()
}

// versionReply is the VERSION packet with the extensions this server offers.
func versionReply() []byte {
	b := (&builder{}).byte(fxpVersion).uint32(protocolVersion)
	return b.string(extPosixRename).string("1").string(extFsync).string("1").framed()
}
