package codec

import (
	"context"
	"errors"
	"io"
	"io/fs"
	"strconv"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// checker checks one checksum list (-c): it hashes each file the list
// names, prints "name: OK" or "name: FAILED", and ends with GNU's warnings.
type checker struct {
	tool   hashTool
	ctx    context.Context
	env    *coreutils.Env
	o      hashOptions
	list   string
	hexLen int
	counts checkCounts
	failed bool
}

// checkLists checks every list operand (standard input without one).
func (t hashTool) checkLists(ctx context.Context, env *coreutils.Env, o hashOptions) int {
	failed := false
	status := coreutils.ForEachInput(env, t.name, o.files, func(r io.Reader, list string) error {
		c := &checker{tool: t, ctx: ctx, env: env, o: o, list: list, hexLen: t.hexLen()}
		err := c.run(ctxReader{ctx: ctx, r: r})
		failed = failed || c.failed
		return err
	})
	if failed {
		return 1
	}
	return status
}

// run reads the list line by line, then reports what it came to.
func (c *checker) run(r io.Reader) error {
	n := 0
	err := coreutils.EachLine(r, func(line string, _ bool) error {
		n++
		c.checkLine(line, n)
		return nil
	})
	if err != nil {
		c.failed = true
		return err
	}
	c.summarize()
	return nil
}

// checkLine verifies one line, or counts (and with -w reports) it as
// improperly formatted.
func (c *checker) checkLine(line string, n int) {
	e, ok := parseCheckLine(line, c.tool.tag, c.hexLen)
	if ok {
		c.counts.valid++
		c.verify(e)
		return
	}
	c.counts.improper++
	if c.o.warn {
		c.warn(c.listName() + ": " + strconv.Itoa(n) + ": improperly formatted " + c.tool.tag + " checksum line")
	}
}

// verify hashes the file a line names and compares the digests.
func (c *checker) verify(e checkEntry) {
	digest, err := c.hashFile(e.name)
	switch {
	case err != nil && c.o.ignoreMissing && errors.Is(err, fs.ErrNotExist):
		return
	case err != nil:
		c.counts.unreadable++
		coreutils.ReportFile(c.env, c.tool.name, e.name, coreutils.CleanErr(err))
		c.result(e.name, "FAILED open or read", true)
	case !strings.EqualFold(digest, e.digest):
		c.counts.verified++
		c.counts.mismatched++
		c.result(e.name, "FAILED", true)
	default:
		c.counts.verified++
		c.result(e.name, "OK", !c.o.quiet)
	}
}

// hashFile is the digest of the named file ("-" is standard input).
func (c *checker) hashFile(name string) (string, error) {
	r, err := openInput(c.ctx, c.env, name)
	if err != nil {
		return "", err
	}
	defer func() { _ = r.Close() }()
	return c.tool.digestOf(r)
}

// result prints "name: WORD" when show is set and --status is not.
func (c *checker) result(name, word string, show bool) {
	if show && !c.o.status {
		_, _ = io.WriteString(c.env.Stdout, formatCheckResult(name, word))
	}
}

// summarize prints GNU's closing warnings and decides the list's status.
func (c *checker) summarize() {
	k := c.counts
	if k.valid == 0 {
		c.warn(c.listName() + ": no properly formatted checksum lines found")
		c.failed = true
		return
	}
	if !c.o.status {
		c.printWarnings()
	}
	if c.o.ignoreMissing && k.verified == 0 {
		c.warn(c.listName() + ": no file was verified")
		c.failed = true
	}
	c.failed = c.failed || k.mismatched > 0 || k.unreadable > 0 || (c.o.strict && k.improper > 0)
}

// printWarnings is the "WARNING: …" lines for whatever went wrong.
func (c *checker) printWarnings() {
	k := c.counts
	if k.improper > 0 {
		c.warn(countWarning(k.improper, "line is", "lines are", "improperly formatted"))
	}
	if k.unreadable > 0 {
		c.warn(countWarning(k.unreadable, "listed file", "listed files", "could not be read"))
	}
	if k.mismatched > 0 {
		c.warn(countWarning(k.mismatched, "computed checksum", "computed checksums", "did NOT match"))
	}
}

// listName is the list as messages name it: standard input in words.
func (c *checker) listName() string {
	if c.list == coreutils.Stdin {
		return coreutils.Quote("standard input")
	}
	return coreutils.Quote(c.list)
}

// warn prints "cmd: msg" to standard error.
func (c *checker) warn(msg string) {
	printMessage(c.env, c.tool.name, msg)
}
