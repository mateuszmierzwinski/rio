// Package e2e boots the board's real service scripts on the host: the
// scripts and conf.d make_root.sh installs, init's dependency tree and
// graph built from them, and each service started through openrc-run with
// the programs it would run recorded instead of run.
package e2e

import (
	"fmt"
	"io/fs"
	"os"
	"path/filepath"
	"sort"
	"strings"
	"sync"
	"syscall"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/osfs"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/rclinks"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/rcstate"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/shellos"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/deptree"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/graph"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/openrc"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/runlevel"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/port"
)

// boardEtc is where the board's scripts are in the test's runfiles.
const boardEtc = "../../../rootfs/etc"

// started is one program a script ran.
type started struct {
	argv []string
	env  []string
}

// recorder records programs instead of running them; every one succeeds.
type recorder struct {
	mu   sync.Mutex
	runs []started
}

func (r *recorder) Start(spec port.ProcSpec) (port.Process, error) {
	r.mu.Lock()
	defer r.mu.Unlock()
	r.runs = append(r.runs, started{argv: spec.Args, env: spec.Env})
	return done{}, nil
}
func (*recorder) Exec(port.ProcSpec) error          { return syscall.ENOSYS }
func (*recorder) Signal(int, syscall.Signal) error  { return syscall.ESRCH }
func (*recorder) Pid() int                          { return 1 }
func (*recorder) Pipe() (*os.File, *os.File, error) { return os.Pipe() }

type done struct{}

func (done) Pid() int  { return 100 }
func (done) Wait() int { return 0 }

// rootFS is the file system seen from inside the test's root: absolute
// paths the scripts name land under it, and the daemons appear in /sbin.
type rootFS struct {
	shellos.FS
	root string
}

func (r rootFS) at(p string) string {
	if strings.HasPrefix(p, r.root) {
		return p
	}
	return filepath.Join(r.root, p)
}

type executable struct{ fs.FileInfo }

func (executable) IsDir() bool       { return false }
func (executable) Mode() fs.FileMode { return 0o755 }

func (r rootFS) Stat(p string) (fs.FileInfo, error) {
	if strings.HasPrefix(p, "/sbin/") {
		return executable{}, nil
	}
	return r.FS.Stat(r.at(p))
}
func (r rootFS) Access(p string, mode uint32) bool {
	return strings.HasPrefix(p, "/sbin/") || r.FS.Access(r.at(p), mode)
}
func (r rootFS) ReadFile(p string) ([]byte, error) { return r.FS.ReadFile(r.at(p)) }

// checkpaths records checkpath's work instead of doing it.
type checkpaths struct {
	rcstate.Paths
	mu    sync.Mutex
	made  []string
	modes []fs.FileMode
}

func (c *checkpaths) Lstat(string) (fs.FileInfo, error) { return nil, fs.ErrNotExist }
func (c *checkpaths) Mkdir(p string, m fs.FileMode) error {
	c.mu.Lock()
	defer c.mu.Unlock()
	c.made, c.modes = append(c.made, p), append(c.modes, m)
	return nil
}
func (c *checkpaths) ParentOwner(string) (int, error) { return 0, nil }
func (c *checkpaths) Chmod(string, fs.FileMode) error { return nil }

type noSignals struct{}

func (noSignals) Notify(chan<- os.Signal, ...os.Signal) {}
func (noSignals) Ignore(...os.Signal)                   {}
func (noSignals) Reset(...os.Signal)                    {}

// board is a temporary root holding the board's /etc.
type board struct {
	t     *testing.T
	root  string
	procs *recorder
	paths *checkpaths
}

func newBoard(t *testing.T) *board {
	b := &board{t: t, root: t.TempDir(), procs: &recorder{}, paths: &checkpaths{}}
	b.copyEtc()
	b.mkfile("etc/ssh/ssh_host_ed25519_key")
	links := rclinks.Links{Root: b.layout()}
	levels := b.levels()
	for _, name := range b.services() {
		if err := links.Add(name, levelOf(levels, name)); err != nil {
			t.Fatal(err)
		}
	}
	return b
}

