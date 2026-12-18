package nettools

// New is every tool, by the name it is run as. The one binary is installed
// under each name (a link), as busybox is.
func New(sys System, ch Changer, p Pinger, c Clock) map[string]Tool {
	return map[string]Tool{
		"ifconfig": ifconfigTool{sys: sys, ch: ch},
		"route":    routeTool{sys: sys, ch: ch},
		"netstat":  netstatTool{sys: sys},
		"arp":      arpTool{sys: sys},
		"ping":     pingTool{pinger: p, clock: c},
	}
}
