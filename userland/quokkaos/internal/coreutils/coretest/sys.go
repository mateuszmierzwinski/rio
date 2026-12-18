package coretest

import (
	"context"
	"strings"
	"syscall"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// Sys is a fake machine: its answers are its fields, and what the command
// changed is recorded in them. Err, when set, fails every change.
type Sys struct {
	Name   coreutils.Uname
	Clock  time.Time
	Who    coreutils.IDs
	CPUs   int
	TTY    string // "" when standard input is no terminal
	Slept  time.Duration
	Synced bool
	Killed []string
	Execed [][]string // path, then argv, of each Exec
	Hangup bool       // IgnoreHangup was called
	// Redirected is the path RedirectOutput last made the output, "" when none.
	Redirected string
	// RedirectErrs fails RedirectOutput for the paths it holds.
	RedirectErrs map[string]error
	SetName      string
	SetAt        time.Time
	Err          error
}

// NewSys is quokka, a riscv64 board running as root, at noon on 2026-12-15.
func NewSys() *Sys {
	return &Sys{Name: coreutils.Uname{Sysname: "minikern", Nodename: "quokka", Release: "1.0", Version: "QuokkaOS",
		Machine: "riscv64"}, Clock: time.Date(2026, 12, 15, 12, 0, 0, 0, time.UTC), CPUs: 4}
}

// Uname is the machine's name, from Name.
func (s *Sys) Uname() (coreutils.Uname, error) { return s.Name, nil }

// SetHostname records name in SetName and Name; it fails with Err when
// that is set.
func (s *Sys) SetHostname(name string) error {
	if s.Err != nil {
		return s.Err
	}
	s.SetName, s.Name.Nodename = name, name
	return nil
}

// Now is Clock.
func (s *Sys) Now() time.Time { return s.Clock }

// SetTime records t in SetAt and Clock; it fails with Err when that is set.
func (s *Sys) SetTime(t time.Time) error {
	if s.Err != nil {
		return s.Err
	}
	s.SetAt, s.Clock = t, t
	return nil
}

// IDs is the process's user and groups, from Who.
func (s *Sys) IDs() coreutils.IDs { return s.Who }

// NumCPU is CPUs.
func (s *Sys) NumCPU() int { return s.CPUs }

// Sync records the call in Synced.
func (s *Sys) Sync() { s.Synced = true }

// Sleep advances the clock by d at once, unless ctx has ended.
func (s *Sys) Sleep(ctx context.Context, d time.Duration) bool {
	if ctx.Err() != nil {
		return false
	}
	s.Slept += d
	s.Clock = s.Clock.Add(d)
	return true
}

// TTYName is TTY, or ENOTTY when TTY is empty.
func (s *Sys) TTYName() (string, error) {
	if s.TTY == "" {
		return "", syscall.ENOTTY
	}
	return s.TTY, nil
}

// Kill records "pid SIGNAL" in Killed; it fails with Err when that is set.
func (s *Sys) Kill(pid int, sig syscall.Signal) error {
	if s.Err != nil {
		return s.Err
	}
	s.Killed = append(s.Killed, strings.Join([]string{itoa(pid), sig.String()}, " "))
	return nil
}

// itoa is a small int as text.
func itoa(n int) string {
	if n < 0 {
		return "-" + itoa(-n)
	}
	if n < 10 {
		return string(rune('0' + n))
	}
	return itoa(n/10) + itoa(n%10)
}

var _ coreutils.System = (*Sys)(nil)

// Exec records path and argv; it fails with Err when that is set.
func (s *Sys) Exec(path string, argv []string, _ []string) error {
	if s.Err != nil {
		return s.Err
	}
	s.Execed = append(s.Execed, append([]string{path}, argv...))
	return nil
}

// IgnoreHangup records the call.
func (s *Sys) IgnoreHangup() { s.Hangup = true }

// RedirectOutput records path as the output, failing with Err when that is
// set or with RedirectErrs[path] when the path is listed there.
func (s *Sys) RedirectOutput(path string) error {
	if s.Err != nil {
		return s.Err
	}
	if err := s.RedirectErrs[path]; err != nil {
		return err
	}
	s.Redirected = path
	return nil
}
