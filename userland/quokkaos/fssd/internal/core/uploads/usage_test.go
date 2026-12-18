package uploads

import (
	"context"
	"errors"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// noUsage is a share whose filesystem cannot report its free space, as a
// netfs root on minikern cannot.
type noUsage struct{ fsys.Tree }

func (noUsage) Usage() (int64, int64, error) { return 0, 0, fsys.ErrIO }

type noUsageDir struct{ shares.Directory }

func (d noUsageDir) Open(ctx context.Context, who auth.Principal, p shares.Protocol, s string) (fsys.Tree, error) {
	t, err := d.Directory.Open(ctx, who, p, s)
	if err != nil {
		return nil, err
	}
	return noUsage{t}, nil
}

func TestUnknownFreeSpaceDoesNotRefuse(t *testing.T) {
	f := newFx(t)
	s, err := New(noUsageDir{f.dir}, f.j, &fakeClock{now: time.Unix(1_800_000_000, 0)}, DefaultPolicy())
	if err != nil {
		t.Fatal(err)
	}
	if _, err := s.Begin(ctx, alice, "media", "in/y.bin", 10); errors.Is(err, ErrNoSpace) || err != nil {
		t.Fatalf("refused with unknown free space: %v", err)
	}
}
