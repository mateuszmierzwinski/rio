package compose

import (
	"context"
	"log/slog"
	"sync"
	"time"
)

// sweepEvery is how often expired uploads and old reserved files are removed.
const sweepEvery = time.Hour

// Start mounts the drives marked to mount at start, starts the enabled
// protocols and the upload sweeper. The sweeper goroutine ends with ctx;
// the returned wait blocks until it has.
func Start(ctx context.Context, st *Stack, log *slog.Logger) (wait func()) {
	for _, err := range st.Drives.MountAtStart() {
		log.Warn("drive not mounted at start", "reason", err.Error())
	}
	st.Protocols.ApplyCurrent()
	var wg sync.WaitGroup
	wg.Add(1)
	go func() {
		defer wg.Done()
		sweep(ctx, st, log)
	}()
	return wg.Wait
}

// sweep discards expired uploads, then sweeps the reserved areas (staged
// files and S3 multipart parts left behind), every sweepEvery until ctx ends.
func sweep(ctx context.Context, st *Stack, log *slog.Logger) {
	t := time.NewTicker(sweepEvery)
	defer t.Stop()
	for {
		select {
		case <-ctx.Done():
			return
		case <-t.C:
			if n := st.Uploads.Sweep(ctx); n > 0 {
				log.Info("expired uploads discarded", "count", n)
			}
			if n := st.Janitor.Sweep(); n > 0 {
				log.Info("old reserved files removed", "count", n)
			}
		}
	}
}
