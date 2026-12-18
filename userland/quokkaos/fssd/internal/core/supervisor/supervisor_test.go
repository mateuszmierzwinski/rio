package supervisor

import (
	"context"
	"errors"
	"io"
	"log/slog"
	"strings"
	"sync"
	"sync/atomic"
	"syscall"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
)

// fakeLauncher counts opens and serves until cancelled (or quits early).
type fakeLauncher struct {
	opens   atomic.Int64
	openErr error
	quit    chan struct{} // closed: Serve returns on its own
	active  atomic.Int64
}

type fakeRunner struct{ l *fakeLauncher }

func (l *fakeLauncher) Open(config.ProtocolConfig) (Runner, error) {
	l.opens.Add(1)
	if l.openErr != nil {
		return nil, l.openErr
	}
	return fakeRunner{l}, nil
}

func (r fakeRunner) Serve(ctx context.Context) error {
	r.l.active.Add(1)
	defer r.l.active.Add(-1)
	select {
	case <-ctx.Done():
		return nil
	case <-r.l.quit:
		return io.ErrUnexpectedEOF
	}
}

func quietLog() *slog.Logger { return slog.New(slog.NewTextHandler(io.Discard, nil)) }

func settings(enabled bool, port int) map[shares.Protocol]config.ProtocolConfig {
	return map[shares.Protocol]config.ProtocolConfig{shares.FTP: {Enabled: enabled, Port: port}}
}

func waitFor(t *testing.T, cond func() bool) {
	t.Helper()
	for range 200 {
		if cond() {
			return
		}
		time.Sleep(5 * time.Millisecond)
	}
	t.Fatal("condition not reached")
}

func TestStartRestartStop(t *testing.T) {
	l := &fakeLauncher{quit: make(chan struct{})}
	s := New(context.Background(), map[shares.Protocol]Launcher{shares.FTP: l}, quietLog())
	s.Apply(settings(true, 2121))
	waitFor(t, func() bool { return l.active.Load() == 1 })
	if st := s.Status()[shares.FTP]; st.State != StateRunning || st.Port != 2121 {
		t.Fatalf("%+v", st)
	}
	s.Apply(settings(true, 2121))
	if l.opens.Load() != 1 {
		t.Fatal("unchanged settings restarted the server")
	}
	s.Apply(settings(true, 2122))
	waitFor(t, func() bool { return l.opens.Load() == 2 && l.active.Load() == 1 })
	s.Apply(settings(false, 2122))
	if l.active.Load() != 0 || s.Status()[shares.FTP].State != StateStopped {
		t.Fatal("disable did not stop")
	}
	s.Apply(settings(true, 2122))
	s.Stop()
	if l.active.Load() != 0 {
		t.Fatal("Stop left a server running")
	}
}

func TestOpenErrorReportedSanitizedAndRetried(t *testing.T) {
	l := &fakeLauncher{openErr: &wrapped{syscall.EADDRINUSE}}
	s := New(context.Background(), map[shares.Protocol]Launcher{shares.FTP: l}, quietLog())
	s.Apply(settings(true, 21))
	st := s.Status()[shares.FTP]
	if st.State != StateError || st.Error != textPortInUse || strings.Contains(st.Error, "secret") {
		t.Fatalf("%+v", st)
	}
	s.Apply(settings(true, 21))
	if l.opens.Load() != 2 {
		t.Fatal("failed server not retried")
	}
	s.Stop()
}

// wrapped is an error carrying a path an OS error would.
type wrapped struct{ errno syscall.Errno }

func (w *wrapped) Error() string { return "listen tcp /secret/path: " + w.errno.Error() }
func (w *wrapped) Unwrap() error { return w.errno }

func TestUnexpectedExitIsAnError(t *testing.T) {
	l := &fakeLauncher{quit: make(chan struct{})}
	s := New(context.Background(), map[shares.Protocol]Launcher{shares.FTP: l}, quietLog())
	s.Apply(settings(true, 21))
	close(l.quit)
	waitFor(t, func() bool { return s.Status()[shares.FTP].State == StateError })
	if s.Status()[shares.FTP].Error != textStopped {
		t.Fatal("text")
	}
	l.quit = make(chan struct{})
	s.Apply(settings(true, 21))
	waitFor(t, func() bool { return s.Status()[shares.FTP].State == StateRunning })
	s.Stop()
}

func TestConcurrentApplyAndStatus(t *testing.T) {
	l := &fakeLauncher{quit: make(chan struct{})}
	s := New(context.Background(), map[shares.Protocol]Launcher{shares.FTP: l, shares.S3: &fakeLauncher{quit: make(chan struct{})}}, quietLog())
	var wg sync.WaitGroup
	for i := range 20 {
		wg.Add(2)
		go func() { defer wg.Done(); s.Apply(settings(i%2 == 0, 2000+i)) }()
		go func() { defer wg.Done(); _ = s.Status() }()
	}
	wg.Wait()
	s.Stop()
	if l.active.Load() != 0 {
		t.Fatal("leak")
	}
}

func TestSanitize(t *testing.T) {
	cases := map[error]string{
		syscall.EADDRINUSE:    textPortInUse,
		syscall.EACCES:        textPermission,
		syscall.EADDRNOTAVAIL: textNoAddress,
		errors.New("/etc/x"):  textFailed,
	}
	for err, want := range cases {
		if got := Sanitize(err); got != want {
			t.Errorf("Sanitize(%v) = %q", err, got)
		}
	}
}

func BenchmarkSanitize(b *testing.B) {
	for b.Loop() {
		_ = Sanitize(syscall.EADDRINUSE)
	}
}
