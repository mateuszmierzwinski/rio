# More than one thread in the kernel: a design for splitting the kernel lock

Status: **approved by Matt in the conversation, 2026-12-28** ("Approved."), as the note stood in commit
c2ea5e8; a change to the design waits for him again. Plan row K4.2. Nothing of it was built before that. It
reverses an earlier decision, on new measurements, at his word (below).

## 1. Why now

minikern has one lock. Every trap takes it on the way in and gives it back on the way out
(`arch/riscv/trap.c`, `handle_with_the_lock`); four harts are safe because one of them is in the kernel at a
time. `kernel/docs/ROADMAP.md` records "Big kernel lock: not split (operator decision)", from a Go workload
where 8.1% of the takes waited and a hold was about 6 µs.

A browser is another workload. Measured on 2026-12-28, on the kernel whose cycle counter runs again
(`refs/minikern/2026-12-28-the-kernel-lock-under-a-film-in-firefox.txt`):

| | a 1080p film in Firefox | a page loading (onet.pl) |
|---|---|---|
| the lock held | 64% of the time | all of the time |
| takes that found it held | 91% of 25,900 a second | 68% of 28,000 a second |
| waited for it | 1.33 hart-seconds a second | 1.8 hart-seconds a second |
| system calls | 18,300 a second | 10,700 a second |

No hold is long (25 µs on average, none over 12 ms in a boot). There are simply too many, from a dozen threads
in five processes that pass one picture, or one page's work, from hand to hand. The window shows 17 to 25
pictures a second of a film the video unit decodes at 30, and a sampled thread stands runnable in a system
call's return. Another allocator changes nothing; the browser's engines are not where the time goes.

Matt, 2026-12-28, asked which direction: **"Finer-grained locking"** (more than one thread in the kernel at
once), ahead of trimming what is under the one lock.

## 2. Where the held time goes

Under the film, of 12.8 s held in 20 s (`/proc/klockphases`):

| | share | what it is |
|---|---|---|
| the way back to user mode | 17% | ended-thread check, preemption, signals, freezer, arming the timer (1.5 µs alone) |
| the timer interrupt | 7% | 4,000 a second, 11 µs each: the scheduler's tick, the beat's hooks, the firmware's counters |
| resuming a thread | 5% | the address space, the registers, the timer: 2.4 µs a resume |
| ioctl | 12% | the GPU's and the video unit's requests, 22 µs each |
| untagged | 8% | interrupts and the idle loop's looks |
| futex | 7% | the waits and wakes the short way cannot answer |
| read, epoll, sendmsg, recvmsg, write | 15% together | pipes and unix sockets between the processes |

So **three fifths of it is the scheduler's own work and the plumbing between threads**: nothing in it needs a
filesystem, a device or the network to stand still.

## 3. What stands in the way (from an inventory of the code)

1. **The scheduler is how the big lock is let go.** A thread that blocks keeps the lock across
   `context_switch`; the next thread gives it back through its own trap's exit, or the hart idles and lets
   go in `klock_idle_wait`. Ownership is the hart's, not the thread's. Kernel threads hold it all the time
   they run.
2. **Every sleeper checks, then blocks, under the big lock**, and `sched_wake_on` wakes only what is already
   blocked. It loses no wake only because every waker holds the same lock. (The futex short way, K8.3, is
   the one place that already registers before it checks.)
3. **The scheduler calls out** in the middle of its own state: `let_go_of` to the reaper and SIGCHLD and back
   into `sched_wake_on`; `sched_run` to the address spaces and the zeroing; `sched_arm_timer` to the
   network's and the alarms' "when next" callbacks; `kprintf`.
4. **The way back is not only scheduling.** Signal delivery writes a frame into user memory after looking at
   the page tables, which a sibling's `munmap` must not change meanwhile; it changes process-wide pending
   signals and dispositions that other threads change too; a fatal signal runs the whole exit.
5. **Exit relies on "nobody else is in the kernel"**: who is on a hart, who holds a lock, whether a space is
   alive just before a resume. This is where K1, K13, K15, K17 and K18 came from.
6. **Reads that write**: the soonest deadline pops stale entries from the heap on every return; shared
   counters are plain `++`; `preempt_pending` is written by other harts and cleared by its own, as a plain
   bool.
7. **O(512) under the lock**: the pick (`claim_rt`, `claim_fair`), every wake (`sched_wake_on`,
   `futex_wake_in`) and `min_vruntime` on every wake walk the whole thread table.

## 4. The design: three locks' worth, in four stages

The end state has the same big lock for everything that is not named below, and beside it:

- **a scheduler lock** (a spinlock, interrupts off while held) for the run state: `states[]`, the counts,
  vruntime, the deadline heap, each hart's `current`, `idle` and `preempt_pending`, the freezer's marks;
- **a thread's own attention word** (atomic): "something wants this thread on its way back" (a signal
  pending for it or its process, told to end, a freeze, a preemption). Zero is the common case and costs one
  load;
- **locks of the plumbing** (later): one a futex bucket, one a pipe or unix socket, one an epoll instance.

Lock order, fixed: big lock, then an object's lock, then the scheduler lock. The scheduler lock is innermost:
nothing is called out of it.

Each stage is switched by a boot option, so the kernel before it is always one reboot away, and each is
judged by the same figures as section 1 plus the tests of section 6.

### Stage 0: less under the one lock (no new lock)

What a split needs anyway, and each a measured gain by itself:

- the pick and the wakes without walking 512 slots: a run queue by class (an array of real-time levels, the
  fair threads ordered by vruntime) and wait queues by channel, in place of the scans;
- `min_vruntime` kept as the queue's head, not found by a walk;
- the timer armed on the way back only when what it depends on changed (a per-hart "dirty" mark set by a new
  slice, a deadline entered or left, a beat hook changed), with the lost-deadline detector kept as the judge;
- the heap's stale entries dropped by the tick, so that asking for the soonest deadline writes nothing.

Control: `minikern.schedscan` (the scans and the arming as they are).

**Built, 2026-12-28 (first piece):** the runnable, the wanting and the blocked are sets of bits kept by
`set_state` (`core/slotbits.h`, host-tested against the walk), and the pick, the least virtual clock and
the wakes walk those; the firmware's counters are read at one timer interrupt in 64. Measured: the walks
were not where the time was (a timer interrupt 11.2 to 9.4 µs, the lock's held time unchanged at 12.9 s in
20). The sets are what stage 2's queues are made from; as a saving by themselves they are a hundredth.

