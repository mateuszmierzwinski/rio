package proc

import (
	"sync"
	"syscall"
	"time"
)

// Reaper is the one place this process waits for children.
//
// **Why an init cannot have two reapers.** `os/exec`'s `Wait` waits for one
// pid; PID 1 also has to collect orphans reparented to it, which needs
// `wait4(-1)`. Those two cannot coexist: `wait4(-1)` consumes whichever
// child exited first, including one that an `exec.Cmd.Wait` was waiting for,
// and that `Wait` then blocks for a status another call already took. There
// is no "any child except these" to ask for.
//
// It presents as the worst kind of bug. Whichever reaper runs first wins, so
// a service's restart works on one boot and hangs on the next, and a program
// that has finished everything it was asked to do is simply never reaped.
//
// So all waiting goes through here: one goroutine calls `wait4(-1)`, and
// every exit is delivered to whoever registered an interest in that pid.
// An exit nobody claimed was an orphan, which is the case PID 1 exists for.
type Reaper struct {
	mu      sync.Mutex
	waiters map[int]chan Status
	// unclaimed holds exits that arrived before anyone asked for them.
	//
	// **The window this closes is real and small.** `Expect` cannot be
	// called before the child is started, because the pid does not exist
	// until then — so a program that finishes quickly can exit between
	// `Start` and `Expect`. Discarding that status leaves its waiter
	// waiting for an exit that has already happened, which is the same
	// deadlock this type exists to remove, moved one level up. A short
	// program is the common case for a CLI run by init, so it was the
	// case that broke: rc printed everything it was asked to, exited, and
	// was waited for ever.
	unclaimed map[int]Status
	orphans   int
	errors    int
	log       func(string, ...any)
}

// Status is how a child ended.
type Status struct {
	Code      int
	Signal    int
	Signalled bool
}

// NewReaper starts the single reaping goroutine.
//
// **Goroutine ownership**: one, owned by the process, running until the
// process ends — which for PID 1 is never. It terminates only if `wait4`
// reports that there are no children and never will be, which cannot happen
// to an init, so it is documented as permanent rather than tracked.
func NewReaper(log func(string, ...any)) *Reaper {
	r := &Reaper{waiters: map[int]chan Status{}, unclaimed: map[int]Status{}, log: log}
	go r.loop()
	return r
}

// Expect registers an interest in a pid before it can exit.
//
// **Called before the child is started**, not after: a child that exits
// between `Start` and `Expect` would have its status delivered to nobody and
// counted as an orphan, and the waiter would then wait for an exit that had
// already happened. That is the same race this whole type exists to remove,
// reintroduced one level up.
func (r *Reaper) Expect(pid int) <-chan Status {
	ch := make(chan Status, 1)
	r.mu.Lock()
	if status, already := r.unclaimed[pid]; already {
		/* **It exited before we asked.** The channel is buffered, so this
		 * delivers without a reader and the caller receives whenever it
		 * gets there. */
		delete(r.unclaimed, pid)
		r.mu.Unlock()
		ch <- status
		return ch
	}
	r.waiters[pid] = ch
	r.mu.Unlock()
	return ch
}

// Forget drops an interest, for a start that failed after registering.
func (r *Reaper) Forget(pid int) {
	r.mu.Lock()
	delete(r.waiters, pid)
	r.mu.Unlock()
}

// Orphans is how many exits nobody was waiting for, for the boot log.
func (r *Reaper) Orphans() int {
	r.mu.Lock()
	defer r.mu.Unlock()
	return r.orphans
}

// loop collects every exit and hands it to its waiter.
func (r *Reaper) loop() {
	for {
		var status syscall.WaitStatus
		pid, err := syscall.Wait4(-1, &status, 0, nil)
		if err == syscall.EINTR {
			continue
		}
		if err != nil && err != syscall.ECHILD {
			/* **Said, not swallowed.** The first version treated every
			 * error as "no children yet" and went back to sleep, which is
			 * right for ECHILD and hides everything else — and what it hid
			 * was an EFAULT from wait4's status write, for a kernel that
			 * refused a pointer onto a page fork had left read-only. An
			 * init that cannot reap has to say so; a silent reaper makes
			 * the waiter look like the broken one. Capped, because a
			 * repeating error would otherwise be the whole log. */
			if r.errors < 4 {
				r.errors++
				r.log("init: wait4 failed: %v", err)
			}
		}
		if err != nil || pid <= 0 {
			/* **No children right now is not an error to spin on.** A
			 * blocking wait4 with no children returns ECHILD
			 * immediately, so looping on it would burn the board's
			 * processor; this waits to be asked again instead. */
			r.idle()
			continue
		}
		r.deliver(pid, status)
	}
}

// idle waits a moment when there is nothing to reap.
//
// A blocking `wait4` with no children returns ECHILD at once, so the loop
// would spin on it. A short sleep costs nothing and is bounded: the longest
// a finished child waits to be collected is this interval, which no caller
// of `Expect` can observe because its channel is delivered to either way.
func (r *Reaper) idle() {
	time.Sleep(20 * time.Millisecond)
}

// deliver hands one exit to its waiter, or counts it as an orphan.
func (r *Reaper) deliver(pid int, status syscall.WaitStatus) {
	r.mu.Lock()
	exit := Status{Code: status.ExitStatus(), Signal: int(status.Signal()),
		Signalled: status.Signaled()}
	ch, waited := r.waiters[pid]
	if waited {
		delete(r.waiters, pid)
	} else {
		/* **Held, not counted and dropped.** An exit nobody is waiting for
		 * is either a true orphan or a child whose `Expect` has not run
		 * yet, and nothing here can tell those apart. Keeping it costs one
		 * map entry and makes the second case work; dropping it makes the
		 * second case hang. */
		r.unclaimed[pid] = exit
		r.orphans++
	}
	r.mu.Unlock()
	if !waited {
		return
	}
	ch <- exit
}
