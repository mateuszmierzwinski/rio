package compose

import (
	"context"
	"errors"
	"io"
	"log/slog"
	"net/http"
	"net/http/httptest"
	"os"
	"path/filepath"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/drives"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/supervisor"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/web"
)

type noVolumes struct{}

func (noVolumes) List() ([]drives.Volume, error)          { return nil, nil }
func (noVolumes) Mount(drives.Volume, string, bool) error { return drives.ErrHostMode }
func (noVolumes) Unmount(string) error                    { return drives.ErrHostMode }

type noPlugins struct{}

func (noPlugins) Launchers(shares.Directory, auth.Authenticator, *slog.Logger) map[shares.Protocol]supervisor.Launcher {
	return map[shares.Protocol]supervisor.Launcher{}
}

func TestBuildAndStart(t *testing.T) {
	dir := filepath.Join(t.TempDir(), "state")
	log := slog.New(slog.NewTextHandler(io.Discard, nil))
	ctx, cancel := context.WithCancel(context.Background())
	st, err := Build(ctx, Options{StateDir: dir, Volumes: noVolumes{}, VolumesRoot: "/volumes", PanelPort: 8070,
		Plugins: noPlugins{}, Web: web.FS(), Log: log, MaxPut: 1 << 30})
	if err != nil {
		t.Fatal(err)
	}
	wait := Start(ctx, st, log)
	rec := httptest.NewRecorder()
	st.Handler.ServeHTTP(rec, httptest.NewRequest(http.MethodGet, "/healthz", nil))
	if rec.Code != http.StatusOK {
		t.Fatalf("healthz %d", rec.Code)
	}
	cancel()
	wait()
	st.Supervisor.Stop()
	if fi, err := os.Stat(filepath.Join(dir, keyFileName)); err != nil || fi.Mode().Perm() != 0o600 {
		t.Fatal("sealing key not created 0600")
	}
}

func TestBuildFailsOnBadStateDir(t *testing.T) {
	f := filepath.Join(t.TempDir(), "file")
	_ = os.WriteFile(f, nil, 0o600)
	if _, err := Build(context.Background(), Options{StateDir: filepath.Join(f, "x"), Volumes: noVolumes{}, Plugins: noPlugins{}, Web: web.FS(),
		Log: slog.New(slog.NewTextHandler(io.Discard, nil))}); err == nil {
		t.Fatal("bad state dir accepted")
	}
}

func TestBuildErrorWrapsBothSentinelAndCause(t *testing.T) {
	cause := errors.New("disk on fire")
	err := buildError(cause)
	if !errors.Is(err, ErrBuild) || !errors.Is(err, cause) {
		t.Fatalf("buildError(%v) = %v: want both ErrBuild and the cause", cause, err)
	}
}