### Stage 1: the way back without the lock, when nothing is wanted

The trap's exit lets the big lock go **before** the way back, and the way back looks at the thread's
attention word:

- zero, and the hart's timer not dirty: straight to user mode. No lock at all;
- anything set: the big lock is taken again and today's `on_user_return` runs unchanged.

Every writer of what the way back looks for sets the word: `sched_raise_on_thread` and
`sched_raise_on_process` (for each thread of the process), `told_to_end`, the freezer, `preempt_pending`
(which becomes a bit of it). A thread sets its own when it blocks signals or changes dispositions in a way
that makes a pending signal deliverable. The word is cleared by the way back itself, before it looks, so a
set that races it is seen on the next pass; a poke (IPI) follows a set for a thread that is running, as
`make_it_leave` does now.

This alone takes the 17% and, more to the point, takes the lock's hand-over out of every system call's
tail. Control: `minikern.lockedreturn`.

**Built, 2026-12-28, a first form, and switched off:** `on_user_return` leaves at once when nobody wants
the thread ended, frozen or off its hart, no signal waits for it, and the hart's timer is armed for what
still holds (a count of everything the arming depends on, `arming_changes`); all still with the lock held.
Under the film three returns in ten went that way and the arming's share fell from 0.67 to 0.52 s in 20;
the lock's held time did not move (12.9 s). **The Go gate then failed once in four boots** (NanoG over
ssh never showed what was typed; three more boots and three runs without a boot passed), which may be
this or may be chance, and is not explained. So it is asked for with `minikern.plainreturn` and every
return goes the whole way by default; three boots of the gate pass that way. Before it is the default
again: the stress programs of section 6 with it on, and the failing case found or shown to happen
without it. (Tried the same day: the gate's 39 checks ten times in a row on one boot with it on, all
passed, 64% of the returns plain. The failure was on a fresh boot and has not been seen again.)

