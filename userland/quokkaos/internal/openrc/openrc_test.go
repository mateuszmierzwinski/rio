package openrc

import (
	"io/fs"
	"os"
	"path/filepath"
	"strings"
	"sync"
	"syscall"
	"testing"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/shellos"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/port"
)

// ran is one program a script ran.
type ran struct {
	argv []string
	env  []string
}

// fakeProcs records the programs run and answers with a status per name.
type fakeProcs struct {
	mu     sync.Mutex
	runs   []ran
	status map[string]int
	alive  map[int]bool
}

func (f *fakeProcs) Start(spec port.ProcSpec) (port.Process, error) {
	f.mu.Lock()
	defer f.mu.Unlock()
	f.runs = append(f.runs, ran{argv: spec.Args, env: spec.Env})
	return fakeProcess{code: f.status[filepath.Base(spec.Path)]}, nil
}
func (*fakeProcs) Exec(port.ProcSpec) error { return syscall.ENOSYS }
func (f *fakeProcs) Signal(pid int, _ syscall.Signal) error {
	if f.alive[pid] {
		return nil
	}
	return syscall.ESRCH
}
func (*fakeProcs) Pid() int                          { return 4242 }
func (*fakeProcs) Pipe() (*os.File, *os.File, error) { return os.Pipe() }

// last is the argv of the last program run.
func (f *fakeProcs) last() []string {
	f.mu.Lock()
	defer f.mu.Unlock()
	if len(f.runs) == 0 {
		return nil
	}
	return f.runs[len(f.runs)-1].argv
}

type fakeProcess struct{ code int }

func (fakeProcess) Pid() int    { return 777 }
func (p fakeProcess) Wait() int { return p.code }

// helperFS is the real file system, except that the daemon programs
// appear installed in /sbin.
type helperFS struct{ shellos.FS }

// fakeExec is the FileInfo of a pretend executable.
type fakeExec struct{ fs.FileInfo }

func (fakeExec) IsDir() bool       { return false }
func (fakeExec) Mode() fs.FileMode { return 0o755 }

func (h helperFS) Stat(p string) (fs.FileInfo, error) {
	if p == "/sbin/supervise-daemon" || p == "/sbin/start-stop-daemon" {
		return fakeExec{}, nil
	}
	return h.FS.Stat(p)
}
func (h helperFS) Access(p string, mode uint32) bool {
	return p == "/sbin/supervise-daemon" || p == "/sbin/start-stop-daemon" || h.FS.Access(p, mode)
}

// noSignals touches no signal disposition.
type noSignals struct{}

func (noSignals) Notify(chan<- os.Signal, ...os.Signal) {}
func (noSignals) Ignore(...os.Signal)                   {}
func (noSignals) Reset(...os.Signal)                    {}

// okProber says everything is ready.
type okProber struct{}

func (okProber) DialTCP(string) bool    { return true }
func (okProber) FileExists(string) bool { return true }

// tree is a temporary root with init.d and conf.d.
type tree struct {
	t     *testing.T
	root  string
	procs *fakeProcs
	state *memStore
}

func newTree(t *testing.T) *tree {
	root := t.TempDir()
	for _, d := range []string{"etc/init.d", "etc/conf.d", "run/openrc"} {
		if err := os.MkdirAll(filepath.Join(root, d), 0o755); err != nil {
			t.Fatal(err)
		}
	}
	return &tree{t: t, root: root, procs: &fakeProcs{status: map[string]int{}, alive: map[int]bool{}}, state: newMemStore()}
}

// write puts a file in the tree.
func (tr *tree) write(rel, content string) string {
	p := filepath.Join(tr.root, rel)
	if err := os.WriteFile(p, []byte(content), 0o644); err != nil {
		tr.t.Fatal(err)
	}
	return p
}

// run runs openrc-run on a script in the tree.
func (tr *tree) run(name string, environ []string, args ...string) (string, string, int) {
	var out, errOut strings.Builder
	code := Run(Config{
		Root: tr.root, Script: filepath.Join(tr.root, "etc/init.d", name), Args: args, Environ: environ,
		Stdin: strings.NewReader(""), Stdout: &out, Stderr: &errOut,
		Procs: tr.procs, FS: helperFS{}, Signals: noSignals{}, Prober: okProber{},
		Now: time.Now, Sleep: func(time.Duration) {}, State: tr.state,
	})
	return out.String(), errOut.String(), code
}

