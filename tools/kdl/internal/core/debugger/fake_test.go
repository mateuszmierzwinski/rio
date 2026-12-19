package debugger

import (
	"context"
	"strings"
)

// fakeBoard is a Link with a board behind it that behaves as minikern's
// debugger does: it echoes, frames, prompts. A mock of Link could only say
// which bytes are expected next; these tests are about the conversation.
type fakeBoard struct {
	stopped  bool              // at the prompt
	panicked bool              // and `cont` is refused
	deaf     bool              // no debugger at all
	answers  map[string]string // command -> its output lines
	replay   string            // what the bridge kept from before
	chunk    int               // bytes a Receive returns, 0 = all
	typed    string            // the line so far
	out      []byte
	commands []string // every complete line, in order
}

var testConfig = Config{BreakIn: []byte("\x1d\x1dkdl")}

func (b *fakeBoard) Send(_ context.Context, p []byte) error {
	if b.replay != "" {
		b.out, b.replay = append([]byte(b.replay), b.out...), ""
	}
	for _, c := range p {
		b.key(c)
	}
	return nil
}

func (b *fakeBoard) key(c byte) {
	b.typed += string(rune(c))
	switch {
	case b.deaf:
	case !b.stopped && strings.HasSuffix(b.typed, string(testConfig.BreakIn)):
		b.stopped, b.typed = true, ""
		b.say("\n*** KDL: break-in\nhart=4\nharts_parked=e\nkdl> ")
	case b.stopped && c == '\r':
		line := strings.TrimSuffix(b.typed, "\r")
		b.typed = ""
		b.line(line)
	}
}

func (b *fakeBoard) line(line string) {
	b.say(line + "\n")
	if line == "" {
		b.say("kdl> ")
		return
	}
	b.commands = append(b.commands, line)
	output, known := b.answers[line]
	switch {
	case line == "cont" && !b.panicked:
		b.stopped = false
		b.say("KDL> cont\nKDL_END rc=0\n*** KDL: going on\n")
		return
	case known && strings.HasPrefix(output, "RAW:"):
		b.say(output[len("RAW:"):])
	case known:
		b.say("KDL> " + line + "\n" + output + "KDL_END rc=0\n")
	default:
		b.say("KDL> " + line + "\nerror=unknown-command\nKDL_END rc=127\n")
	}
	b.say("kdl> ")
}

func (b *fakeBoard) say(s string) {
	b.out = append(b.out, strings.ReplaceAll(s, "\n", "\r\n")...)
}

// Receive gives what is there, or "none came in time".
func (b *fakeBoard) Receive(ctx context.Context) ([]byte, error) {
	if b.replay != "" {
		p := []byte(b.replay)
		b.replay = ""
		return p, nil
	}
	if len(b.out) == 0 {
		return nil, context.DeadlineExceeded
	}
	n := len(b.out)
	if b.chunk > 0 && b.chunk < n {
		n = b.chunk
	}
	p := b.out[:n:n]
	b.out = b.out[n:]
	return p, ctx.Err()
}

func (b *fakeBoard) Close() error { return nil }
