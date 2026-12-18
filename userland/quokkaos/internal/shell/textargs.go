package shell

// textArgParser reads head's and tail's options one at a time, as GNU's do:
// `-n N`, `-nN`, `-N`, `-c N`, `-q`, `-v`, and for tail `+N`, `-n +N` and
// `-f`. The options end at the first word that is not one, or after `--`;
// a lone `-` is standard input, a file like any other.
type textArgParser struct {
	opts           textOptions
	tail           bool
	quiet, verbose bool
}

// parseTextArgs is head's (tail false) or tail's options and files, the
// command's own name already dropped. The count is 10 lines unless set.
func parseTextArgs(args []string, tail bool) (textOptions, error) {
	p := &textArgParser{opts: textOptions{count: 10}, tail: tail}
	i := 0
	for i < len(args) && isTextOption(args[i], tail) {
		used, err := p.apply(args[i:])
		if err != nil {
			return textOptions{}, err
		}
		i += used
	}
	if i < len(args) && args[i] == "--" {
		i++
	}
	p.opts.files = args[i:]
	p.opts.headers = p.verbose || (!p.quiet && len(p.opts.files) > 1)
	return p.opts, nil
}

// apply takes the option at args[0], and its value from args[1] when it is
// `-n` or `-c` on its own, answering how many words it used.
func (p *textArgParser) apply(args []string) (int, error) {
	a := args[0]
	if a[0] == '+' {
		return 1, p.setCount(a)
	}
	if isDigits(a[1:]) {
		return 1, p.setCount(a[1:])
	}
	switch a[1] {
	case 'n', 'c':
		return p.applyCount(args)
	case 'q':
		p.quiet, p.verbose = true, false
	case 'v':
		p.verbose, p.quiet = true, false
	case 'f':
		if !p.tail || len(a) > 2 {
			return 0, optionError(errBadOption, a)
		}
		p.opts.follow = true
	default:
		return 0, optionError(errBadOption, a)
	}
	return 1, nil
}

// applyCount takes -n or -c with its number joined (`-n5`) or as the next
// word (`-n 5`).
func (p *textArgParser) applyCount(args []string) (int, error) {
	p.opts.bytes = args[0][1] == 'c'
	if value := args[0][2:]; value != "" {
		return 1, p.setCount(value)
	}
	if len(args) < 2 {
		return 0, optionError(errMissingCount, args[0])
	}
	return 2, p.setCount(args[1])
}

// setCount takes a count, with tail's leading + meaning "from there on".
func (p *textArgParser) setCount(v string) error {
	n, fromStart, err := parseCount(v, p.tail)
	if err != nil {
		return err
	}
	p.opts.count, p.opts.fromStart = n, fromStart
	return nil
}
