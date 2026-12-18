// Package stack runs the real fssd panel for black-box tests: the shipped
// composition (internal/compose) over a state directory and a "drive" in
// t.TempDir(), served by a real HTTP server with the panel's timeouts.
package stack

import (
	"bytes"
	"context"
	"encoding/json"
	"io"
	"log/slog"
	"net/http"
	"net/http/cookiejar"
	"net/http/httptest"
	"os"
	"path/filepath"
	"testing"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/compose"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/drives"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/supervisor"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/web"
)

// DriveID is the test drive's ID.
const DriveID = "test-drive-uuid"

// testDrive is one mounted xfs drive at a temporary directory.
type testDrive struct{ dir string }

func (d testDrive) List() ([]drives.Volume, error) {
	return []drives.Volume{
		{Name: "mmcblk1p1", FSType: "vfat", Label: "BOOT", UUID: "boot-uuid", MountPoint: "/boot", Boot: true},
		{Name: "nvme0n1p1", FSType: "xfs", Label: "DATA", UUID: DriveID, MountPoint: d.dir},
	}, nil
}
func (testDrive) Mount(drives.Volume, string, bool) error { return drives.ErrHostMode }
func (testDrive) Unmount(string) error                    { return drives.ErrHostMode }

// noProtocols plugs no protocol server in: the suites test the panel.
type noProtocols struct{}

func (noProtocols) Launchers(shares.Directory, auth.Authenticator, *slog.Logger) map[shares.Protocol]supervisor.Launcher {
	return map[shares.Protocol]supervisor.Launcher{}
}

// Stack is a running panel.
type Stack struct {
	T     *testing.T
	URL   string
	Data  string // the drive's directory
	State string
	Logs  *bytes.Buffer // everything fssd logged
	srv   *httptest.Server
}

// New starts a panel; it stops with the test.
func New(t *testing.T) *Stack {
	t.Helper()
	root := t.TempDir()
	data, state := filepath.Join(root, "data"), filepath.Join(root, "state")
	if err := os.MkdirAll(data, 0o750); err != nil {
		t.Fatal(err)
	}
	logs := &bytes.Buffer{}
	log := slog.New(slog.NewTextHandler(&lockedWriter{w: logs}, nil))
	ctx, cancel := context.WithCancel(context.Background())
	st, err := compose.Build(ctx, compose.Options{StateDir: state, Volumes: testDrive{dir: data}, VolumesRoot: "/volumes",
		PanelPort: 8070, Plugins: noProtocols{}, Web: web.FS(), Log: log, MaxPut: 1 << 30})
	if err != nil {
		t.Fatal(err)
	}
	wait := compose.Start(ctx, st, log)
	srv := httptest.NewUnstartedServer(st.Handler)
	srv.Config = compose.PanelServer(st.Handler)
	srv.Start()
	t.Cleanup(func() { srv.Close(); cancel(); wait(); st.Supervisor.Stop() })
	return &Stack{T: t, URL: srv.URL, Data: data, State: state, Logs: logs, srv: srv}
}

// Client is one browser: its own cookie jar.
type Client struct {
	s  *Stack
	HC *http.Client
}

// Client is a new browser.
func (s *Stack) Client() *Client {
	jar, _ := cookiejar.New(nil)
	return &Client{s: s, HC: &http.Client{Jar: jar, CheckRedirect: func(*http.Request, []*http.Request) error { return http.ErrUseLastResponse }}}
}

// Request sends method path with headers and body; X-FSSD is set unless
// headers say otherwise (set it to "" to omit it). It answers the response
// and its whole body.
func (c *Client) Request(method, path string, headers map[string]string, body io.Reader) (*http.Response, []byte) {
	c.s.T.Helper()
	req, err := http.NewRequest(method, c.s.URL+path, body)
	if err != nil {
		c.s.T.Fatal(err)
	}
	req.Header.Set("X-FSSD", "1")
	for k, v := range headers {
		if v == "" {
			req.Header.Del(k)
			continue
		}
		req.Header.Set(k, v)
	}
	resp, err := c.HC.Do(req)
	if err != nil {
		c.s.T.Fatal(err)
	}
	defer func() { _ = resp.Body.Close() }()
	b, _ := io.ReadAll(resp.Body)
	return resp, b
}

// JSON sends a JSON body (nil for none) and decodes the answer into out
// (nil to ignore), answering the status.
func (c *Client) JSON(method, path string, in, out any) int {
	c.s.T.Helper()
	var body io.Reader
	if in != nil {
		b, _ := json.Marshal(in)
		body = bytes.NewReader(b)
	}
	resp, raw := c.Request(method, path, map[string]string{"Content-Type": "application/json"}, body)
	if out != nil {
		_ = json.Unmarshal(raw, out)
	}
	return resp.StatusCode
}

// Cookie is the client's session cookie value ("" for none).
func (c *Client) Cookie() string {
	req, _ := http.NewRequest(http.MethodGet, c.s.URL, nil)
	for _, k := range c.HC.Jar.Cookies(req.URL) {
		if k.Name == "fssd_session" {
			return k.Value
		}
	}
	return ""
}
