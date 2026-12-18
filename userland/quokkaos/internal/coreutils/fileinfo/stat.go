package fileinfo

import (
	"context"
	"io"
	"io/fs"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// stat's usage, no-value letters and GNU's formats: the default and terse
// ones for a file and for a file system (-f).
const (
	statUsage       = "stat [-Lft] [-c FORMAT | --printf=FORMAT] file..."
	statBools       = "Lft"
	statFileDefault = "  Size: %-10s\tBlocks: %-10b IO Block: %-6o %F\n" +
		"Device: %Hd,%Ld\tInode: %-11i Links: %h\n" +
		"Access: (%04a/%10.10A)  Uid: (%5u/%8U)   Gid: (%5g/%8G)\n" +
		"Access: %x\nModify: %y\nChange: %z\n Birth: %w\n"
	statFileTerse = "%n %s %b %f %u %g %D %i %h %t %T %X %Y %Z %W %o\n"
	statFSDefault = "  File: \"%n\"\n    ID: %-8i Namelen: %-7l Type: %T\n" +
		"Block size: %-10s Fundamental block size: %S\n" +
		"Blocks: Total: %-10b Free: %-10f Available: %a\n" +
		"Inodes: Total: %-10c Free: %d\n"
	statFSTerse = "%n %i %l %t %s %S %b %f %a %c %d\n"
)

// statTool prints what is known about files, or with -f about the file
// systems holding them, in GNU's formats or one given with -c/--printf.
type statTool struct{}

// Run prints each operand; status 1 if any could not be read.
func (statTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	o, operands, err := parseStatArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	s := statRunner{env: env, o: o, names: newIDNames(env)}
	status := 0
	for _, op := range operands {
		if err := s.one(op); err != nil {
			status = coreutils.ReportFile(env, "stat", op, err)
		}
	}
	return status
}

// parseStatArgs reads stat's options; it needs at least one operand.
func parseStatArgs(env *coreutils.Env, args []string) (statOptions, []string, error) {
	var o statOptions
	fs := getopt.NewFlagSet("stat", statUsage, env.Stderr)
	fs.BoolVar(&o.deref, "L", false, "follow links")
	fs.BoolVar(&o.deref, "dereference", false, "as -L")
	fs.BoolVar(&o.filesystem, "f", false, "the file system, not the file")
	fs.BoolVar(&o.filesystem, "file-system", false, "as -f")
	fs.BoolVar(&o.terse, "t", false, "terse form")
	fs.BoolVar(&o.terse, "terse", false, "as -t")
	fs.Var(statFormatFlag{o: &o}, "c", "FORMAT, with a newline after it")
	fs.Var(statFormatFlag{o: &o}, "format", "as -c")
	fs.Var(statFormatFlag{o: &o, escapes: true}, "printf", "FORMAT with backslash escapes, no newline")
	operands, err := getopt.Parse(fs, args, statBools, "c")
	if err == nil && len(operands) == 0 {
		err = missingOperand(env, "stat")
	}
	return o, operands, err
}

// chooseFormat is the format to print with and what follows it: -c's
// format and a newline (written after the directives, so a trailing '%'
// stays literal, as GNU's), --printf's with its escapes expanded, the terse
// one with -t, or the default.
func (o statOptions) chooseFormat(def, terse string) (string, string) {
	switch {
	case o.formatSet && o.escapes:
		return expandEscapes(o.format), ""
	case o.formatSet:
		return o.format, "\n"
	case o.terse:
		return terse, ""
	}
	return def, ""
}

// one prints one operand.
func (s statRunner) one(op string) error {
	if s.o.filesystem {
		return s.oneFileSystem(op)
	}
	info, err := s.lookup(op)
	if err != nil {
		return coreutils.CleanErr(err)
	}
	format, trailer := s.o.chooseFormat(s.defaultFileFormat(op, info), statFileTerse)
	_, _ = io.WriteString(s.env.Stdout, renderStat(format, s.fileFacts(op, info))+trailer)
	return nil
}

// lookup is the operand's information: the link itself unless -L.
func (s statRunner) lookup(op string) (fs.FileInfo, error) {
	if s.o.deref {
		return s.env.FS.Stat(op)
	}
	return s.env.FS.Lstat(op)
}

// defaultFileFormat is GNU's default format for op: its name, and a link's
// target after it ('%' in the target doubled so it stays literal).
func (s statRunner) defaultFileFormat(op string, info fs.FileInfo) string {
	head := "  File: %n"
	if info.Mode()&fs.ModeSymlink != 0 {
		target, _ := s.env.FS.Readlink(op)
		head += " -> " + strings.ReplaceAll(target, "%", "%%")
	}
	return head + "\n" + statFileDefault
}

// oneFileSystem prints -f's answer for the file system holding op.
func (s statRunner) oneFileSystem(op string) error {
	if _, err := s.env.FS.Stat(op); err != nil {
		return coreutils.CleanErr(err)
	}
	st, err := s.env.FS.Statfs(op)
	if err != nil {
		return coreutils.CleanErr(err)
	}
	format, trailer := s.o.chooseFormat(statFSDefault, statFSTerse)
	_, _ = io.WriteString(s.env.Stdout, renderStat(format, fsFacts(op, st, s.fsType(op)))+trailer)
	return nil
}

// fsType is the type of the file system holding op, from /proc/mounts;
// "UNKNOWN" when that does not say.
func (s statRunner) fsType(op string) string {
	mounts, err := readMounts(s.env)
	if err != nil {
		return "UNKNOWN"
	}
	p, err := newResolver(s.env.FS, canonMissing, true).canonicalize(op)
	if m, ok := mountOf(mounts, p); err == nil && ok {
		return m.fstype
	}
	return "UNKNOWN"
}

// renderStat is format with each directive replaced by its value from
// facts: "%%" is a percent sign, an unknown directive is "?".
func renderStat(format string, facts map[string]statValue) string {
	var b strings.Builder
	for i := 0; i < len(format); i++ {
		if format[i] != '%' {
			b.WriteByte(format[i])
			continue
		}
		spec, conv, next := parseDirective(format, i+1)
		b.WriteString(directiveText(spec, conv, facts))
		i = next - 1
	}
	return b.String()
}

// directiveText is one directive's text.
func directiveText(spec fieldSpec, conv string, facts map[string]statValue) string {
	if conv == "" || conv == "%" {
		return "%"
	}
	v, ok := facts[conv]
	if !ok {
		return "?"
	}
	return padField(v, spec)
}
