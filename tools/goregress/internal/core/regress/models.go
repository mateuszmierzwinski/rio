package regress

import "time"

// CommandResult is what one command run on the board gave back.
type CommandResult struct {
	Stdout   string
	Stderr   string
	ExitCode int
}

// TerminalStep is one exchange with a program on a terminal: Send is typed,
// then the step waits until the screen shows WaitFor ("" waits for nothing).
type TerminalStep struct {
	Send    string
	WaitFor string
}

// CommandExpectation is one health check of a program: the command, the exit
// status it must give, and text its standard output must contain ("" = any).
type CommandExpectation struct {
	Name       string
	Command    string
	WantExit   int
	WantStdout string
}

// HTTPExpectation is one endpoint that must answer: the path on the board, the
// status and text the body must contain ("" = any).
type HTTPExpectation struct {
	Name     string
	Port     int
	Path     string
	WantCode int
	WantBody string
}

// Baseline is what must keep working (docs/gpu/go-regression.md).
type Baseline struct {
	Services []string
	HTTP     []HTTPExpectation
	Commands []CommandExpectation
}

// Result is the outcome of one check.
type Result struct {
	Name       string `json:"name"`
	Pass       bool   `json:"pass"`
	Detail     string `json:"detail"`
	DurationMS int64  `json:"duration_ms"`
}

// Report is one run of the suite, as written to JSON.
type Report struct {
	Board      string   `json:"board"`
	Booted     bool     `json:"booted"`
	StartedAt  string   `json:"started_at"`
	FinishedAt string   `json:"finished_at"`
	Pass       bool     `json:"pass"`
	Passed     int      `json:"passed"`
	Failed     int      `json:"failed"`
	Results    []Result `json:"results"`
}

// RunOptions shapes one run of the suite.
type RunOptions struct {
	// Board names the board in the report (its address).
	Board string
	// Boot power-cycles the board first and waits for it (plan B6.2).
	Boot bool
	// ReadyTimeout bounds the wait for SSH and for every service to start.
	ReadyTimeout time.Duration
}
