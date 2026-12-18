// Package uploads is the panel's resumable chunked uploads: an upload is
// begun with its share, path and size, receives fixed-size chunks in any
// order (a chunk may be sent again), and is committed into place once every
// byte has arrived. The bytes live in the share's reserved area
// (fsys.Tree.Stage); what has arrived is journalled, so an upload survives a
// restart of fssd as well as a dropped connection.
package uploads

import (
	"context"
	"io"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
)

// Journal persists the uploads in progress (adapters/store).
type Journal interface {
	Load() ([]Record, error)
	Save(records []Record) error
}

// Clock is the time uploads expire by.
type Clock interface {
	Now() time.Time
}

// Service is the chunked uploads. Every call names the caller: an upload is
// bound to the user who began it, and anybody else is told it does not exist.
type Service interface {
	Begin(ctx context.Context, who auth.Principal, share, path string, size int64) (Status, error)
	// Put stores one chunk: bytes [start, end] of an upload of total bytes.
	Put(ctx context.Context, who auth.Principal, id string, start, end, total int64, body io.Reader) (Status, error)
	Status(who auth.Principal, id string) (Status, error)
	Complete(ctx context.Context, who auth.Principal, id string) error
	Abort(ctx context.Context, who auth.Principal, id string) error
	// Sweep discards uploads older than the expiry and answers how many.
	Sweep(ctx context.Context) int
}
