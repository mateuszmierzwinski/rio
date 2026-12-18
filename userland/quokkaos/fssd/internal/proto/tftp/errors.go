package tftp

import "errors"

// protoError is an error the client is told about, as a TFTP ERROR packet.
// Its message is fixed text: never a path, never an operating-system error.
type protoError struct {
	code uint16
	msg  string
}

// Error is the message sent to the client.
func (e *protoError) Error() string { return e.msg }

// The ERROR packets the server sends.
var (
	errMalformed  = &protoError{codeIllegal, "malformed request"}
	errBadMode    = &protoError{codeIllegal, "unsupported mode"}
	errReadOnly   = &protoError{codeAccess, "read-only server"}
	errNotFound   = &protoError{codeNotFound, "file not found"}
	errAccess     = &protoError{codeAccess, "access violation"}
	errServer     = &protoError{codeUndefined, "server error"}
	errBusy       = &protoError{codeUndefined, "server busy"}
	errUnknownTID = &protoError{codeUnknownTID, "unknown transfer ID"}
)

// Internal outcomes, never sent.
var (
	// errIgnore: a packet the listening socket drops without a reply.
	errIgnore = errors.New("tftp: packet ignored")
	// errTimeout: the peer did not answer in time.
	errTimeout = errors.New("tftp: peer did not answer")
	// errPeerAborted: the peer sent an ERROR, which ends a transfer.
	errPeerAborted = errors.New("tftp: peer ended the transfer")
)