// levels reads etc/levels, the runlevel make_root.sh enables each script in.
func (b *board) levels() map[string]string {
	data, err := os.ReadFile(filepath.Join(boardEtc, "levels"))
	if err != nil {
		b.t.Fatalf("the board's levels file is not in the runfiles: %v", err)
	}
	out := map[string]string{}
	for _, line := range strings.Split(string(data), "\n") {
		if f := strings.Fields(line); len(f) == 2 && !strings.HasPrefix(f[0], "#") {
			out[f[0]] = f[1]
		}
	}
	return out
}

// levelOf is a script's runlevel: as etc/levels says, default when it is not named.
func levelOf(levels map[string]string, name string) string {
	if lv, ok := levels[name]; ok {
		return lv
	}
	return "default"
}

// copyEtc copies the board's init.d and conf.d into the root.
func (b *board) copyEtc() {
	for _, dir := range []string{"init.d", "conf.d"} {
		entries, err := os.ReadDir(filepath.Join(boardEtc, dir))
		if err != nil {
			b.t.Fatalf("the board's scripts are not in the runfiles: %v", err)
		}
		for _, e := range entries {
			data, err := os.ReadFile(filepath.Join(boardEtc, dir, e.Name())) // #nosec G304 -- a test fixture
			if err != nil {
				b.t.Fatal(err)
			}
			b.write(filepath.Join("etc", dir, e.Name()), data, 0o755)
		}
	}
}

func (b *board) write(rel string, data []byte, mode fs.FileMode) {
	p := filepath.Join(b.root, rel)
	if err := os.MkdirAll(filepath.Dir(p), 0o755); err != nil {
		b.t.Fatal(err)
	}
	if err := os.WriteFile(p, data, mode); err != nil {
		b.t.Fatal(err)
	}
}

func (b *board) mkfile(rel string) { b.write(rel, nil, 0o600) }

func (b *board) layout() runlevel.Root {
	return runlevel.Root{InitD: filepath.Join(b.root, "etc/init.d"), ConfD: filepath.Join(b.root, "etc/conf.d"),
		Runlevels: filepath.Join(b.root, "etc/runlevels")}
}

func (b *board) services() []string {
	found, _ := runlevel.Discover(osfs.Files{}, b.layout())
	var names []string
	for n := range found {
		names = append(names, n)
	}
	sort.Strings(names)
	return names
}

// config is openrc-run's configuration for one script in the root.
func (b *board) config(name string) openrc.Config {
	return openrc.Config{Root: b.root, Script: filepath.Join(b.root, "etc/init.d", name), Environ: []string{"TERM=linux"},
		Stdin: strings.NewReader(""), Stdout: &strings.Builder{}, Stderr: &strings.Builder{},
		Procs: b.procs, FS: rootFS{root: b.root}, Signals: noSignals{}, Now: time.Now, Sleep: func(time.Duration) {},
		State: rcstate.Dir{Path: filepath.Join(b.root, "run/openrc")}, Paths: b.paths}
}

// Depend implements deptree.Evaluator over the root.
func (b *board) Depend(script string) (openrc.Deps, error) {
	return openrc.Depend(b.config(filepath.Base(script)))
}