const binnacleScript = `#!/sbin/openrc-run
description="Binnacle"
command=/usr/bin/binnacle
command_args="-addr :${BINNACLE_PORT:-8080} -title 'Quokka board' ${BINNACLE_ARGS}"
command_user=binnacle
ready_tcp=":${BINNACLE_PORT:-8080}"
respawn_delay=1s..30s
depend() { need net; }
`

func TestDefaultStartRunsSuperviseDaemonWithConfdExported(t *testing.T) {
	tr := newTree(t)
	tr.write("etc/init.d/binnacle", binnacleScript)
	tr.write("etc/conf.d/binnacle", "BINNACLE_PORT=8131\nBINNACLE_ARGS='-v'\nGOMAXPROCS=1\n")
	tr.write("etc/rc.conf", "rc_parallel=yes\n")
	out, errOut, code := tr.run("binnacle", []string{"SECRET=x", "TERM=vt100"}, "start")
	if code != 0 || !strings.Contains(out, " * Starting binnacle ...") || !strings.Contains(out, "[ ok ]") {
		t.Fatalf("code %d out %q err %q", code, out, errOut)
	}
	want := "supervise-daemon binnacle --start --pidfile " + tr.root + "/run/supervise-binnacle.pid --user binnacle --ready-tcp :8131 --respawn-delay 1s..30s -- /usr/bin/binnacle -addr :8131 -title Quokka board -v"
	if got := strings.Join(tr.procs.last(), " "); got != want {
		t.Fatalf("argv\n got %s\nwant %s", got, want)
	}
	env := strings.Join(tr.procs.runs[0].env, "\n")
	for _, must := range []string{"BINNACLE_PORT=8131", "GOMAXPROCS=1", "RC_SVCNAME=binnacle", "TERM=vt100"} {
		if !strings.Contains(env, must) {
			t.Errorf("environment lacks %s:\n%s", must, env)
		}
	}
	for _, mustNot := range []string{"SECRET", "rc_parallel", "command_user", "command="} {
		if strings.Contains(env, mustNot) {
			t.Errorf("environment leaks %s:\n%s", mustNot, env)
		}
	}
	if _, _, code := tr.run("binnacle", nil, "start"); code != 0 || len(tr.procs.runs) != 1 {
		t.Fatalf("a started service started again: %d runs", len(tr.procs.runs))
	}
}

func TestHooksStateAndStop(t *testing.T) {
	tr := newTree(t)
	tr.write("etc/init.d/svc", `#!/sbin/openrc-run
start_pre() { echo pre; }
start() { echo own-start; service_set_value port 9100; }
start_post() { echo "post $(service_get_value port)"; }
stop() { echo own-stop; }
stop_post() { echo stop-post; }
`)
	out, _, code := tr.run("svc", nil, "start")
	if code != 0 || out != "pre\nown-start\npost 9100\n" {
		t.Fatalf("start: %d %q", code, out)
	}
	if st := tr.state.StateOf("svc"); st != Started {
		t.Fatalf("state %s", st)
	}
	out, _, code = tr.run("svc", nil, "restart")
	if code != 0 || out != "own-stop\nstop-post\npre\nown-start\npost 9100\n" {
		t.Fatalf("restart: %d %q", code, out)
	}
	tr.run("svc", nil, "stop")
	if out, _, _ := tr.run("svc", nil, "stop"); !strings.Contains(out, "already stopped") {
		t.Fatalf("second stop: %q", out)
	}
}

func TestAFailingStartIsMarkedFailed(t *testing.T) {
	tr := newTree(t)
	tr.write("etc/init.d/bad", "start_pre() { return 3; }\nstart() { echo never; }\n")
	out, _, code := tr.run("bad", nil, "start")
	if code == 0 || strings.Contains(out, "never") {
		t.Fatalf("code %d out %q", code, out)
	}
	if st := tr.state.StateOf("bad"); st != FailedSt {
		t.Fatalf("state %s", st)
	}
}