**2026-12-29, the stress with it on:** five fresh boots with the option in effect, the Go gate 40 of 40 on each (77% of
the returns plain); then the one-hour stress of section 6: 151 rounds of its eight programs, no failure, no lock stuck,
no breach of the lock order, 41.0 million returns plain and 10.2 million in full (80%), and no ping lost after the
boot (two pings a second apart for the hour). The first of the two conditions above is met. The second is not: the one
failure of 2026-12-28 has not been found, and has not been shown to happen without the option either; it has not come
back in six boots and an hour. Whether that is enough to make it the default is Matt's to say; it stays off.
(An hour of this stress earlier the same evening ran on the ordinary boot by mistake: the trial boot had failed
silently. `tools/hil/uboot_trial.py` now refuses to go on when the kernel's own "cmdline:" line lacks its words.)

### Stage 2: the scheduler lock

`claim_runnable`, `set_state`, the queues of stage 0, `place_on_runqueue`, the heap and the idle handshake
move under the scheduler lock. Then:

- **a switch no longer carries the big lock**: a thread that blocks gives the big lock back before it
  switches (it holds none across), and takes it again when it runs and still needs it. Kernel threads take
  it for their work instead of owning it;
- **a sleeper enters its wait queue before it checks its condition**, and a wake that finds it not yet
  blocked leaves a "woken" mark the sleeper sees before it switches (the order K8.3 proved for futexes, made
  the rule for `sched_wait_on`, `sched_sleep_until` and the poll waits). A wake then needs the scheduler
  lock only;
- the idle loop looks for work under the scheduler lock alone: an idle hart no longer takes the big lock to
  find there is nothing to do (most of the "untagged" 8%);
- exit keeps the big lock for all it does today, and its questions ("on a hart?", "space alive?") are asked
  under the scheduler lock, where the answers are made.

What the scheduler calls out to (point 3 above) is moved out from under its lock: the reaper's wake and
SIGCHLD are queued and done by the leaving hart after it lets the scheduler lock go; the "when next"
callbacks are replaced by values their owners post.

Control: `minikern.onelock` (the scheduler lock is the big lock, as today).

#### Stage 2 in steps (2026-12-28, for review before any of it is deployed)

Each step is a kernel that works by itself, lands behind `minikern.onelock` with its figures, and is
judged as section 6 says. None changes what a program sees.

- **2a. The lock exists and is taken inside the big one.** A spinlock `sched_lock` (interrupts off while
  held, never recursive, owner recorded, a stuck detector as the big lock has) round every place that
  reads or writes the run state: `set_state`, the sets and counts, `claim_runnable`, `place_on_runqueue`,
  the heap, each hart's `current`, `idle`, `untimed` and `preempt_pending`, `futex_interest`. Still always
  inside the big lock, so nothing can yet go wrong that could not before; what it proves is the list of
  places (a debug build asserts the lock on every access through `set_state` and the hart fields) and the
  order "big, then scheduler". What the scheduler calls out to from inside (the reaper's wake and SIGCHLD,
  `file_lost`, `kobject_*`, `kprintf`, the beat hooks' "when next") is moved to after the lock is let go:
  queued on the hart and done on its way out.
  **Built so far (2026-12-28):** the mark the lock will replace. `set_state`, through which every change
  of the run state passes, counts the changes that come from an entry marked as the scheduler's
  (`SCHED_ENTRY`: a scoped mark, laid down before a switch and taken up by the resumed thread on whatever
  hart) and those that come from none, with their callers (`/proc/schedlock`). 31 entries are marked: under
  a film in Firefox 1.09 million changes in 40 s, none unmarked; after the Go gate's boot, none. **The calls out, counted the same way** (a film in
  Firefox, 40 s): with the mark held only the rare ones of a thread's birth and end (`kobject_register`
  639, `kobject_unregister` 1,063, `uspace_became_reapable` 53, `file_lost` 8); the frequent ones (the
  address space loaded and let go at a resume, 383,000; the zeroing ahead, 346,000; the beat's "when
  next", 3.3 million) are made outside it already. Of the four, only the
  reaper's wake comes back into the scheduler (a signal to the parent): it is made after the scheduler's
  own part now (`off_its_hart`, then `let_go_of` tells), 0 times with the mark held. The other three stay
  inside: `kobject_register` and `kobject_unregister` are a table's own code and call nothing of the
  scheduler or of waiting, and `file_lost` only puts a file on a list. **No entry is made from inside another**
  (`nested` in `/proc/schedlock`: 320,000 in 40 s of a film at first, 0 now, and 0 after the gate's boot).
  Five entries were split into a marked wrapper and a part that assumes the mark (`abandon_held`,
  `wait_on_held`, `yield_held`, `set_affinity_held`, `forget_every_program`), and a kernel thread's start
  held the mark for the thread's whole life, which hid whatever such a thread did: only its end is an
  entry now. **The mark is a lock** (`take_the_lock`,
  `give_the_lock`): a spinlock with the hart's interrupts off, its owner recorded, taken by the outermost
  entry, let go before a switch and taken again by the resumed thread, and given up round the kernel
  lock's hand-over (`let_the_lock_go_once`: the first boot stopped at the first exit that waited for a
  sibling, one hart with the kernel lock waiting for the scheduler's and the other the reverse).
  `minikern.onelock` leaves it out. Under a film in Firefox: 150,000 takes a second, none contended, none
  stuck, 605 and 610 decoder frames in 20 s (620 to 628 before), the kernel lock held 13.0 s of 20 as
  before. Still to do in 2a: the reads of the
  run state and the harts' fields, and the mark made a lock.
- **2b. Sleepers that cannot lose a wake without the big lock.** Every sleep becomes "enter the wait,
  check, block": `sched_wait_on`, `sched_sleep_until` and the futex wait mark the thread as waiting on its
  channel under the scheduler lock *before* the caller's last look at its condition, and a wake that
  finds a thread marked but not yet blocked sets its `woken` mark, which the block sees and returns from
  at once. The callers' loops (`while (!cond) wait`) stay as they are; `irqwait`, `pollwait`, `signal_wait`
  and `wait4` get the two-call form (`sched_wait_begin(chan)`, look, `sched_wait_block(deadline)`). Still
  inside the big lock: the test is that nothing changes, and a host model of begin, look, wake, block in
  every order that loses nothing.
  **Built so far (2026-12-28):** the protocol, `core/waitmark.h`, with a host test that runs one sleeper
  and one waker in every order of their steps (and a control that looks before it begins, which does lose
  a wake); `sched_wait_begin`, `sched_wait_block` and `sched_wait_cancel` on it, and `sched_wait_on` as the
  two in one call. A wake marks whoever has begun on its channel (`expecting_bits`) as well as waking who
  sleeps. Under a film and the gate nothing changes, as it should while every look is under the kernel
  lock: 0 waits marked before their sleep (`/proc/schedlock`), 610 frames in 20 s. **The callers** (same day): `poll`, `select` and
  `epoll_pwait` begin when their look begins (`pollwait_look`) and a change of what the look has met
  marks a waiter still looking; `signal_wait` begins before it looks at what is pending; `wait4` and
  `waitid` before they look for a child to reap (`uspace_expect_child`). `sched_wait_block(chan, …)`
  takes its channel: a thread that waited for something else during its look has lost its begin and
  waits as before. Film 616 frames in 20 s, Go gate 39 of 39; 22 waiters were marked while they
  looked in a boot (their looks then found what they waited for). **The sleep port** (same day) has the three steps
  as `expect`, `wait`, `unexpect`: the sleeping lock (`core/rwlock.c`) and the wait queue expect only
  once a first look says they must wait, look again, and wait or take the expectation back, so a take
  with nobody in the way costs nothing more. Film 609 frames, gate 39 of 39. Left of 2b: the futex wait,
  whose look is the futex word (it goes with stage 3's buckets). A timed sleep has no waker and nothing to lose.
- **2c. The idle hart leaves the big lock alone.** An idle hart looks for a thread, arms its timer and
  sets `idle` under the scheduler lock only. It takes the big lock when it has a thread to resume that
  needs it (2d decides when that is) and for the page zeroing it does while idle, which keeps its own
  claim. Expected: most of the untagged 8% of held time, and a wake that reaches an idle hart without
  waiting for whoever is in the kernel.
  **Measured before building (2026-12-28, `idle_looks` in `/proc/schedlock`):** under a film in Firefox
  the idle harts took the big lock back 9,801 times in 20 s, 5,261 of them to find no thread, and waited
  0.25 s for it in all (of 28 s that all harts waited); on an idle desktop 41,248 times, 32,292 for
  nothing, 0.48 s. The harts are seldom idle under the load that matters, so this step's part of the
  wait is about 1%: it is worth building for the idle desktop and for 2d's sake, not for the film.
  **Built (2026-12-28), its first part:** an idle hart whose wait an interrupt ended asks, under the
  scheduler's lock alone, whether a thread waits to run, whether its timer is still armed and whether
  the harts are asked to park (`nothing_to_do`), and goes back to waiting when there is nothing, up to
  16 times in a row (`idle_until_there_is_work`). Film: 7,483 retakes in 20 s (9,801), 2,619 for nothing
  (5,261), 0.18 s waited (0.25); idle desktop 35,722 (41,248). The scheduler's lock is waited for, for
  the first time: 14,765 times in two minutes, 54 us the longest, never stuck. What still takes the big
  lock for nothing is a hart woken by its own tick: arming the timer asks the beat's hooks, which are the
  big lock's. Not built: the look for a thread and the arming themselves under the scheduler's lock.
- **2d. A switch carries no big lock.** A thread that blocks lets the big lock go before it switches and
  takes it again when it is resumed inside the kernel; a thread resumed to go straight back to user mode
  takes none. The scheduler lock is handed across the switch instead (taken by the thread that leaves,
  let go by the one that arrives, as Linux's run-queue lock is). Kernel threads take the big lock round
  their work. `klock_let_others_in`, `sched_hold` and the exit paths keep their meaning: exit still holds
  the big lock for all it does, and asks "is it on a hart?", "does it hold a lock?", "is its space alive?"
  under the scheduler lock, where those answers are now made. This is the step the K1, K13, K15, K17 and
  K18 history is about: it gets `exitrace`, `racestress`, `vforkexit`, `closing` and `raise-race` in a
  loop for hours on the board before the gate, with `minikern.onelock` as the other arm.
  **Built (2026-12-28), its first part:** the scheduler's lock is handed across the switch
  (`switch_keeping_the_mark`, `arrive`, `arrive_for_the_first_time`): the scheduling loop takes it to
  switch into a thread, a thread leaves holding it, and whoever arrives lets it go or, a thread back
  inside its entry, keeps it. That nobody claims a thread whose stack a hart still stands on no longer
  rests on the big lock. Nothing else changes yet: film 612 frames in 20 s, the scheduler's lock waited
  for 15,014 times (60 us the longest), gate 39 of 39. **Its second part, behind `minikern.switchfree` (same day):** a thread lets the big lock go before it
  switches away (`yield_to_scheduler`) and takes it again when it is resumed (`back_under_the_kernel_lock`,
  which also arms the hart's timer: the loop did that for it under the lock), and a hart between two threads
  holds no big lock (`run_without_the_kernel_lock`). One turn of the loop is one hold of the scheduler's lock
  (`run_one`: the claim, the hart's `current`, the address space, the switch, and the accounting of the
  thread that came back). What is not the scheduler's takes the big lock for itself: a thread that ended
  (`finish_the_ended`), one that is not simply resumed (`look_at_it`), an idle hart's arming and zeroing
  (`idle_once`). Rules that came with it:
  - **The loop never waits for the big lock with a process's table loaded** (`loop_takes_the_lock` unloads
    first), and whoever frees a table waits for the harts that still have it (`waited_for_it_to_unload`):
    a hart between two threads is no longer kept out by the freeing hart's hold of the big lock.
  - **Which table a hart has is recorded before it is loaded, with a fence**, and `sched_harts_with_space`
    fences before it reads: a hart that takes a mapping away either sees the record or made its change
    before the load.
  - **The tick's scheduler part is one entry**: it reads and changes what harts without the big lock
    change. Without it the counts' check found 432 false drifts in five minutes and "put them right".
  - **An idle hart asks whether a thread waits that it may run**, not whether any waits: a thread pinned
    to a busy hart kept the three others turning in the loop with interrupts off, and the board answered
    nothing (the first two trials).
  - **The process's exit is not made from inside an entry** (`sched_exit_thread` in three parts): the
    exit stress showed five entries nested in it, the lock held with interrupts off across all of
    `uspace_exit`.
  - A hart stuck two seconds on the scheduler's lock says so on the raw console (`SCHED LOCK STUCK`).
  Each hart changes over by itself (`loop_free`) when the option is read, and a thread goes by the hart
  it leaves and the hart that resumes it. Measured with the switch on: warm loads of onet.pl 27 and 27 s
  (26 to 28 without), the big lock held 10 s of each as before; eight stress programs (exits, races,
  threads, futexes, polls, descriptors passed, vfork) 50 rounds of 50 in twenty minutes, no drift, nothing
  stuck. **It does not make a page faster by itself**: a resumed thread queues for the big lock once more,
  where before the hold was passed to it. The gain needs a return to user mode that takes no lock
  (stage 1's plain return, built and off) and 2e.
- **2e. Wakes from outside the big lock.** With 2b and 2d a wake needs the scheduler lock only: the
  futex wake that finds somebody, the lockless vsync interrupt's wake of the flip watcher, a timer
  interrupt's wakes of sleepers whose time has come (the tick's scheduler part runs under the scheduler
  lock; the beat's hooks keep the big one).

  **Built (2026-12-28):**
  - *The tick's scheduler part under the scheduler's lock* (`sched_tick` is one entry; see 2d). The timer
    interrupt itself is still taken under the big lock: its beat hooks and the way back to user mode are
    the big lock's.
  - *A futex wait in three steps and a futex wake under the scheduler's lock alone*, behind
    `minikern.wakefree` (off by default). `sched_futex_expect_user` says what the thread will look at
    before it reads the word, a wake marks who has said so and not yet slept (`mark_the_expecting`), and the
    sleep then does not happen (`a_wake_came_first`; a thread whose expectation was overtaken by another
    wait is treated as woken and looks again). The trap handler's short way then makes a private
    `FUTEX_WAKE` that finds somebody without the big lock (`sched_futex_wake_user_free`). The requeue is an
    entry. With it on: 374,000 such wakes in a quarter of an hour of stress and a film, 1,605 waiters marked
    before their sleep, 2 sleeps not made, no test failed.
  - *A poke taken in kernel mode asks for no lock* (`a_poke_in_the_kernel`, always on): its handler only
    clears the pending bit, and the question it raises is the loop's.
  With `switchfree` and `wakefree` both on: eight stress programs 24 rounds of 24 and 20 of 20, a film at
  605 frames in 20 s, warm page loads 28 s. **Neither makes the film or a page faster**: what the big lock
  is held for under a browser is system calls (stage 3) and the way back to user mode (stage 1).
  **Two things this step named are left out, on purpose** (2026-12-28):
  - *The vsync interrupt's wake of the flip watcher.* The watcher does not want the vsync's moment: the
    controller clears its commit bit a little after it, so the watcher sleeps to 150 us past the next vsync
    by the clock (`next_look`), and a wake at the interrupt would find the flip not yet taken. Every flip is
    taken on time as it is (60.0 a second, none late).
  - *A timer interrupt that takes no big lock.* Its scheduler part is under the scheduler's lock already;
    what would be saved is the wait for the big lock before a due sleeper is made runnable. The woken thread
    then waits for the same lock to run (a kernel thread always; a program's thread to finish its call and
    its way back), so the sleeper would be runnable sooner and running no sooner.
  **What stage 2 as built shows:** the scheduler no longer needs the big lock, and nothing got faster,
  because every thread still needs it for the rest of its system call and its return to user mode. The
  held time under a browser is system calls and that return (`refs/minikern/2026-12-28-what-a-wake-costs.txt`):
  the gain is in stage 3 (calls that need only their object's lock) and stage 1 (a return that takes none),
  and `switchfree` and `wakefree` stay off until one of those makes them pay.
  **Both made the default the same evening** (the goal asked for 2d and 2e finished, and a path that is
  never run is not finished): after three clean stress hours as options (149 and 302 rounds of the eight
  programs, no fail, no stuck lock, no order breach, no nested entry, no drift), the kernel runs them
  unless `minikern.switchheld` or `minikern.wakeheld` says otherwise. Those two are the controls and the
  way back; `minikern.onelock` still turns the whole split off (as it stood that hour; see the next note). On the default boot: gate 39 of 39, a film
  at 605 frames in 20 s, a test-mode hibernation written and carried on from.
  **The old scheduling loop removed (same evening, the goal's dead-code clause):** `sched_run` is the free loop
  alone. With the loop went `minikern.onelock` and `minikern.switchheld` (they fell back to it),
  `claim_runnable`, `let_go_of`, `off_its_hart` and the `idle_looks` counts. `minikern.wakeheld` stays as the
  control for stage 2e. The way back is the commit before this one.
  **Found on the way, not from this work:** under the exit-heavy stress loop the board leaves a quarter to
  two fifths of one-a-second pings unanswered, on this morning's kernel (101 of 260) as on today's (71 of
  260 by default, 79 with both switches). Looked into the same day: it is not the lock (the longest hold under the
  stress is 11 ms, the longest wait 22 ms), the replies that come take 0.4 ms, the driver and the stack
  count no drop, and pings from the board outward lose none. The loss also showed with the board idle
  (9 of 40) and not at all a little later (0 of 30), while the bridge that carries the board's console
  lost 9 of 20 of its own. So the requests are lost before the board counts them: the link, not the
  kernel, as far as these counters can say.

Order: 2a, 2b, 2c, 2d, 2e. 2a to 2c change no one's wait for the big lock by much and are there to make
2d small; 2d and 2e are where the held time should fall (the switch, the wakes, the idle looks: about a
third of it under a film).

### Stage 3: the plumbing

With stages 1 and 2, a system call that touches only one object needs only that object's lock and the
scheduler's:

- futex wait and wake by bucket (the short way's counts become the bucket's queue);
- pipes and unix-socket streams: a lock a pipe or socket pair, readiness told through stage 2's wakes;
- `epoll_pwait` and `ppoll`: the instance's lock, the look under the objects' locks.

**The default since 2026-12-29** (`minikern.waitheld` turns it off). Measured that day, an hour of the stress on
each boot with a ping a second timed: with it 151 rounds, 0 failures, 2,286,969 waits without the kernel lock;
without it 149 rounds, 0 failures. On both, every unanswered ping fell in the reboot at the start (27 and 78
seconds of it) and none while the stress ran. The "ping loss overnight" that kept it off was therefore not
this option's: the four-hour run of 2026-12-28 was not timed, and the losses since then are all boots.

**Measured 2026-12-29 with the new default, for the next step.** Kernel lock held, of 10 s on the desktop: idle
0.6 s; the film in VLC 2.2 s; the WebCam program at 640x480 uncompressed 1.8 s. With the film and the camera
together the lock was held 6.9 s of 20 and waited for 14.3 s. The largest holder then was not a system call: it
was the kernel's own stream threads resumed after their sleep (`yield_to_scheduler`, 37,000 holds, 2.1 s), which
are the keyboard's, the USB sound's and the USB camera's, each doing its copying and its look at the
controller's events under the kernel lock every 2 ms; after it the trap handler's interrupts (0.9 s), `ioctl`
(0.7 s), the shared areas' sync (0.7 s) and `read` (0.4 s).

That largest holder was a fault, not a design limit: the camera's thread copied each packet into the picture a
byte at a time. With the copy made word-wise (`core/uvc.c`) and the camera alone at 640x480 uncompressed, 10 s
show: the timer's interrupts 0.28 s (53,000 holds of 5 µs), **the three stream threads together 0.24 s** (10,900
holds of 22 µs), the scheduler's own entry 0.16 s, `read` 0.10 s (the picture copied out, 2,300 holds of 42 µs).
So the stream threads are not worth taking off the kernel lock now. What is left under the film is spread over
`ioctl`, the shared areas' sync and `read`, none of them a single long hold; the next step is chosen from a
film-only count by site after this change, not from the numbers above.

**That count, and the step it chose (2026-12-29).** The film alone, 20 s: held 4.47 s, waited for 8.26 s. By
site: the timer's interrupts 0.73 s (128,000 holds), **the shared areas' cache flush 0.66 s** (9,300 holds of
71 µs: the display server's "fresh" requests for the pictures it and the programs drew, 460 a second), `ioctl`
0.64 s (46,000 holds of 14 µs), the scheduler's entry 0.50 s, an idle hart taking the lock back 0.30 s, the
stream threads 0.24 s. The flush is a store to the cache controller for each line and needs nothing the lock
guards, so it is made with the lock let go (`kernel/areas.c`, `flush`). After: held 4.00 s, waited for 6.96 s,
the film still 604 frames in 20 s. What is left is the timer's interrupt, the scheduler's entry and the idle
retake, which are one subject (how a hart enters the scheduler), and `ioctl` in many short holds.

**K4.2's own test, run 2026-12-29** (Firefox from a fresh profile on a heavy page for 60 s, `/proc/klocklong`
counting holds over 5 ms, `tests/userland/lateness` beside it plain and at real-time priority 30). Before:
holds of 36.0 ms (the first open of the video unit after a boot: its power domain waited for with a spin),
30.9 ms (a 32 MiB area mapped into the kernel a page at a time), 14.9 ms twice and 9.7 ms three times (the timer's
interrupt waiting for the scheduler's lock, held through a line printed on the serial console); the real-time
sleeper woken up to 83 ms late, twice over 20 ms. After the four fixes: **the longest hold 14.8 ms, the
scheduler's lock never waited for more than 0.13 ms, and the real-time sleeper never over 13.8 ms late in two
runs** (27 to 34 wakes of 5,800 over 5 ms). A sleeper at ordinary priority is still up to 53 ms late once a
run, behind a browser that wants every hart. The 14.8 ms hold is what is left under a frame's 16.7 ms, with
little room.

**The same test later that day, after two more fixes.** The 14.9 ms hold was the video unit's memory being
zeroed for a new film in one piece (memory past the caches); the real-time sleeper's late wakes with no long
hold to blame were a wake that marked busy harts and interrupted none of them. With the memory zeroed in
pieces and one busy hart interrupted for a real-time thread just woken, three runs in a row: **the longest
hold 5.5 ms** (a `clone`), the scheduler's lock never waited for over 0.1 ms, **the real-time sleeper's worst
wake 13.8, 14.8 and 8.8 ms**, none over 20 ms. The ordinary-priority sleeper's worst is 34 to 42 ms, which is
the fair scheduler sharing four harts with a browser that wants them all, not a hold.

**What the ordinary-priority lateness is, measured (2026-12-29, evening).** `/proc/sleeps` under the browser's
start: a sleeper is told of its deadline 84 µs late on average (28 ms at worst) and then waits for a hart 109 µs
on average, **57 ms at worst**. The harts are not free because the kernel lock is taken 39,000 times a second
there and seven takes in ten find it held. Who holds it, by the tag of the hold: store and load **page faults
3.4 s** (350,000 of them, 10 µs each), **`mmap`, `munmap` and `mprotect` 3.9 s**, the timer's interrupt 2.7 s,
`ioctl` 1.0 s, `epoll_pwait` 0.6 s, `openat` 0.4 s. So what keeps an ordinary thread waiting is no longer a
long hold: it is a browser's eight processes changing and faulting their address spaces one at a time. **The
step that would move it is a lock for each address space** (faults and mappings of different programs side by
side), which is a stage of its own and not one of stage 3's three (futex, `epoll`, socket pairs).

**What this says of the rest of stage 3.** `epoll_pwait` and `ppoll` together held the lock 0.09 s of 20 under
the film, unix-socket pairs less: by the measurement none of them is worth its own lock now. What is left of
the kernel lock's time is the timer's interrupt, the scheduler's entry and an idle hart taking the lock back
(one subject: how a hart enters the scheduler), and `ioctl` in many short holds, none over a frame.

**Step 1, built 2026-12-28 behind `minikern.waitfree` (then off by default), on Matt's word that day ("Not yet:
start stage 3"):** a private `FUTEX_WAIT` with no timeout sleeps and wakes with no kernel lock at all. The trap
handler's short way says what it expects, reads the word under its guard and sleeps under the scheduler's lock
(`sched_futex_wait_user_free`); the thread, resumed, does not take the kernel lock (`stays_free`). What the way
back would have looked at (an end, a freeze, a preemption, a signal) is looked at under the scheduler's lock,
under which signals are raised; anything found, or a sleep no wake ended, and the call is finished under the
kernel lock as the long way finishes it (`trap_finish_under_the_lock`, `fastcall_finish`). Figures and what
they say of the next steps: `refs/minikern/2026-12-28-where-the-held-time-is-before-stage-3.txt`. It moves
little under a film (18,000 of 357,000 resumes in 20 s are waits of this kind). **Step 2, the same night:
timed waits too.** The lock is then held 11.3 to 11.5 s of 20 under the film where it is 12.1 to 12.4 without,
and 12,000 of 97,000 futex calls are left under it. It showed what the kernel lock had been guarding without
saying so: the sleepers' deadlines were read by the timer's arming under the kernel lock alone, and a thread
that enters its deadline under the scheduler's lock raced it (a film at 100 to 400 frames of 600 until
`sched_arm_timer` worked its answer out under the scheduler's lock). **Whatever a step takes out from under
the kernel lock, every reader of what it writes must be found first.** Next: `epoll_pwait` and `ppoll`, then
the socket pairs.

Each is its own step with its own control and its own before-and-after figures. The filesystem, the
network stack, devices, address spaces and process life stay under the big lock: they are a tenth of a
browser's held time and the place where a mistake costs data.

### Stage 4: a lock for each address space (plan K4.3)

**Proposed 2026-12-29; approved in the panel 2026-12-31. Step 4a is in, and 4b behind `minikern.spacelock` (off: stressed for an hour and measured, it is sound and by itself no gain), both 2026-12-31; 4c to 4e are not started.**

*Step 4a as built.* `kernel/mem.c`: a spinning lock of the allocator's own around every allocation, free and share
count, with the hart's interrupts off while it is held; the old "is anybody else in here" flag stays inside it as the
check that it works. `/proc/allocator` gives takes, waits and collisions. On the board: 437,000 takes through a boot,
the Go gate and the desktop, 0 waits (everything still comes through the kernel lock), 0 collisions. The counters
the fault path bumps are not yet per-hart or atomic: that goes with 4b, which is what needs it.

*Step 4b as built, and how it differs from the plan above.* The plan had every path that changes a process's regions or
table take the process's lock where it does so: 74 places. What is built has one rule in their place: **whoever holds
the kernel lock holds the lock of the process it runs as**, from the take to the give (`klock_set_companion`; the lock
is found by the page table's root, so a `vfork` child has its parent's). It rests on a process's regions and table
being changed only by its own threads, or when it has none left; `kernel/uspace.c` says so where the locks are, and a
new path that reaches into another live process must take that lock itself. The one path that takes the process's lock
alone is `uspace_fault_without_the_lock`: a load or a store on an absent page of an ordinary private region with no
file, where no 2 MiB page would be given, memory is not short and there is no swap. The counts it bumps are its own
and atomic. On the board, as a trial boot with the option on: a boot to the desktop, the Go gate's 40 checks against the
running system, `mapguard` eight times under a parallel load and two native windows: 49,356 faults served with no
kernel lock and 11,337 declined to the long way, the allocator's lock waited for 670 times of 544,523 (it is now really
shared) with 0 collisions, 0 lock-order breaches.

*Step 4b, stressed and measured (2026-12-31, the same night).* **It holds, and by itself it does not move the figure
the stage is judged by. It stays off.**

- *The hour of stress, with the option on:* 2,113 rounds in 3,600 s, each `mapguard` beside a checksum of three large
  programs, a walk of `/usr/lib` and `lpstat`, the checksums compared with the first round's: no failure, nothing
  odd. 1,715,896 faults served without the kernel lock, 150,636 declined; the allocator's lock waited for 86,731
  times of 37.5 million, 0 collisions; 0 lock-order breaches, 0 unmarked changes, 0 stuck locks.
- *A test of its own,* `tests/userland/faultrace`: four threads store into their own places of the same 192 fresh
  pages at the same moment (a page backed twice loses one thread's stores) while two others map, write, change the
  rights of and unmap regions of their own, and every sixteenth round forks a child that checks the pages. Linux
  passes it (the reference); the board passes it three times of three with the option on, 300 rounds each, some
  300,000 faults of it through the short path.
- *The shared-area checks* (`tests/areas/run_on_board.sh`) with the option on: all pass.
- *K4.2's test, twice each way* (a browser from a fresh profile on a heavy page for 60 s, `tests/userland/lateness`
  plain and at real-time priority 30 beside it):

  | | option off | option on |
  |---|---|---|
  | fresh-page faults under the kernel lock | 303,000 and 321,000 (3.4 and 3.6 s) | 44 and 54 |
  | fresh-page faults served without it | 0 | 322,000 and 337,000 |
  | kernel lock held, of 60 s | 30.5 and 30.4 s | 28.6 and 29.3 s |
  | kernel lock waited for | 45.9 and 45.7 s | 41.6 and 45.1 s |
  | ordinary sleeper, worst wake | 40.6 and 40.8 ms | 39.1 and 50.7 ms |
  | ordinary sleeper, average wake | 0.45 and 0.48 ms | 0.55 and 0.63 ms |
  | ordinary sleeper, wakes over 5 ms / over 20 ms | 54 / 2 and 69 / 3 | 87 / 5 and 97 / 10 |
  | real-time sleeper, worst wake | 6.5 and 8.5 ms | 9.9 and 12.1 ms |

  Nearly every fresh-page fault left the kernel lock, and the lock is held about 5% less. But it is still wanted
  three quarters of the time by somebody, so what the faults gave up was taken by whoever waited next, and the
  sleeper is no earlier: its worst wake is the same within what two runs can tell, and its average and its count of
  late wakes are a little worse with the option on, both runs. Why worse is not known. Two candidates, neither
  tested: a fault on the short path spins for its process's lock with interrupts off for as long as a thread of
  the same process holds the kernel lock, where it used to queue for the kernel lock in its turn; and 64 locks for
  some thirty processes means two processes often share one.
- *What this says about the plan:* the 15 ms is not to be had from faults alone. `mmap`, `munmap` and `mprotect`
  (3.9 s of the 60, step 4d) and the file pages (145,000 faults, 0.9 to 1.6 s, step 4e) are still under the kernel
  lock, and so is every system call. Step 4b is the ground 4c and 4d stand on, not a gain by itself.

*Found on the way, and not this step's:* **a program started while all 512 thread slots are in use can hang for
ever with one thread**, asleep on a futex nobody will wake, and the shell that waits for it hangs with it and stops
reaping its other children. Seen with the option on and reproduced with it off (a script that started three
programs a round and never waited for them: "all 512 thread slots are in use" after two minutes, forty zombies
under a stuck shell). The first stress of this step was that script, and its hangs were taken for a fault of the
new lock for half an hour.

*Why.* After stage 3 the longest hold under a browser's start is 5.5 ms and a real-time sleeper wakes within 15 ms, but
an ordinary-priority sleeper is still 34 to 46 ms late under the same load. Measured that day: the kernel lock is taken
about 39,000 times a second and 70% of the takes wait; of 60 s its holders are page faults (3.4 s), `mmap`, `munmap` and
`mprotect` (3.9 s) and the timer interrupt (2.7 s). A browser is a dozen processes faulting and mapping at once, and each
of those is work on **one process's own** tables that waits behind every other process's.

*What a fault or a mapping touches* (from `kernel/src/kernel/uspace.c` and `mem.c`, read 2026-12-29):

| What | Whose | Today kept by |
|---|---|---|
| the regions (`vma` set) and the page table | one process's | the kernel lock |
| the frame allocator and its share counts (`pmm`) | everyone's | the kernel lock; `enter_the_allocator` only **counts** a second hart inside, it does not keep it out |
| pages of files (the file cache) and of swap | everyone's | the kernel lock |
| reclaim (the clock that pages out when memory is short) | walks **other** processes' tables | the kernel lock |
| telling other harts a mapping went (`published_removal`) | the process's threads on other harts | the kernel lock |
| a dozen counters (`handled_faults`, `demand_pages`, `cow_copies`, ...) | everyone's | the kernel lock |

*The lock.* One spinning lock in each `struct uproc`, taken for a fault of that process and for its `mmap`, `munmap`,
`mprotect`, `brk` and `madvise`. Under it: the regions and the page table. It is a spinning lock because a fault is
short (about 4 µs a page) and may be taken where nothing can sleep.

*The order* (outermost first), added to the one stage 2 fixed: **kernel lock → address-space lock → allocator lock →
scheduler lock.** Never two address spaces' locks at once: `fork` and reclaim, which reach into another process, keep the
kernel lock.

*The steps*, each behind an option that is off until it has passed, as stages 1 to 3 were:

| Step | What moves out of the kernel lock | What it needs first | Expected |
|---|---|---|---|
| 4a | nothing: the allocator gets a real lock of its own, and the counters become per-hart or atomic | — | no gain; it is what 4b stands on |
| 4b | a fault on a **private page with nothing behind it** (zero-fill): the commonest fault of a browser's heap | 4a | most of the 3.4 s |
| 4c | copy-on-write of a page nobody else shares any more, and of one that is shared (the share count is the allocator's) | 4b | the rest of the anonymous faults |
| 4d | `mmap` and `munmap` of anonymous memory, `mprotect`, `brk` | 4b; the removal's word to other harts sent under the address-space lock | most of the 3.9 s |
| 4e | faults on file pages and on swap | a lock of the file cache's own: a stage of its own size | decided after 4d is measured |

Every other path (file-backed mappings, shared areas, `fork`, `exec`, exit, reclaim, the GPU's and the video unit's
mappings) takes the kernel lock **and** the address-space lock, so that it is safe against 4b to 4d from the first day
and is moved, or not, by what is measured.

*What can go wrong, and what catches it.*

- **Two harts backing one page** (the fault `back_one_page`'s long comment is about): both now hold the same process's
  lock, so the test and the act are one step again. `tests/userland/mapchurn` and the thread stress are its tests.
- **Reclaim paging out a page a fault is filling.** Reclaim keeps the kernel lock and must also take the victim's
  address-space lock, with `trylock` and a skip when it is taken (never waiting: it would be two address-space locks).
- **A removal another hart has not heard of.** `munmap` under the address-space lock alone must have told every hart
  running that process before the frames go back to the allocator, exactly as now; `minikern.tlbeveryone` stays as the
  cross-check.
- **Lock order.** The order checker of stage 2 (`lock_order_breaches`) learns the two new locks.

*How it is judged.* K4.2's own test (a browser on a heavy page for 60 s, `/proc/klocklong`, `tests/userland/lateness`):
the ordinary-priority sleeper within 15 ms where it is 34 to 46; then the Go gate, the shared-area checks
(`tests/areas/run_on_board.sh`), a native window opened, and the one-hour stress with each step on, before it becomes the
default. Each step is one commit with its own numbers.

*What the faults are* (measured 2026-12-29 with `/proc/faults`, which counts and times each kind; K4.2's test, a browser
on a heavy page, both of its runs, about two minutes):

| Kind | Faults | Time | Each | Share of the time |
|---|---|---|---|---|
| a fresh page (zero-filled) | 287,328 | 3,769 ms | 12 µs | 77% |
| a file's page | 124,395 | 1,025 ms | 6 µs | 21% |
| copy-on-write | 14,911 | 80 ms | 5 µs | 2% |
| stale (another hart had mapped it) | 1,595 | 6 ms | 3 µs | under 1% |
| back from swap | 0 | | | |

So step 4b alone is three quarters of the fault time, copy-on-write (4c) is hardly worth a step of its own and can ride
with 4b, and file pages (4e) are a fifth: worth doing, after the rest. A fresh page's 12 µs is mostly the zeroing of the
page and the look for memory to reclaim, both of which leave the kernel lock with it.

*Known since 2027-01-01:* the timer interrupt's share was worth taking first. `minikern.freetick` (the tick taken in a
program under the scheduler's lock alone) was run that night for the first time. (A gain for a film in Firefox was
claimed here at first and withdrawn: counted once the browser has settled, the film is the same with it and without.)
What it gives is the paragraph below. It is the default now (`minikern.tickheld` is the control); `kernel/CLAUDE.md` has what it was tested with.
**And it is what the ordinary sleeper was waiting for.** K4.2's test on the kernel that has it as its default, two runs
(a browser from a fresh profile on a heavy page for 60 s): the ordinary-priority sleeper's worst wake **14.8 and 12.2 ms**,
none over 20 ms (40 and 50 over 5 ms of 5,760), where it was 40.6 and 40.8 ms the same night without it; the real-time
sleeper 7.7 and 8.6 ms; the lock held 29 s and waited for 39 s of the 60, as before. A sleeper is woken by a tick, and a
tick that had to wait its turn for the kernel lock behind a browser's faults and calls was the lateness. So stage 4's
figure (15 ms) is reached by the tick, not by the lock for each address space, whose steps 4c to 4e would still take
work off the kernel lock but are no longer what this figure needs.

*Not known yet, and said so:* whether the timer interrupt's 2.7 s is better taken first (`minikern.freetick` is written,
off, and has not run on the board); and how much of `mmap`/`munmap`'s 3.9 s is anonymous memory (4d) and how much is
files and shared areas, which stay under the kernel lock.

## 5. What is deliberately not in it

- **The direction for the run queues (Matt, 2026-12-28, after the measurement below): "use per-core queues
  with selective work-stealing, cluster/domain awareness, and push/pull load balancing rather than either a
  raw global lock or isolated per-core FIFOs."** So the end state is a queue a hart, done properly, and
  neither of the two variants measured below is it: the one queue is the "raw global" one, and the four
  queues built that day are close to the isolated kind (they balance only when a thread wakes and take from
  another queue only when their own is empty), which is why a film got worse with them. What the proper
  form adds, each piece to be measured on the film and the page against the one queue:
  - **push at a wake**: a woken thread goes to an idle hart if there is one (its last hart first when that
    one is idle: its cache is warm), and only otherwise waits in its last hart's queue;
  - **pull when idle, selectively**: an idle hart takes from the busiest queue, the thread that has waited
    longest and has not just run there (a thread that ran a moment ago is worth leaving for its hart);
    never one its mask of harts forbids;
  - **balance from time to time**: at the tick, a hart whose queue is two shorter than the longest pulls
    one over, so that a long queue does not stay long while every hart is busy;
  - **domains**: the JH7110 has one (four like harts under one shared second-level cache), so every hart
    is every other's neighbour; the queues are grouped by domain all the same, so that a machine with two
    clusters would steal inside a cluster first;
  - a lock a queue, once stage 2 has made the scheduler's lock: the queue's lock is that lock split by hart.
  **Built and measured the same day, in two forms** (push to an idle hart at a wake, pull from the longest
  queue when empty, domains; then without the tick's balance and with a woken thread taking its hart from
  one well ahead of it, as Matt's note asked): the film in Firefox gets 300 and 347 frames out of the
  decoder in 20 s where the one queue gets 628, the page loads in the same 36 s. **A queue a hart cannot pay
  here before stage 2**: its gains are a pick without a shared lock and a warm cache, and today every pick,
  wake and switch is under the one kernel lock either way, so what the queues add is only the wait for
  "its" hart. They stay behind `minikern.runqueues=4` and are measured again once the scheduler has a lock
  of its own (figures: `refs/minikern/2026-12-28-one-run-queue-against-four.txt`).
- **Measured, 2026-12-28, at Matt's word ("two variants ... I need numbers")**: one queue against a queue
  a hart (`minikern.runqueues=4`), two boots each, `refs/minikern/2026-12-28-one-run-queue-against-four.txt`.
  The film in Firefox: the video unit gives out 31 frames a second with one queue and 17 to 25 with four;
  a woken thread waits 120 µs for a hart against 190; threads change hart at 42% of resumes against 28%.
  A page to its screenshot: 34 s either way. One queue stays the default; the other stays behind its
  option, a simple form of it (it balances only at a wake).
- No per-CPU run queues, no work stealing, **to begin with**: four harts and one queue keep the fairness the
  fair class was tuned for and leave no hart idle while a thread waits elsewhere. **If one queue is not
  enough** (the scheduler lock itself shows as waited for once stage 2 is in), **the next step is a second
  queue, two harts to each** (Matt, 2026-12-28: "introduce 2nd queue and organize 2 cores per queue"): two
  streams, each with its own lock, a thread kept in the one it last ran in and moved only when the other
  stream's harts would stand idle. The run queue is kept behind a narrow interface from stage 0 on so that
  this is a change of that one piece. Mainstream schedulers go further (a queue a core, balancing between
  them) for dozens of cores and for cache warmth; pinning needs none of it, a thread's mask of harts is
  looked at when a hart picks, as it is now.
- No change to who may sleep where, to `sched_hold`, or to the device and filesystem locks above the big
  lock (`irqwait_device`, the rwlocks).
- No lock-free structures beyond single words.

## 6. How each stage is judged

- The figures of section 1, same film, same page, before and after, with the stage's control as the other
  arm on the same boot image.
- `test/hil/stress.py` (racestress, allocstress, exitrace, the Go mix) and `soak.py`, watching `KLOCK STUCK`,
  `RWLOCK STUCK`, `sched_lost_deadlines`, `sched_overdue_wakes`, `sched_missed_pokes`, `count_drifts`.
- `tests/userland`: futex, pthread, signal, fastcalls, pollwait, lateness, vforkexit, closing, mapguard,
  memory, time; libc-test's `raise-race` in a loop (the test that found the last three races here).
- The Go gate before every commit, as always; the deep tier is not touched by this.
- A new host test for the run queue and the wait queues of stage 0 (pure code, against a model), since
  `sched.c` itself has no host test.

## 7. Order and size

Stage 0, then 1, then 2, then 3's steps one at a time; each lands only with its figures and its controls.
Stage 0 and 1 are days; stage 2 is the large one (the hand-over, the sleepers' order, exit) and gets its own
review before it is deployed; stage 3 follows the measurements of what is left.
