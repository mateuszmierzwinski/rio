package sysinfo

import "strconv"

// The real-time signals' range, as glibc numbers them (32 and 33 are its own).
const (
	sigRTMin = 34
	sigRTMax = 64
	// sigTERM is kill's default signal.
	sigTERM = 15
)

// signalTable is the Linux signals 1 to 31, as every Linux architecture
// riscv64 shares numbers them, with glibc's descriptions.
var signalTable = []signalInfo{
	{1, "HUP", "Hangup"}, {2, "INT", "Interrupt"}, {3, "QUIT", "Quit"}, {4, "ILL", "Illegal instruction"},
	{5, "TRAP", "Trace/breakpoint trap"}, {6, "ABRT", "Aborted"}, {7, "BUS", "Bus error"},
	{8, "FPE", "Floating point exception"}, {9, "KILL", "Killed"}, {10, "USR1", "User defined signal 1"},
	{11, "SEGV", "Segmentation fault"}, {12, "USR2", "User defined signal 2"}, {13, "PIPE", "Broken pipe"},
	{14, "ALRM", "Alarm clock"}, {15, "TERM", "Terminated"}, {16, "STKFLT", "Stack fault"},
	{17, "CHLD", "Child exited"}, {18, "CONT", "Continued"}, {19, "STOP", "Stopped (signal)"},
	{20, "TSTP", "Stopped"}, {21, "TTIN", "Stopped (tty input)"}, {22, "TTOU", "Stopped (tty output)"},
	{23, "URG", "Urgent I/O condition"}, {24, "XCPU", "CPU time limit exceeded"},
	{25, "XFSZ", "File size limit exceeded"}, {26, "VTALRM", "Virtual timer expired"},
	{27, "PROF", "Profiling timer expired"}, {28, "WINCH", "Window changed"}, {29, "IO", "I/O possible"},
	{30, "PWR", "Power failure"}, {31, "SYS", "Bad system call"},
}

// signalAliases are other names of the same signals.
var signalAliases = map[string]int{"IOT": 6, "CLD": 17, "POLL": 29, "EXIT": 0}

// allSignals is every signal kill -l lists, in order: the table, then the
// real-time ones by glibc's names (RTMIN, RTMIN+1 … RTMAX-1, RTMAX).
func allSignals() []signalInfo {
	all := append([]signalInfo(nil), signalTable...)
	for n := sigRTMin; n <= sigRTMax; n++ {
		all = append(all, signalInfo{num: n, name: rtName(n), desc: "Real-time signal " + strconv.Itoa(n-sigRTMin)})
	}
	return all
}

// rtName is a real-time signal's name: RTMIN+k in the lower half, RTMAX-k
// in the upper, as glibc names them.
func rtName(n int) string {
	switch {
	case n == sigRTMin:
		return "RTMIN"
	case n == sigRTMax:
		return "RTMAX"
	case n-sigRTMin <= (sigRTMax-sigRTMin)/2:
		return "RTMIN+" + strconv.Itoa(n-sigRTMin)
	}
	return "RTMAX-" + strconv.Itoa(sigRTMax-n)
}
