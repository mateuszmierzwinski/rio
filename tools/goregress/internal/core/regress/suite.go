package regress

import (
	"context"
	"time"
)

// pollInterval is how often the readiness wait asks the board again.
const pollInterval = 3 * time.Second

// timeLayout stamps the report (UTC, second precision).
const timeLayout = "2006-01-02T15:04:05Z"

// Deps are the ports a Suite runs on. Power may be nil when no run boots.
type Deps struct {
	Board  Board
	Prober Prober
	Power  Power
	Clock  Clock
}

// suite is the Suite over Deps and a Baseline.
type suite struct {
	deps     Deps
	baseline Baseline
	host     string // the board's address, for HTTP checks
	nanog    string // the file the NanoG check edits
}

// NewSuite returns the suite that checks baseline on the board at host.
// nanogPath is the scratch file the NanoG check may create and remove.
func NewSuite(deps Deps, baseline Baseline, host, nanogPath string) Suite {
	return &suite{deps: deps, baseline: baseline, host: host, nanog: nanogPath}
}

// Run boots when asked, waits for the board, then runs every check.
func (s *suite) Run(ctx context.Context, opts RunOptions) (Report, error) {
	report := Report{Board: opts.Board, Booted: opts.Boot, StartedAt: s.stamp()}
	if err := s.prepare(ctx, opts); err != nil {
		report.FinishedAt = s.stamp()
		return report, err
	}
	for _, check := range s.checks() {
		report.Results = append(report.Results, s.timed(ctx, check))
	}
	report.FinishedAt = s.stamp()
	return tally(report), nil
}

// prepare power-cycles (when opts.Boot) and waits until the board is ready.
func (s *suite) prepare(ctx context.Context, opts RunOptions) error {
	if opts.Boot {
		if s.deps.Power == nil {
			return ErrNoPower
		}
		if err := s.deps.Power.Cycle(ctx); err != nil {
			return err
		}
	}
	return s.waitReady(ctx, opts.ReadyTimeout)
}

// waitReady polls until rc-status answers with every baseline service
// started. When the timeout passes with the board answering but a service
// still down, it returns nil: the checks then run and the report names the
// service. Only a board that never answered is ErrNotReady.
func (s *suite) waitReady(ctx context.Context, timeout time.Duration) error {
	deadline := s.deps.Clock.Now().Add(timeout)
	for {
		answered, started := s.ready(ctx)
		if started {
			return nil
		}
		if !s.deps.Clock.Now().Before(deadline) {
			return readyVerdict(answered)
		}
		if err := s.deps.Clock.Sleep(ctx, pollInterval); err != nil {
			return err
		}
	}
}

// readyVerdict is the wait's outcome at its deadline.
func readyVerdict(answered bool) error {
	if answered {
		return nil
	}
	return ErrNotReady
}

// ready says whether the board answered rc-status and whether every
// baseline service in it has started.
func (s *suite) ready(ctx context.Context) (answered, started bool) {
	out, err := s.deps.Board.Run(ctx, "rc-status")
	if err != nil || out.ExitCode != 0 {
		return false, false
	}
	return true, len(NotStarted(ServiceStates(out.Stdout), s.baseline.Services)) == 0
}

// checks builds every check of the baseline, in report order.
func (s *suite) checks() []Check {
	out := []Check{&servicesCheck{board: s.deps.Board, wanted: s.baseline.Services}}
	for _, h := range s.baseline.HTTP {
		out = append(out, &httpCheck{prober: s.deps.Prober, host: s.host, want: h})
	}
	for _, c := range s.baseline.Commands {
		out = append(out, &commandCheck{board: s.deps.Board, want: c})
	}
	token := "goregress-" + s.deps.Clock.Now().UTC().Format("20060102T150405")
	return append(out, &nanogCheck{board: s.deps.Board, path: s.nanog, token: token})
}

// timed runs one check and records how long it took.
func (s *suite) timed(ctx context.Context, check Check) Result {
	start := s.deps.Clock.Now()
	r := check.Run(ctx)
	r.DurationMS = s.deps.Clock.Now().Sub(start).Milliseconds()
	return r
}

// stamp is the clock's time in the report's layout.
func (s *suite) stamp() string { return s.deps.Clock.Now().UTC().Format(timeLayout) }

// tally fills the counts and the verdict from the results.
func tally(r Report) Report {
	for _, res := range r.Results {
		if res.Pass {
			r.Passed++
		} else {
			r.Failed++
		}
	}
	r.Pass = r.Failed == 0 && r.Passed > 0
	return r
}