func TestRequiredFilesAndCommandlessDefaults(t *testing.T) {
	tr := newTree(t)
	tr.write("etc/init.d/req", "command=/bin/true\nrequired_files=\"/nonexistent-q\"\nrequired_dirs=\"/\"\n")
	if _, errOut, code := tr.run("req", nil, "start"); code == 0 || !strings.Contains(errOut, "/nonexistent-q is missing") {
		t.Fatalf("code %d err %q", code, errOut)
	}
	tr.write("etc/init.d/nocmd", "description=x\n")
	if _, errOut, code := tr.run("nocmd", nil, "start"); code == 0 || !strings.Contains(errOut, "neither start() nor command") {
		t.Fatalf("code %d err %q", code, errOut)
	}
}

func TestStatusCodesComeFromTheSupervisor(t *testing.T) {
	tr := newTree(t)
	tr.write("etc/init.d/svc", "command=/bin/x\n")
	for code, word := range map[int]string{0: "started", 3: "stopped", 32: "crashed"} {
		tr.procs.status["supervise-daemon"] = code
		if out, _, got := tr.run("svc", nil, "status"); got != code || out != " * status: "+word+"\n" {
			t.Errorf("supervisor %d: got %d %q", code, got, out)
		}
	}
}

func TestExtraCommandsAndDescribe(t *testing.T) {
	tr := newTree(t)
	tr.write("etc/init.d/svc", `description="A service"
extra_commands="checkconfig"
extra_started_commands="reload"
description_checkconfig="Check the configuration"
checkconfig() { echo config-ok; }
reload() { echo reloaded; }
start() { :; }
`)
	if out, _, code := tr.run("svc", nil, "checkconfig"); code != 0 || out != "config-ok\n" {
		t.Fatalf("checkconfig: %d %q", code, out)
	}
	if _, errOut, code := tr.run("svc", nil, "reload"); code == 0 || !strings.Contains(errOut, "has not been started") {
		t.Fatalf("reload while stopped: %d %q", code, errOut)
	}
	tr.run("svc", nil, "start")
	if out, _, code := tr.run("svc", nil, "reload"); code != 0 || out != "reloaded\n" {
		t.Fatalf("reload: %d %q", code, out)
	}
	if _, errOut, code := tr.run("svc", nil, "bogus"); code == 0 || !strings.Contains(errOut, "Usage: svc") {
		t.Fatalf("bogus: %d %q", code, errOut)
	}
	out, _, _ := tr.run("svc", nil, "describe")
	if out != " * A service\n * checkconfig: Check the configuration\n * reload: \n" {
		t.Fatalf("describe: %q", out)
	}
}

func TestInstancesReadBothConfdFiles(t *testing.T) {
	tr := newTree(t)
	tr.write("etc/init.d/net.eth0", "start() { echo \"$RC_SVCNAME $RC_INSTANCE $mtu $dhcp\"; }\n")
	tr.write("etc/conf.d/net", "mtu=1500\ndhcp=yes\n")
	tr.write("etc/conf.d/net.eth0", "mtu=9000\n")
	if out, _, code := tr.run("net.eth0", nil, "start"); code != 0 || out != "net.eth0 eth0 9000 yes\n" {
		t.Fatalf("%d %q", code, out)
	}
}

func TestStartStopDaemonSupervisor(t *testing.T) {
	tr := newTree(t)
	tr.write("etc/init.d/svc", "supervisor=start-stop-daemon\ncommand=/usr/bin/d\ncommand_args='-x \"a b\"'\ncommand_background=yes\npidfile=/run/d.pid\nretry=TERM/5/KILL/2\n")
	if _, _, code := tr.run("svc", nil, "start"); code != 0 {
		t.Fatal("start")
	}
	want := "start-stop-daemon --start --pidfile /run/d.pid --exec /usr/bin/d --background --make-pidfile -- /usr/bin/d -x a b"
	if got := strings.Join(tr.procs.last(), " "); got != want {
		t.Fatalf("got  %s\nwant %s", got, want)
	}
	tr.run("svc", nil, "stop")
	if got := strings.Join(tr.procs.last(), " "); got != "start-stop-daemon --stop --pidfile /run/d.pid --retry TERM/5/KILL/2 --exec /usr/bin/d" {
		t.Fatalf("stop: %s", got)
	}
	tr.write("etc/init.d/nopid", "supervisor=start-stop-daemon\ncommand=/usr/bin/d\ncommand_background=yes\n")
	if _, errOut, code := tr.run("nopid", nil, "start"); code == 0 || !strings.Contains(errOut, "needs a pidfile") {
		t.Fatalf("no pidfile: %d %q", code, errOut)
	}
}

