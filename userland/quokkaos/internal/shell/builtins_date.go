package shell

import (
	"io"
	"strings"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/strftime"
)

// defaultDateFormat is date's output with no +FORMAT, as coreutils prints it.
const defaultDateFormat = "%a %b %e %H:%M:%S %Z %Y"

// dateCmd prints the wall clock. The board has no real-time clock, so this
// is how to see whether timesyncd has set it yet.
type dateCmd struct{}

func (dateCmd) Help() string {
	return "date [-u] [+FORMAT] the date and time (-u: UTC; FORMAT: %Y %m %d %H %M %S %s %F %T ...)"
}

func (dateCmd) Run(s *Shell, args []string, out, errOut io.Writer) int {
	now, format := time.Now(), defaultDateFormat
	for _, a := range args[1:] {
		switch {
		case a == "-u" || a == "--utc":
			now = now.UTC()
		case strings.HasPrefix(a, "+"):
			format = a[1:]
		default:
			return s.fail(errOut, "date", optionError(errBadOption, a))
		}
	}
	_, _ = io.WriteString(out, strftime.Format(now, format)+"\n")
	return 0
}
