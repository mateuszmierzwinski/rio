package main

import (
	"fmt"
	"os"
	"path"
	"sync"
	"syscall"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/osfs"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/proc"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/rcstate"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/adapters/shellos"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/boot"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/control"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/deptree"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/graph"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/openrc"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/runlevel"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/port"
)

// scriptTimeout bounds one openrc-run start or stop.
const scriptTimeout = 2 * time.Minute

// scriptEnv is what init gives openrc-run: nothing of init's own.
var scriptEnv = []string{"PATH=/sbin:/bin:/usr/sbin:/usr/bin", "HOME=/root", "TERM=linux"}

// powerActions are the runlevels that end with the machine going down.
var powerActions = map[string]int{"reboot": syscall.LINUX_REBOOT_CMD_RESTART, "poweroff": syscall.LINUX_REBOOT_CMD_POWER_OFF}

// scriptInit is init in script mode.
type scriptInit struct {
	mu    sync.Mutex // protects level
	root  runlevel.Root
	files osfs.Files
	run   string // the state directory, /run/openrc
	tree  deptree.Tree
	boot  *boot.Boot
	level string
	logf  func(string, ...any)
}

// runScripts boots sysinit, boot and then the target level, serves the
// control socket and stays PID 1.
func runScripts(root runlevel.Root, files osfs.Files, logf func(string, ...any)) {
	if !runlevel.HasScripts(files, root) {
		logf("init: no service scripts in %s; nothing will be started", root.InitD)
	}
	clearVolatile(files, logf)
	reaper := proc.NewReaper(logf)
	m := newScriptInit(root, files, reaper, logf)
	for _, lv := range bootLevels(*level) {
		m.startLevel(lv)
	}
	go serve(bootController{m.boot}, nil, logf)
	if *oneShot {
		return
	}
	supervise(logf, reaper.Orphans)
}

// newScriptInit wires the tree, the runner and boot.
// clearVolatile empties the state root before anything starts.
//
// **Everything in it describes a boot that is over.** OpenRC keeps a
// service's state in /run and relies on /run being a fresh tmpfs; on the
// board /run is a directory on the root volume, so a reboot found every
// service still marked started — init started nothing and sshd stayed down —
// and a supervisor's old pidfile could name an unrelated process
// (2026-12-15). PID 1 gives it the tmpfs's contract instead — **only PID 1**:
// an init run by hand on a workstation, with the default -state, would
// otherwise empty that machine's /run of everything its user owns.
func clearVolatile(files osfs.Files, logf func(string, ...any)) {
	if os.Getpid() != 1 {
		return
	}
	if err := files.EmptyDir(*state); err != nil {
		logf("init: %s not emptied: %v", *state, err)
	}
}

func newScriptInit(root runlevel.Root, files osfs.Files, reaper *proc.Reaper, logf func(string, ...any)) *scriptInit {
	run := path.Join(*state, "openrc")
	m := &scriptInit{root: root, files: files, run: run, logf: logf}
	m.tree = deptree.Tree{Files: files, Eval: dependEval{root: root},
		Layout: deptree.Layout{InitD: root.InitD, ConfD: root.ConfD, Conf: path.Join(*etc, "rc.conf"), Cache: path.Join(run, "deptree.json")}}
	runner := proc.ScriptRunner{OpenrcRun: *openrcRun, Root: path.Dir(path.Clean(*etc)), InitD: root.InitD, Env: scriptEnv, Out: os.Stdout,
		Timeout: scriptTimeout, Reap: reaper, Log: logf, Level: m.currentLevel}
	m.boot = boot.New(runner, rcstate.Dir{Path: run}, m, logf)
	return m
}

// startLevel loads the tree and starts what the level enables.
func (m *scriptInit) startLevel(lv string) {
	m.setLevel(lv)
	g := m.graphFor(lv)
	m.boot.StartGraph(g, lv)
	m.logf("init: runlevel %s is up", lv)
}

