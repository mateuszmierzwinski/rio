package regress

import (
	"context"
	"fmt"
	"strings"
)

// detailLimit bounds the text a failed check puts in the report.
const detailLimit = 400

// servicesCheck: every baseline service reports `started` (plan B6.2).
type servicesCheck struct {
	board  Board
	wanted []string
}

func (c *servicesCheck) Name() string { return "services started" }

// Run asks rc-status and lists every wanted service that is not started.
func (c *servicesCheck) Run(ctx context.Context) Result {
	out, err := c.board.Run(ctx, "rc-status")
	if err != nil {
		return fail(c.Name(), "rc-status: "+err.Error())
	}
	if bad := NotStarted(ServiceStates(out.Stdout), c.wanted); len(bad) > 0 {
		return fail(c.Name(), "not started: "+strings.Join(bad, ", "))
	}
	return pass(c.Name(), strings.Join(c.wanted, " ")+": started")
}

// httpCheck: one endpoint answers with the wanted status and body text.
type httpCheck struct {
	prober Prober
	host   string
	want   HTTPExpectation
}

func (c *httpCheck) Name() string { return c.want.Name }

// Run fetches the endpoint and compares status and body.
func (c *httpCheck) Run(ctx context.Context) Result {
	url := HTTPURL(c.host, c.want.Port, c.want.Path)
	code, body, err := c.prober.Get(ctx, url)
	switch {
	case err != nil:
		return fail(c.Name(), url+": "+err.Error())
	case code != c.want.WantCode:
		return fail(c.Name(), fmt.Sprintf("%s: status %d, want %d", url, code, c.want.WantCode))
	case !strings.Contains(string(body), c.want.WantBody):
		return fail(c.Name(), url+": body lacks "+c.want.WantBody+": "+Truncate(string(body), detailLimit))
	}
	return pass(c.Name(), fmt.Sprintf("%s: %d", url, code))
}

// commandCheck: one program's health path exits as wanted (plan B6.4).
type commandCheck struct {
	board Board
	want  CommandExpectation
}

func (c *commandCheck) Name() string { return c.want.Name }

// Run runs the command and compares exit status and output.
func (c *commandCheck) Run(ctx context.Context) Result {
	out, err := c.board.Run(ctx, c.want.Command)
	switch {
	case err != nil:
		return fail(c.Name(), err.Error())
	case out.ExitCode != c.want.WantExit:
		return fail(c.Name(), fmt.Sprintf("exit %d, want %d; stderr: %s", out.ExitCode,
			c.want.WantExit, Truncate(out.Stderr, detailLimit)))
	case !strings.Contains(out.Stdout, c.want.WantStdout):
		return fail(c.Name(), "stdout lacks "+c.want.WantStdout+": "+Truncate(out.Stdout, detailLimit))
	}
	return pass(c.Name(), fmt.Sprintf("exit %d", out.ExitCode))
}

// pass is a passing Result.
func pass(name, detail string) Result { return Result{Name: name, Pass: true, Detail: detail} }

// fail is a failing Result.
func fail(name, detail string) Result { return Result{Name: name, Detail: detail} }