func TestTheBoardBootsOnScripts(t *testing.T) {
	b := newBoard(t)
	// areas (plan X1.4) loads the named shared areas' policy (areactl) in boot,
	// before any service that maps one: displayd, the desktop, and soundd, the
	// sound server.
	// network (2026-12-24) puts a manual address chosen in System Settings in
	// place of the kernel's DHCP one; it needs nothing started before it.
	// bluetoothd is in default since 2026-12-30 (plan P1.8: the panel shows a
	// Bluetooth icon when a dongle is there, which needs the service running);
	// it waits for nothing and nothing waits for it.
	// padd, the pad service, is in default since 2026-12-30 (plan K10.13): it
	// needs areas, whose pad area it writes.
	// wifid is in default since 2026-12-31 (plan K10.6): it waits for nothing
	// and nothing waits for it.
	// gcupsd, printing, is in default since 2026-12-31 (plan E5.7): it waits
	// for nothing and nothing waits for it.
	// timesyncd is in default since 2026-12-23: the boot no longer waits for
	// the network's clock (Matt: the logo stayed for minutes).
	if got := strings.Join(b.services(), " "); got != "areas binnacle bluetoothd displayd gcupsd hostname network padd portald qmcd soundd sshd statsd timesyncd wifid" {
		t.Fatalf("services %s", got)
	}
	boot, def := b.startOrder("boot"), b.startOrder("default")
	if fmt.Sprint(boot) != "[[areas hostname]]" || fmt.Sprint(def) != "[[areas bluetoothd network qmcd sshd statsd timesyncd wifid] [binnacle displayd padd soundd] [gcupsd portald]]" {
		t.Fatalf("start order: boot %v, default %v", boot, def)
	}
	for _, levels := range [][][]string{boot, def} {
		b.startAll(levels)
	}
	b.checkCommands(t)
	if len(b.paths.made) != 1 || b.paths.made[0] != "/var/lib/binnacle" || b.paths.modes[0] != 0o700 {
		t.Fatalf("checkpath %v %v", b.paths.made, b.paths.modes)
	}
}

// startOrder is a runlevel's graph, level by level, as init builds it.
func (b *board) startOrder(lv string) [][]string {
	enabled, broken := runlevel.Enabled(osfs.Files{}, b.layout(), lv)
	if len(broken) != 0 {
		b.t.Fatalf("%s: broken links %v", lv, broken)
	}
	tree := deptree.Tree{Files: osfs.Files{}, Eval: b, Layout: deptree.Layout{InitD: b.layout().InitD,
		ConfD: b.layout().ConfD, Conf: filepath.Join(b.root, "etc/rc.conf"), Cache: filepath.Join(b.root, "run/openrc/deptree.json")}}
	res, errs := tree.Load(b.services())
	if len(errs) != 0 {
		b.t.Fatal(errs)
	}
	return graph.Build(res.Files, runlevel.Masked(osfs.Files{}, b.layout()), enabled).Levels()
}

// startAll starts each service through openrc-run, level by level.
func (b *board) startAll(levels [][]string) {
	for _, level := range levels {
		for _, name := range level {
			if code := openrc.Run(withArgs(b.config(name), "start")); code != 0 {
				b.t.Fatalf("%s did not start: %d", name, code)
			}
		}
	}
}

// withArgs sets the command openrc-run is given.
func withArgs(c openrc.Config, args ...string) openrc.Config {
	c.Args = args
	return c
}

