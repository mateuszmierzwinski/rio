// Package sysinfo is QuokkaOS's system and shell-ish commands, as GNU
// coreutils (and, for hostname and kill's -L, net-tools and procps) has
// them: echo, printf, true, false, env, printenv, sleep, date, uname,
// hostname, arch, id, whoami, groups, logname, nproc, tty, kill, nohup,
// expr and factor. Every command does its I/O through coreutils.Env, so
// each runs on coretest's in-memory file system and fake machine.
package sysinfo

import "mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"

// Tools is every command of the package, by the name it is linked as.
func Tools() map[string]coreutils.Tool {
	return map[string]coreutils.Tool{
		"echo": echoTool{}, "printf": printfTool{}, "true": trueTool{}, "false": falseTool{},
		"env": envTool{}, "printenv": printenvTool{}, "sleep": sleepTool{}, "date": dateTool{},
		"uname": unameTool{}, "hostname": hostnameTool{}, "arch": archTool{}, "id": idTool{},
		"whoami": whoamiTool{}, "groups": groupsTool{}, "logname": lognameTool{}, "nproc": nprocTool{},
		"tty": ttyTool{}, "kill": killTool{}, "nohup": nohupTool{}, "expr": exprTool{}, "factor": factorTool{},
	}
}
