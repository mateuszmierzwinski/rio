package shell

import (
	"io"
	"maps"
)

// PosixBuiltins is the shell language's own built-ins: everything a script
// needs, and nothing that touches files by itself. The fuzzer runs with
// exactly these.
func PosixBuiltins() map[string]Builtin {
	return map[string]Builtin{
		":": colonCmd{}, "true": trueCmd{}, "false": falseCmd{}, "echo": echoCmd{}, "printf": printfCmd{},
		"test": testCmd{}, "[": testCmd{bracket: true}, "cd": cdCmd{}, "pwd": pwdCmd{},
		"export": flow(exportCmd{}), "readonly": flow(readonlyCmd{}), "unset": flow(unsetCmd{}), "local": localCmd{},
		"set": setCmd{}, "shift": flow(shiftCmd{}), "exit": flow(exitCmd{}), "return": flow(returnCmd{}),
		"break": flow(loopCmd{brk: true}), "continue": flow(loopCmd{}), "eval": flow(evalCmd{}),
		".": flow(dotCmd{}), "source": flow(dotCmd{}), "exec": flow(execCmd{}), "command": flow(commandCmd{}),
		"type": typeCmd{}, "read": readCmd{}, "trap": trapCmd{}, "wait": waitCmd{}, "kill": killCmd{},
		"getopts": getoptsCmd{}, "umask": umaskCmd{}, "hash": hashCmd{}, "help": helpCmd{},
	}
}

// builtinTable is every built-in: the language's, plus the file and system
// tools a system without coreutils needs.
func builtinTable() map[string]Builtin {
	t := PosixBuiltins()
	maps.Copy(t, map[string]Builtin{
		"ls": lsCmd{}, "cat": catCmd{}, "cp": cpCmd{}, "mv": mvCmd{}, "rm": rmCmd{}, "mkdir": mkdirCmd{},
		"rmdir": rmdirCmd{}, "touch": touchCmd{}, "chmod": chmodCmd{}, "ln": lnCmd{}, "env": envCmd{},
		"which": whichCmd{}, "sleep": sleepCmd{}, "df": dfCmd{}, "uname": unameCmd{}, "head": headCmd{},
		"ps": psCmd{}, "write": writeCmd{}, "uptime": uptimeCmd{}, "tail": tailCmd{}, "clear": clearCmd{},
		"date": dateCmd{},
	})
	return t
}

// flowImpl is the part a flow built-in writes; flow wraps it into a Builtin.
type flowImpl interface {
	Flow(s *Shell, args []string, out, errOut io.Writer) (int, error)
	Help() string
}

// flowCmd adapts a flowImpl to Builtin: Run is Flow without the flow.
type flowCmd struct{ impl flowImpl }

// flow wraps a flow built-in.
func flow(impl flowImpl) Builtin { return flowCmd{impl: impl} }

func (f flowCmd) Help() string { return f.impl.Help() }

func (f flowCmd) Run(s *Shell, args []string, out, errOut io.Writer) int {
	code, _ := f.impl.Flow(s, args, out, errOut)
	return code
}

func (f flowCmd) Flow(s *Shell, args []string, out, errOut io.Writer) (int, error) {
	return f.impl.Flow(s, args, out, errOut)
}

type colonCmd struct{}

func (colonCmd) Help() string                                   { return ":                   do nothing, successfully" }
func (colonCmd) Run(*Shell, []string, io.Writer, io.Writer) int { return 0 }

type hashCmd struct{}

func (hashCmd) Help() string {
	return "hash [-r]           (accepted; this shell searches PATH every time)"
}
func (hashCmd) Run(*Shell, []string, io.Writer, io.Writer) int { return 0 }
