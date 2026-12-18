package shell

import (
	"context"
	"sort"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/shell/syntax"
)

// syntheticPidBase is above Linux's largest possible pid (pid_max is at most
// 2^22), so the ids of in-process jobs never name a real process.
const syntheticPidBase = 1 << 22

func newJobTable() *jobTable { return &jobTable{jobs: map[int]*job{}} }

// add registers a job.
func (t *jobTable) add(j *job) {
	t.mu.Lock()
	defer t.mu.Unlock()
	t.jobs[j.pid] = j
}

// get is the job with a pid, nil when there is none.
func (t *jobTable) get(pid int) *job {
	t.mu.Lock()
	defer t.mu.Unlock()
	return t.jobs[pid]
}

// remove forgets a job once waited for.
func (t *jobTable) remove(pid int) {
	t.mu.Lock()
	defer t.mu.Unlock()
	delete(t.jobs, pid)
}

// all is every job, by pid.
func (t *jobTable) all() []*job {
	t.mu.Lock()
	defer t.mu.Unlock()
	out := make([]*job, 0, len(t.jobs))
	for _, j := range t.jobs {
		out = append(out, j)
	}
	sort.Slice(out, func(a, b int) bool { return out[a].pid < out[b].pid })
	return out
}

// startBackground runs a statement as a background job and sets $!. It
// starts the job's goroutine, which runs the statement to its end in a
// subshell and then closes job.done; `wait` and `kill` meet it there. A
// lone external command reports its real pid; anything else runs
// in-process and gets a synthetic one.
func (s *Shell) startBackground(st *syntax.Stmt) error {
	sub, err := s.forkSubshell()
	if err != nil {
		return err
	}
	sub.fds[0] = nil // no job control: an asynchronous list reads /dev/null
	sub.detachFromLine()
	j := &job{done: make(chan struct{}), stop: sub.kill}
	started := make(chan int, 1) // the one pid; buffered so the job never waits on the shell
	external := s.isExternalSimple(st)
	if external {
		sub.onStart = func(pid int) { started <- pid }
	}
	go sub.runJob(st, j)
	j.pid = s.awaitStart(external, started, j)
	s.jobs.add(j)
	s.lastBg = j.pid
	s.status = 0
	return nil
}

// runJob is a background job's goroutine body.
func (s *Shell) runJob(st *syntax.Stmt, j *job) {
	defer close(j.done)
	s.runAsChild(func() error { return s.runAndOr(st.AndOr) })
	j.status = s.status
}

// awaitStart is the job's pid: an external command's once it has started
// (or the job is over), otherwise a synthetic one at once.
func (s *Shell) awaitStart(external bool, started <-chan int, j *job) int {
	if external {
		select {
		case pid := <-started:
			return pid
		case <-j.done:
			select {
			case pid := <-started:
				return pid
			default:
			}
		}
	}
	return syntheticPidBase + int(s.run.nextID.Add(1))
}

// isExternalSimple reports whether a statement is a lone simple command
// naming a program (not a built-in or function) — one with a real pid.
func (s *Shell) isExternalSimple(st *syntax.Stmt) bool {
	ao := st.AndOr
	if len(ao.Pipelines) != 1 || len(ao.Pipelines[0].Cmds) != 1 || ao.Pipelines[0].Negated {
		return false
	}
	sc, ok := ao.Pipelines[0].Cmds[0].(*syntax.SimpleCommand)
	if !ok || len(sc.Args) == 0 {
		return false
	}
	name, ok := sc.Args[0].Literal()
	_, builtin := s.builtinFor(name)
	return ok && !builtin && s.funcs[name] == nil
}

// waitJob waits for a job and returns its status, forgetting it; 127 for a
// pid that is not a job of this shell.
func (s *Shell) waitJob(pid int) int {
	j := s.jobs.get(pid)
	if j == nil {
		return 127
	}
	select {
	case <-j.done:
	case <-s.ctx.Done():
		return s.killedStatus()
	}
	s.jobs.remove(pid)
	return j.status
}

// detachFromLine gives a background job the shell's own context instead of
// the command line's, so ^C and the end of the line do not stop it.
func (s *Shell) detachFromLine() {
	if s.jobBase != nil {
		s.ctx, s.cancel = context.WithCancel(s.jobBase)
	}
}
