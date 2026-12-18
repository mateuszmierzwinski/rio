package daemon

import (
	"strconv"
	"strings"
	"syscall"
	"time"
)

// signals are the names a schedule or --signal may use.
var signals = map[string]syscall.Signal{
	"HUP": syscall.SIGHUP, "INT": syscall.SIGINT, "QUIT": syscall.SIGQUIT, "KILL": syscall.SIGKILL,
	"USR1": syscall.SIGUSR1, "USR2": syscall.SIGUSR2, "TERM": syscall.SIGTERM, "ALRM": syscall.SIGALRM,
	"CONT": syscall.SIGCONT, "STOP": syscall.SIGSTOP,
}

// defaultRetry is the schedule without --retry: TERM, five seconds, KILL,
// five seconds.
const defaultRetry = 5

// ParseSignal reads a signal by name (with or without SIG) or number.
func ParseSignal(s string) (syscall.Signal, error) {
	if n, err := strconv.Atoi(s); err == nil && n > 0 && n < 65 {
		return syscall.Signal(n), nil
	}
	if sig, ok := signals[strings.TrimPrefix(strings.ToUpper(s), "SIG")]; ok {
		return sig, nil
	}
	return 0, ErrBadSignalName
}

// ParseRetry reads a stop schedule: a bare number of seconds means
// sig/N/KILL/N; otherwise signal/seconds pairs, as TERM/30/KILL/5.
func ParseRetry(s string, sig syscall.Signal) ([]RetryStep, error) {
	if s == "" {
		s = strconv.Itoa(defaultRetry)
	}
	if n, err := strconv.Atoi(s); err == nil && n >= 0 {
		d := time.Duration(n) * time.Second
		return []RetryStep{{sig, d}, {syscall.SIGKILL, d}}, nil
	}
	return parseSteps(strings.Split(s, "/"))
}

// parseSteps reads signal/seconds pairs.
func parseSteps(parts []string) ([]RetryStep, error) {
	if len(parts)%2 != 0 {
		return nil, ErrBadRetry
	}
	var steps []RetryStep
	for i := 0; i < len(parts); i += 2 {
		sig, err := ParseSignal(parts[i])
		n, err2 := strconv.Atoi(parts[i+1])
		if err != nil || err2 != nil || n < 0 || n > 3600 {
			return nil, ErrBadRetry
		}
		steps = append(steps, RetryStep{Signal: sig, Wait: time.Duration(n) * time.Second})
	}
	return steps, nil
}
