package sshboard

import (
	"context"
	"errors"
	"io"
	"strings"
	"sync"
	"time"

	"golang.org/x/crypto/ssh"

	"mattmierzwinski.com/rio/tools/goregress/internal/core/regress"
)

// Terminal size and polling of a RunTerminal session.
const (
	termRows      = 24
	termCols      = 80
	screenPoll    = 50 * time.Millisecond
	stepTimeout   = 15 * time.Second // per WaitFor; NanoG draws in well under a second
	exitTimeout   = 10 * time.Second // after the last step, for the program to leave
	typingPacing  = 20 * time.Millisecond
	maxScreenText = 1 << 20 // 1 MiB of transcript is far beyond any NanoG session
)

// screen collects a terminal's output. It is written by one reader goroutine
// and read by the step loop; mu protects text.
type screen struct {
	mu   sync.Mutex
	text strings.Builder
}

// append adds output, keeping at most maxScreenText bytes.
func (s *screen) append(p []byte) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.text.Len()+len(p) <= maxScreenText {
		s.text.Write(p)
	}
}

// String is everything drawn so far.
func (s *screen) String() string {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.text.String()
}

// RunTerminal runs command on a pty, plays steps and returns the transcript.
//
// It starts one goroutine, which copies the program's output into a screen
// until the session's output ends; it ends when the session closes (the
// program exits, or the deferred Close here), and wg.Wait below synchronises
// its completion before the transcript is returned (CLAUDE.md Rule 20.6).
func (b *board) RunTerminal(ctx context.Context, command string, steps []regress.TerminalStep) (string, error) {
	client, err := b.dial(ctx)
	if err != nil {
		return "", err
	}
	defer func() { _ = client.Close() }()
	sess, stdin, out, err := startOnPty(client, command)
	if err != nil {
		return "", err
	}
	scr := &screen{}
	var wg sync.WaitGroup
	wg.Add(1)
	go copyScreen(&wg, out, scr)
	err = playAndWait(ctx, sess, stdin, scr, steps)
	_ = sess.Close() // may already be closed by the program's exit (io.EOF)
	wg.Wait()
	return scr.String(), err
}

// startOnPty opens a session with a pty and starts command on it.
func startOnPty(client *ssh.Client, command string) (*ssh.Session, io.WriteCloser, io.Reader, error) {
	sess, err := client.NewSession()
	if err != nil {
		return nil, nil, nil, err
	}
	modes := ssh.TerminalModes{ssh.ECHO: 1, ssh.TTY_OP_ISPEED: 38400, ssh.TTY_OP_OSPEED: 38400}
	stdin, err1 := sess.StdinPipe()
	out, err2 := sess.StdoutPipe()
	err3 := sess.RequestPty("xterm", termRows, termCols, modes)
	if err = errors.Join(err1, err2, err3); err == nil {
		err = sess.Start(command)
	}
	if err != nil {
		_ = sess.Close()
		return nil, nil, nil, err
	}
	return sess, stdin, out, nil
}

// copyScreen copies out into scr until out ends, then marks wg done.
func copyScreen(wg *sync.WaitGroup, out io.Reader, scr *screen) {
	defer wg.Done()
	buf := make([]byte, 4096)
	for {
		n, err := out.Read(buf)
		scr.append(buf[:n])
		if err != nil {
			return
		}
	}
}

// playAndWait plays every step, then waits for the program to exit.
func playAndWait(ctx context.Context, sess *ssh.Session, stdin io.Writer, scr *screen, steps []regress.TerminalStep) error {
	for _, step := range steps {
		if err := playStep(ctx, stdin, scr, step); err != nil {
			return err
		}
	}
	return waitExit(ctx, sess)
}

// playStep types step.Send (paced) and waits for step.WaitFor to appear in
// what was drawn after the step began.
func playStep(ctx context.Context, stdin io.Writer, scr *screen, step regress.TerminalStep) error {
	from := len(scr.String())
	for _, ch := range []byte(step.Send) {
		if _, err := stdin.Write([]byte{ch}); err != nil {
			return err
		}
		time.Sleep(typingPacing)
	}
	if step.WaitFor == "" {
		return nil
	}
	return waitScreen(ctx, scr, from, step.WaitFor)
}

// waitScreen polls until want appears in the plain text drawn after byte
// offset from, or stepTimeout passes.
func waitScreen(ctx context.Context, scr *screen, from int, want string) error {
	deadline := time.Now().Add(stepTimeout)
	for time.Now().Before(deadline) {
		if strings.Contains(regress.StripTerminal(scr.String()[from:]), want) {
			return nil
		}
		select {
		case <-ctx.Done():
			return ctx.Err()
		case <-time.After(screenPoll):
		}
	}
	return ErrStepTimeout
}

// waitExit waits for the program to leave, up to exitTimeout. Its goroutine
// ends when sess.Wait returns, which RunTerminal's sess.Close guarantees even
// after a timeout; the buffered channel lets it finish with nobody receiving.
func waitExit(ctx context.Context, sess *ssh.Session) error {
	done := make(chan error, 1) // buffered: the goroutine never blocks after a timeout
	go func() { done <- sess.Wait() }()
	select {
	case err := <-done:
		_, err = exitCode(err)
		return err
	case <-time.After(exitTimeout):
		return ErrNoExit
	case <-ctx.Done():
		return ctx.Err()
	}
}