// graphFor is a level's graph: every script, the level's enabled ones as
// the start set, masked ones refused.
func (m *scriptInit) graphFor(lv string) *graph.Graph {
	found, broken := runlevel.Discover(m.files, m.root)
	enabled, brokenLinks := runlevel.Enabled(m.files, m.root, lv)
	for _, err := range append(broken, brokenLinks...) {
		m.logf(initErrorFormat, err)
	}
	names := make([]string, 0, len(found))
	for name := range found {
		names = append(names, name)
	}
	res, errs := m.tree.Load(names)
	for _, err := range errs {
		m.logf(initErrorFormat, err)
	}
	return graph.Build(res.Files, runlevel.Masked(m.files, m.root), enabled)
}

// Change is `openrc <level>`: shutdown, reboot and poweroff stop
// everything; any other level stops what it does not want and starts the rest.
func (m *scriptInit) Change(lv string) error {
	if !runlevel.Known(lv) && powerActions[lv] == 0 {
		return fmt.Errorf("%q is not a runlevel", lv)
	}
	if lv == "shutdown" || powerActions[lv] != 0 {
		go m.shutdown(lv)
		return nil
	}
	g := m.graphFor(lv)
	m.boot.StopExcept(m.wantedBy(lv))
	m.setLevel(lv)
	m.boot.StartGraph(g, lv)
	return nil
}

// shutdown stops everything in reverse, runs the shutdown level, syncs,
// and for reboot or poweroff asks the kernel.
func (m *scriptInit) shutdown(action string) {
	m.logf("init: %s: stopping services", action)
	m.boot.StopAll()
	m.startLevel("shutdown")
	syscall.Sync()
	if cmd, ok := powerActions[action]; ok {
		if err := syscall.Reboot(cmd); err != nil {
			m.logf("init: %s: %v", action, err)
		}
	}
}

// wantedBy is every service a change to lv keeps running: its own, and those of
// the levels booted before it (sysinit, boot). OpenRC never stops those on a
// change of level; stopping them would take down the clock timesyncd sets
// in `boot` whenever an admin ran `openrc default`.
func (m *scriptInit) wantedBy(lv string) map[string]bool {
	keep := map[string]bool{}
	for _, l := range bootLevels(lv) {
		for _, names := range m.graphFor(l).Levels() {
			for _, n := range names {
				keep[n] = true
			}
		}
	}
	return keep
}

func (m *scriptInit) setLevel(lv string) {
	m.mu.Lock()
	defer m.mu.Unlock()
	m.level = lv
}

func (m *scriptInit) currentLevel() string {
	m.mu.Lock()
	defer m.mu.Unlock()
	return m.level
}

// bootController adapts boot to the control server.
type bootController struct{ b *boot.Boot }

// Handle answers a request.
func (c bootController) Handle(req control.Request, _ func(string) string) control.Response {
	return c.b.Handle(req)
}

// dependEval runs depend() for the tree, inside init. No program may be
// started from a depend() evaluated by PID 1.
type dependEval struct{ root runlevel.Root }

// Depend evaluates one script.
func (d dependEval) Depend(script string) (openrc.Deps, error) {
	return openrc.Depend(openrc.Config{Root: path.Dir(path.Dir(d.root.InitD)), Script: script, Environ: scriptEnv,
		Stdin: nil, Procs: noPrograms{}, FS: shellos.FS{}, Signals: noSignals{}, State: rcstate.Dir{Path: "/nonexistent"},
		Paths: rcstate.Paths{}})
}

// noPrograms refuses to start anything.
type noPrograms struct{ shellos.Procs }

// Start refuses.
func (noPrograms) Start(port.ProcSpec) (port.Process, error) { return nil, errNoPrograms }

// noSignals leaves init's signal handling alone.
type noSignals struct{}

func (noSignals) Notify(chan<- os.Signal, ...os.Signal) { /* init keeps its own signal handling */ }
func (noSignals) Ignore(...os.Signal)                   { /* as Notify */ }
func (noSignals) Reset(...os.Signal)                    { /* as Notify */ }

// errNoPrograms is a depend() that tried to run a program.
var errNoPrograms = fmt.Errorf("depend() may not run programs")

// bootLevels are the levels a boot starts: sysinit, boot, then the target.
func bootLevels(target string) []string {
	out := []string{"sysinit"}
	for _, lv := range []string{"boot", target} {
		if lv != out[len(out)-1] && lv != "sysinit" {
			out = append(out, lv)
		}
	}
	return out
}
