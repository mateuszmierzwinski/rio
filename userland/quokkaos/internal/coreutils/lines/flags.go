package lines

import "flag"

// boolFlag binds a switch under its short letter and its GNU long name.
func boolFlag(fs *flag.FlagSet, p *bool, short, long, usage string) {
	fs.BoolVar(p, short, false, usage)
	if long != "" {
		fs.BoolVar(p, long, false, usage)
	}
}

// stringFlag binds a valued option under its short letter and its GNU
// long name, starting at def.
func stringFlag(fs *flag.FlagSet, p *string, short, long, def, usage string) {
	fs.StringVar(p, short, def, usage)
	if long != "" {
		fs.StringVar(p, long, def, usage)
	}
}

// int64Flag binds a numeric option under its short letter and its GNU
// long name, starting at def.
func int64Flag(fs *flag.FlagSet, p *int64, short, long string, def int64, usage string) {
	fs.Int64Var(p, short, def, usage)
	fs.Int64Var(p, long, def, usage)
}
