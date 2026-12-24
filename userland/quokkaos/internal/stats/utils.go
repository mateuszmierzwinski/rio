package stats

import (
	"fmt"
	"math"
	"strconv"
	"strings"
	"time"
)

// timesOf is a cpuN line's busy and idle jiffies (user nice system idle ...).
func timesOf(f []string) cpuTimes {
	var t cpuTimes
	for i := 1; i < len(f); i++ {
		v, _ := strconv.ParseUint(f[i], 10, 64)
		if i == 4 {
			t.idle += v
		} else {
			t.busy += v
		}
	}
	return t
}

// busyBetween is the busy share, in percent, between two samples; 0 for
// the first one, which has nothing to compare against.
func busyBetween(prev, now cpuTimes) float64 {
	db, di := now.busy-prev.busy, now.idle-prev.idle
	if prev == (cpuTimes{}) || db+di == 0 || now.busy < prev.busy || now.idle < prev.idle {
		return 0
	}
	return 100 * float64(db) / float64(db+di)
}

// ParseUptime is /proc/uptime's first field, seconds since boot (0 when
// unreadable).
func ParseUptime(line string) float64 {
	f := strings.Fields(line)
	if len(f) == 0 {
		return 0
	}
	v, _ := strconv.ParseFloat(f[0], 64)
	return v
}

func parseMeminfo(text string) Memory {
	var m Memory
	for _, line := range strings.Split(text, "\n") {
		f := strings.Fields(line)
		if len(f) < 2 {
			continue
		}
		v, _ := strconv.ParseUint(f[1], 10, 64)
		switch f[0] {
		case "MemTotal:":
			m.TotalKB = v
		case "MemFree:":
			m.FreeKB = v
		case "MemAvailable:":
			m.AvailableKB = v
		case "Cached:":
			m.CachedKB = v
		case "Dirty:":
			m.DirtyKB = v
		}
	}
	return m
}

func parseMounts(text string) []Mount {
	var out []Mount
	for _, line := range strings.Split(text, "\n") {
		f := strings.Fields(line)
		if len(f) >= 3 {
			out = append(out, Mount{Source: f[0], At: f[1], Type: f[2]})
		}
	}
	return out
}

// thermalKey is the /proc/thermal line that carries the die temperature,
// in thousandths of a degree Celsius.
const thermalKey = "temp_millidegrees:"

// parseThermal is the die temperature in degrees Celsius, rounded to one
// decimal (41708 → 41.7), from /proc/thermal's `temp_millidegrees: N`
// line. It answers false when there is no such line or its value is not a
// whole number — the kernel writes "unreadable" there when the sensor
// cannot be believed, and that must not read as 0 °C.
func parseThermal(text string) (float64, bool) {
	for _, line := range strings.Split(text, "\n") {
		value, found := strings.CutPrefix(strings.TrimSpace(line), thermalKey)
		if !found {
			continue
		}
		milli, err := strconv.ParseInt(strings.TrimSpace(value), 10, 64)
		if err != nil {
			return 0, false
		}
		return math.Round(float64(milli)/100) / 10, true
	}
	return 0, false
}

// ParseLoad reads /proc/loadavg ("0.15 0.05 0.01 1/82 345"); false when
// the line does not carry three averages and a running/total pair.
func ParseLoad(line string) (Load, bool) {
	f := strings.Fields(line)
	if len(f) < 4 {
		return Load{}, false
	}
	var l Load
	var errs [5]error
	l.One, errs[0] = strconv.ParseFloat(f[0], 64)
	l.Five, errs[1] = strconv.ParseFloat(f[1], 64)
	l.Fifteen, errs[2] = strconv.ParseFloat(f[2], 64)
	running, total, found := strings.Cut(f[3], "/")
	l.Running, errs[3] = strconv.Atoi(running)
	l.Total, errs[4] = strconv.Atoi(total)
	for _, err := range errs {
		if err != nil || !found {
			return Load{}, false
		}
	}
	return l, true
}

// FormatUptime is a duration as procps's uptime prints it: "5 min",
// "2:07", "3 days,  2:07", "1 day, 12 min".
func FormatUptime(seconds float64) string {
	total := int64(seconds) / 60
	days, hours, minutes := total/(24*60), total/60%24, total%60
	var b strings.Builder
	if days > 0 {
		b.WriteString(strconv.FormatInt(days, 10) + " day")
		if days > 1 {
			b.WriteString("s")
		}
		b.WriteString(", ")
	}
	if hours > 0 {
		fmt.Fprintf(&b, "%2d:%02d", hours, minutes)
	} else {
		b.WriteString(strconv.FormatInt(minutes, 10) + " min")
	}
	return b.String()
}

// UptimeLine is uptime's one line: the time, how long the machine has been
// up and the load averages, " 14:03:12 up 2:07,  load average: 0.00, 0.01, 0.05".
func UptimeLine(now time.Time, upSeconds float64, l Load) string {
	return fmt.Sprintf(" %s up %s,  load average: %.2f, %.2f, %.2f",
		now.Format("15:04:05"), FormatUptime(upSeconds), l.One, l.Five, l.Fifteen)
}