// checkCommands asserts each supervise-daemon command line and environment.
func (b *board) checkCommands(t *testing.T) {
	pid := func(n string) string { return "--pidfile " + b.root + "/run/supervise-" + n + ".pid " }
	want := map[string]string{
		"qmcd":        "supervise-daemon qmcd --start " + pid("qmcd") + "--respawn-policy always --respawn-delay 500ms..5s --respawn-max 10 --respawn-period 60s -- /bin/qmcd -addr :9910",
		"sshd":        "supervise-daemon sshd --start " + pid("sshd") + "--respawn-policy always --respawn-delay 1s..10s --respawn-max 5 --respawn-period 60s -- /sbin/sshd -addr :22",
		"statsd":      "supervise-daemon statsd --start " + pid("statsd") + "--respawn-policy always --respawn-delay 500ms..5s --respawn-max 10 --respawn-period 60s -- /bin/statsd -addr :8088",
		"bluetoothd":  "supervise-daemon bluetoothd --start " + pid("bluetoothd") + "--respawn-policy always --respawn-delay 2s..30s --respawn-max 5 --respawn-period 120s -- /sbin/bluetoothd",
		"timesyncd":   "supervise-daemon timesyncd --start " + pid("timesyncd") + "--respawn-policy always --respawn-delay 1s..10s --respawn-max 5 --respawn-period 60s -- /sbin/timesyncd -retry 2s",
		"soundd":      "supervise-daemon soundd --start " + pid("soundd") + "--respawn-policy always --respawn-delay 1s..10s --respawn-max 5 --respawn-period 60s -- /sbin/soundd -x -D",
		"displayd":    "supervise-daemon displayd --start " + pid("displayd") + "--respawn-policy always --respawn-delay 1s..10s --respawn-max 5 --respawn-period 60s -- /sbin/displayd -g",
		"binnacle":    "supervise-daemon binnacle --start " + pid("binnacle") + "--respawn-policy always --respawn-delay 1s..10s --respawn-max 5 --respawn-period 60s -- /bin/binnacle -quiet -data /var/lib/binnacle -journal-mode delete -http-addr :8131 -grpc-addr :8132",
		"padd":        "supervise-daemon padd --start " + pid("padd") + "--respawn-policy always --respawn-delay 1s..10s --respawn-max 5 --respawn-period 60s -- /sbin/rio-padd",
		"wifid":       "supervise-daemon wifid --start " + pid("wifid") + "--respawn-policy always --respawn-delay 2s..30s --respawn-max 5 --respawn-period 120s -- /sbin/wifid -service",
		"gcupsd":      "supervise-daemon gcupsd --start " + pid("gcupsd") + "--respawn-policy always --respawn-delay 2s..30s --respawn-max 5 --respawn-period 120s -- /sbin/gcupsd",
		"portald":     "supervise-daemon portald --start " + pid("portald") + "--respawn-policy always --respawn-delay 2s..30s --respawn-max 5 --respawn-period 120s -- /sbin/portald",
		"hostname":    "hostname -F /etc/hostname",
		"areactl":     "areactl -dir /etc/rio/areas.d",
		"rio-network": "rio-network boot",
	}
	if len(b.procs.runs) != 15 {
		t.Fatalf("%d programs ran", len(b.procs.runs))
	}
	for _, r := range b.procs.runs {
		name := serviceOf(r.argv)
		if got := strings.Join(r.argv, " "); got != want[name] {
			t.Errorf("%s\n got %s\nwant %s", name, got, want[name])
		}
		b.checkEnv(t, scriptOf(name), r.env)
	}
}

// checkEnv asserts the variables the service's process would get.
func (b *board) checkEnv(t *testing.T, name string, env []string) {
	all := "\n" + strings.Join(env, "\n") + "\n"
	must := []string{"RC_SVCNAME=" + name, "PATH=/sbin:/bin:/usr/sbin:/usr/bin", "TERM=linux"}
	if name == "binnacle" {
		must = append(must, "TMPDIR=/tmp", "HOME=/root", "BINNACLE_DATA=/var/lib/binnacle", "BINNACLE_HTTP=:8131")
	}
	for _, m := range must {
		if !strings.Contains(all, "\n"+m+"\n") {
			t.Errorf("%s: environment lacks %s", name, m)
		}
	}
	for _, leak := range []string{"command=", "command_args=", "respawn_policy="} {
		if strings.Contains(all, "\n"+leak) {
			t.Errorf("%s: a script variable reached the environment: %s", name, leak)
		}
	}
}

// serviceOf is the service a recorded program ran for: the name
// supervise-daemon was given, or the program itself for a script that runs
// one directly (hostname's start()).
// programScripts names the script a one-shot program runs for, where the two
// names differ (a supervised service's program is named by its script).
var programScripts = map[string]string{"areactl": "areas", "rio-network": "network"}

// scriptOf is the script that ran a program.
func scriptOf(program string) string {
	if s, ok := programScripts[program]; ok {
		return s
	}
	return program
}

func serviceOf(argv []string) string {
	if filepath.Base(argv[0]) == "supervise-daemon" {
		return argv[1]
	}
	return filepath.Base(argv[0])
}
