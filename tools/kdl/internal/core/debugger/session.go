package debugger

import (
	"context"
	"errors"
	"fmt"
	"strings"
	"time"
)

const (
	promptText = "kdl> "
	entryText  = "*** KDL: "
	frameStart = "KDL> "
	frameEnd   = "\nKDL_END rc="
	goingOn    = "*** KDL: going on"

	// maxAnswer bounds what one answer may make this program hold: a console
	// that talks for ever must not.
	maxAnswer = 4 << 20

	quiet      = 400 * time.Millisecond // the bridge replays old output at once
	quietMost  = 5 * time.Second        // a busy console is never quiet
	probeTime  = time.Second
	enterTime  = 10 * time.Second
	answerTime = 20 * time.Second // 4 MiB would not fit, every real answer does
)

type session struct {
	link    Link
	config  Config
	pending string // received, not yet used
}

// New returns the Session over link.
func New(link Link, config Config) Session {
	return &session{link: link, config: config}
}

func (s *session) Enter(ctx context.Context) (Entry, error) {
	if err := s.settle(ctx); err != nil {
		return Entry{}, errors.Join(ErrNoDebugger, err)
	}
	// An empty line is nothing to a shell, and at the prompt gives another.
	if s.sendAndAwait(ctx, probeTime, "\r", promptText) == nil {
		return Entry{AlreadyThere: true}, nil
	}
	s.pending = ""
	if err := s.link.Send(ctx, s.config.BreakIn); err != nil {
		return Entry{}, errors.Join(ErrNoDebugger, err)
	}
	if _, err := s.await(ctx, enterTime, entryText); err != nil {
		return Entry{}, errors.Join(ErrNoDebugger, err)
	}
	said, err := s.await(ctx, enterTime, promptText)
	if err != nil {
		return Entry{}, errors.Join(ErrNoDebugger, err)
	}
	reason, lines, _ := strings.Cut(said, "\n")
	records, err := parseLines(lines)
	return Entry{Reason: Printable(reason), Records: records}, err
}

func (s *session) Run(ctx context.Context, command string) (Answer, error) {
	answer, err := s.ask(ctx, command)
	if err != nil {
		return Answer{}, fmt.Errorf("%s: %w", command, err)
	}
	if _, err := s.await(ctx, answerTime, promptText); err != nil {
		return Answer{}, fmt.Errorf("%s: no prompt after it: %w", command, err)
	}
	return answer, nil
}

func (s *session) Continue(ctx context.Context) error {
	answer, err := s.ask(ctx, "cont")
	if err != nil {
		return err
	}
	if answer.RC != 0 {
		return ErrStaysStopped
	}
	_, err = s.await(ctx, answerTime, goingOn)
	return err
}

// ask sends command and takes its frame, up to the end of the KDL_END line.
func (s *session) ask(ctx context.Context, command string) (Answer, error) {
	if !ValidCommand(command) {
		return Answer{}, ErrBadCommand
	}
	// The newline stays, so that the end is looked for at a line's start.
	if err := s.sendAndAwait(ctx, answerTime, command+"\r", frameStart+command); err != nil {
		return Answer{}, err
	}
	body, err := s.await(ctx, answerTime, frameEnd)
	if err != nil {
		return Answer{}, err
	}
	number, err := s.await(ctx, answerTime, "\n")
	if err != nil {
		return Answer{}, err
	}
	rc, err := parseRC(number)
	if err != nil {
		return Answer{}, err
	}
	records, err := parseLines(body)
	return Answer{Command: command, RC: rc, Records: records}, err
}

func (s *session) sendAndAwait(ctx context.Context, d time.Duration, text, marker string) error {
	if err := s.link.Send(ctx, []byte(text)); err != nil {
		return err
	}
	_, err := s.await(ctx, d, marker)
	return err
}

// await returns what came before marker, and drops both.
func (s *session) await(ctx context.Context, d time.Duration, marker string) (string, error) {
	ctx, cancel := context.WithTimeout(ctx, d)
	defer cancel()
	for {
		if before, after, found := strings.Cut(s.pending, marker); found {
			s.pending = after
			return before, nil
		}
		if len(s.pending) > maxAnswer {
			return "", ErrTooLong
		}
		p, err := s.link.Receive(ctx)
		if err != nil {
			return "", fmt.Errorf("waiting for %q: %w", marker, err)
		}
		s.pending += clean(p)
	}
}

// settle reads until the console has been quiet for a moment, and forgets it:
// what the bridge kept from before may hold an old prompt.
func (s *session) settle(ctx context.Context) error {
	deadline := time.Now().Add(quietMost)
	for time.Now().Before(deadline) {
		wait, cancel := context.WithTimeout(ctx, quiet)
		_, err := s.link.Receive(wait)
		cancel()
		switch {
		case ctx.Err() != nil:
			return ctx.Err()
		case errors.Is(err, context.DeadlineExceeded):
			return nil
		case err != nil:
			return err
		}
	}
	return nil
}