func TestPidfileStatus(t *testing.T) {
	tr := newTree(t)
	pid := tr.write("run/d.pid", "1234\n")
	tr.write("etc/init.d/svc", "supervisor=start-stop-daemon\ncommand=/usr/bin/d\npidfile="+pid+"\n")
	tr.procs.alive[1234] = true
	if _, _, code := tr.run("svc", nil, "status"); code != StatusStarted {
		t.Fatalf("alive: %d", code)
	}
	tr.procs.alive[1234] = false
	if _, _, code := tr.run("svc", nil, "status"); code != StatusCrashed {
		t.Fatalf("dead: %d", code)
	}
	tr.write("run/d.pid", "1\n")
	if _, _, code := tr.run("svc", nil, "status"); code != StatusStopped {
		t.Fatalf("pid 1 accepted: %d", code)
	}
}

func TestMessageHelpers(t *testing.T) {
	tr := newTree(t)
	tr.write("etc/init.d/svc", `start() {
	einfo hello; ewarn careful; eerror broken
	ebegin "Doing it"; eend 0; ebegin "Failing"; eend 1 "it failed"; echo "eend gave $?"
	veinfo hidden; EINFO_VERBOSE=yes; veinfo shown
	yesno YES && echo y1; yesno off || echo n1; flag=on; yesno flag && echo y2; yesno maybe || echo n2
	EINFO_QUIET=yes; einfo quiet
}
`)
	out, errOut, _ := tr.run("svc", nil, "start")
	wantOut := " * hello\n * careful\n * Doing it ...\n [ ok ]\n * Failing ...\n [ !! ]\neend gave 1\n * shown\ny1\nn1\ny2\nn2\n"
	if out != wantOut {
		t.Fatalf("out\n got %q\nwant %q", out, wantOut)
	}
	if !strings.Contains(errOut, " * broken\n") || !strings.Contains(errOut, " * it failed\n") || !strings.Contains(errOut, "$maybe is not set properly") {
		t.Fatalf("err %q", errOut)
	}
}

func TestBadNamesAreRefused(t *testing.T) {
	for _, name := range []string{"..", ".hidden", "-x", "a/b", "a b", "a;b", "$(x)", ""} {
		if ValidName(name) {
			t.Errorf("%q accepted", name)
		}
	}
	for _, name := range []string{"sshd", "net.eth0", "getty.tty1", "a_b-c+d"} {
		if !ValidName(name) {
			t.Errorf("%q refused", name)
		}
	}
	tr := newTree(t)
	tr.write("etc/init.d/svc", "start() { service_set_value ../../etc/passwd x; mark_service_started ../x; }\n")
	if _, errOut, _ := tr.run("svc", nil, "start"); !strings.Contains(errOut, "not a valid") {
		t.Fatalf("err %q", errOut)
	}
	if _, err := os.Stat(filepath.Join(tr.root, "etc/passwd")); err == nil {
		t.Fatal("wrote outside the state directory")
	}
}

func TestSplitWords(t *testing.T) {
	cases := map[string][]string{
		``: nil, `a b`: {"a", "b"}, `'a b' "c d"`: {"a b", "c d"}, `a\ b`: {"a b"}, `"x\"y"`: {`x"y`},
		`$(id) ; rm -rf / ` + "`x`": {"$(id)", ";", "rm", "-rf", "/", "`x`"}, `''`: {""}, `a'b'c`: {"abc"},
	}
	for in, want := range cases {
		got, err := splitWords(in)
		if err != nil || strings.Join(got, "|") != strings.Join(want, "|") || len(got) != len(want) {
			t.Errorf("splitWords(%q) = %q %v, want %q", in, got, err, want)
		}
	}
	if _, err := splitWords(`"open`); err == nil {
		t.Error("unterminated quote accepted")
	}
}

func BenchmarkSplitWords(b *testing.B) {
	for b.Loop() {
		_, _ = splitWords(`-addr :8131 -title 'Quokka board' -v`)
	}
}

