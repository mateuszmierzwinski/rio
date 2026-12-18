package fileinfo

import (
	"io/fs"
	"strconv"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
)

// statTimeFormat is how stat writes a time: GNU's full ISO form.
const statTimeFormat = "%Y-%m-%d %H:%M:%S.%N %z"

// The values stat cannot learn through the FS port, as constants: the I/O
// block it reports, the block unit of %b, and a file system's name limit.
const (
	statIOBlock   = 4096
	statBlockUnit = 512
	statNameMax   = 255
)

// numVal is a decimal number's value.
func numVal[T int | int64](n T) statValue {
	return statValue{text: strconv.FormatInt(int64(n), 10), numeric: true}
}

// unsignedVal is a large unsigned number's value (inode and device numbers).
func unsignedVal(n uint64) statValue {
	return statValue{text: strconv.FormatUint(n, 10), numeric: true}
}

// baseVal is a number written in base 8 or 16.
func baseVal(n uint64, base int) statValue {
	return statValue{text: strconv.FormatUint(n, base), numeric: true}
}

// textVal is a text value.
func textVal(s string) statValue { return statValue{text: s} }

// fileFacts is every file directive's value for op.
func (s statRunner) fileFacts(op string, info fs.FileInfo) map[string]statValue {
	meta := coreutils.MetaOf(info)
	facts := map[string]statValue{}
	s.addNames(facts, op, info)
	addIdentity(facts, info, meta)
	addMode(facts, info)
	s.addOwners(facts, meta)
	addTimes(facts, info.ModTime(), meta)
	return facts
}

// addNames adds %n and %N (quoted, with a link's target).
func (s statRunner) addNames(facts map[string]statValue, op string, info fs.FileInfo) {
	quoted := coreutils.QuoteAlways(op)
	if info.Mode()&fs.ModeSymlink != 0 {
		target, _ := s.env.FS.Readlink(op)
		quoted += " -> " + coreutils.QuoteAlways(target)
	}
	facts["n"], facts["N"] = textVal(op), textVal(quoted)
}

// addIdentity adds the size, block, inode, link and device directives;
// a device file's own number (%t %T %r %R) is not in FileMeta, so 0.
func addIdentity(facts map[string]statValue, info fs.FileInfo, meta coreutils.FileMeta) {
	facts["s"], facts["b"] = numVal(info.Size()), numVal(meta.Blocks)
	facts["B"], facts["o"] = numVal(statBlockUnit), numVal(statIOBlock)
	facts["i"], facts["h"] = unsignedVal(meta.Ino), unsignedVal(meta.Nlink)
	facts["d"], facts["D"] = unsignedVal(meta.Dev), baseVal(meta.Dev, 16)
	facts["Hd"], facts["Ld"] = unsignedVal(devMajor(meta.Dev)), unsignedVal(devMinor(meta.Dev))
	facts["t"], facts["T"] = baseVal(0, 16), baseVal(0, 16)
	facts["r"], facts["R"] = numVal(0), baseVal(0, 16)
	facts["Hr"], facts["Lr"] = numVal(0), numVal(0)
}

// addMode adds %a (octal permissions), %A, %f (raw mode, hex) and %F.
func addMode(facts map[string]statValue, info fs.FileInfo) {
	m := info.Mode()
	facts["a"], facts["A"] = baseVal(uint64(permBits(m)), 8), textVal(modeString(m))
	facts["f"], facts["F"] = baseVal(uint64(unixMode(m)), 16), textVal(fileTypeName(m, info.Size()))
}

// addOwners adds %u %U %g %G.
func (s statRunner) addOwners(facts map[string]statValue, meta coreutils.FileMeta) {
	facts["u"], facts["U"] = numVal(meta.UID), textVal(s.names.user(meta.UID))
	facts["g"], facts["G"] = numVal(meta.GID), textVal(s.names.group(meta.GID))
}

// addTimes adds the access, modification and change times, as text and as
// seconds; the birth time is unknown ("-" and 0), as GNU shows it then.
func addTimes(facts map[string]statValue, mtime time.Time, meta coreutils.FileMeta) {
	addTime(facts, "x", "X", meta.Atime)
	addTime(facts, "y", "Y", mtime)
	addTime(facts, "z", "Z", meta.Ctime)
	facts["w"], facts["W"] = textVal("-"), numVal(0)
}

// addTime adds one time under its text and its seconds directive.
func addTime(facts map[string]statValue, text, secs string, t time.Time) {
	facts[text], facts[secs] = textVal(formatStrftime(t, statTimeFormat)), numVal(t.Unix())
}

// fsFacts is every -f directive's value for op on a file system of type
// fstype; the ID and type number are not known through Statfs, so 0.
func fsFacts(op string, st coreutils.FSStats, fstype string) map[string]statValue {
	bs := uint64(max(st.BlockSize, 1))
	return map[string]statValue{
		"n": textVal(op), "i": baseVal(0, 16), "l": numVal(statNameMax), "t": baseVal(0, 16),
		"T": textVal(fstype), "s": unsignedVal(bs), "S": unsignedVal(bs),
		"b": unsignedVal(st.Total / bs), "f": unsignedVal(st.Free / bs), "a": unsignedVal(st.Avail / bs),
		"c": unsignedVal(st.Files), "d": unsignedVal(st.FilesFree),
	}
}