func TestEnvironFor(t *testing.T) {
	env := strings.Join(environFor([]string{"TERM=x", "PATH=/evil", "LD_PRELOAD=/x.so"}, "/etc/init.d/net.eth0",
		Service{Name: "net.eth0", Base: "net", Instance: "eth0"}), " ")
	if env != "PATH="+defaultPath+" RC_SVCNAME=net.eth0 SVCNAME=net.eth0 RC_SERVICE=/etc/init.d/net.eth0 RC_INSTANCE=eth0 TERM=x" {
		t.Fatalf("%s", env)
	}
}

func BenchmarkEnvironFor(b *testing.B) {
	for b.Loop() {
		environFor([]string{"TERM=x", "HOME=/root"}, "/etc/init.d/sshd", Service{Name: "sshd", Base: "sshd"})
	}
}

func TestParseServiceAndPaths(t *testing.T) {
	svc, err := ParseService("/etc/init.d/net.eth0")
	if err != nil || svc.Base != "net" || svc.Instance != "eth0" {
		t.Fatalf("%+v %v", svc, err)
	}
	p := PathsFor("/img", svc)
	if p.ConfdBase != "/img/etc/conf.d/net" || p.Confd != "/img/etc/conf.d/net.eth0" || p.SvcDir != "/img/run/openrc" {
		t.Fatalf("%+v", p)
	}
	if _, err := ParseService("/etc/init.d/.."); err == nil {
		t.Fatal(".. accepted")
	}
}

func BenchmarkValidName(b *testing.B) {
	for b.Loop() {
		ValidName("net.eth0")
	}
}

func BenchmarkPathsFor(b *testing.B) {
	for b.Loop() {
		PathsFor("/", Service{Name: "sshd", Base: "sshd"})
	}
}

func BenchmarkParseService(b *testing.B) {
	for b.Loop() {
		_, _ = ParseService("/etc/init.d/net.eth0")
	}
}

func TestYesNo(t *testing.T) {
	for _, v := range []string{"yes", "YES", "true", "On", "1"} {
		if !yes(v) || no(v) {
			t.Errorf("%q", v)
		}
	}
	for _, v := range []string{"no", "False", "OFF", "0"} {
		if yes(v) || !no(v) {
			t.Errorf("%q", v)
		}
	}
	if yes("maybe") || no("maybe") {
		t.Error("maybe")
	}
}

func BenchmarkYes(b *testing.B) {
	for b.Loop() {
		yes("TRUE")
	}
}

func BenchmarkNo(b *testing.B) {
	for b.Loop() {
		no("off")
	}
}

func TestDependRecordsAndAddsConfdDeps(t *testing.T) {
	tr := newTree(t)
	tr.write("etc/init.d/sshd", "depend() {\n\tneed net\n\tuse logger dns\n\tafter firewall\n\tkeyword -shutdown\n}\nstart() { echo never; }\n")
	tr.write("etc/conf.d/sshd", "rc_need=\"localmount\"\n")
	deps, err := Depend(Config{Root: tr.root, Script: filepath.Join(tr.root, "etc/init.d/sshd"), Stdin: strings.NewReader(""),
		Procs: tr.procs, FS: helperFS{}, Signals: noSignals{}, Prober: okProber{}, Now: time.Now,
		Sleep: func(time.Duration) {}, State: tr.state})
	if err != nil {
		t.Fatal(err)
	}
	if strings.Join(deps["need"], " ") != "net localmount" || strings.Join(deps["use"], " ") != "logger dns" ||
		deps["after"][0] != "firewall" || deps["keyword"][0] != "-shutdown" {
		t.Fatalf("%v", deps)
	}
	tr.write("etc/init.d/none", "start() { :; }\n")
	if deps, err := Depend(Config{Root: tr.root, Script: filepath.Join(tr.root, "etc/init.d/none"), Stdin: strings.NewReader(""),
		Procs: tr.procs, FS: helperFS{}, Signals: noSignals{}, State: tr.state}); err != nil || len(deps) != 0 {
		t.Fatalf("no depend: %v %v", deps, err)
	}
}

func TestParseDeps(t *testing.T) {
	d := ParseDeps("need a b\nbogus x\nuse c\n\n")
	if len(d) != 2 || len(d["need"]) != 2 || d["use"][0] != "c" {
		t.Fatalf("%v", d)
	}
}

func BenchmarkParseDeps(b *testing.B) {
	for b.Loop() {
		ParseDeps("need net localmount\nuse logger\nafter firewall\n")
	}
}
