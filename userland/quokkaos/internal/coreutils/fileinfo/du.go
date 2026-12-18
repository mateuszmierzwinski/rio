package fileinfo

import (
	"context"
	"flag"
	"fmt"
	"io/fs"
	"strconv"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// du's usage and letters.
const (
	duUsage  = "du [-abchkLmsx] [--apparent-size] [-d N] [file...]"
	duBools  = "abchkLmsx"
	duValues = "d"
)

// duUnits are the block sizes of du's units; unitHuman is apart.
var duUnits = map[int]uint64{unitKilo: 1024, unitMega: 1 << 20, unitByte: 1}

// duTool sums the space each operand takes, directory by directory. Each
// inode counts once (by device and inode number), so hard links are not
// counted twice and a directory reached again through -L ends the descent.
type duTool struct{}

// Run sums each operand (".", when none).
func (duTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, operands, err := parseDuArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if len(operands) == 0 {
		operands = []string{"."}
	}
	r := &duRun{ctx: ctx, env: env, o: o, seen: map[fileID]bool{}}
	var total uint64
	for _, op := range operands {
		total += r.operand(op)
	}
	if o.total {
		r.print(total, "total")
	}
	return r.status
}

// parseDuArgs reads du's options; -s is -d 0, and refused with -a.
func parseDuArgs(env *coreutils.Env, args []string) (duOptions, []string, error) {
	o := duOptions{maxDepth: -1}
	fs := getopt.NewFlagSet("du", duUsage, env.Stderr)
	bindDuUnits(fs, &o)
	fs.BoolVar(&o.all, "a", false, "every file, not only directories")
	fs.BoolVar(&o.all, "all", false, "as -a")
	fs.BoolVar(&o.summarize, "s", false, "only a total for each operand")
	fs.BoolVar(&o.summarize, "summarize", false, "as -s")
	fs.BoolVar(&o.total, "c", false, "a grand total")
	fs.BoolVar(&o.total, "total", false, "as -c")
	fs.BoolVar(&o.oneFS, "x", false, "stay on one file system")
	fs.BoolVar(&o.oneFS, "one-file-system", false, "as -x")
	fs.BoolVar(&o.deref, "L", false, "follow every link")
	fs.BoolVar(&o.deref, "dereference", false, "as -L")
	fs.IntVar(&o.maxDepth, "d", -1, "print totals only N or fewer levels down")
	fs.IntVar(&o.maxDepth, "max-depth", -1, "as -d")
	operands, err := getopt.Parse(fs, args, duBools, duValues)
	if err != nil {
		return o, nil, err
	}
	return o, operands, checkDuOptions(env, &o)
}

// bindDuUnits binds the units -k, -m, -b and -h (the last wins) and
// --apparent-size, which -b implies.
func bindDuUnits(fs *flag.FlagSet, o *duOptions) {
	fs.Var(choiceFlag{dst: &o.unit, val: unitKilo}, "k", "1K blocks (the default)")
	fs.Var(choiceFlag{dst: &o.unit, val: unitMega}, "m", "1M blocks")
	fs.Var(choiceFlag{dst: &o.unit, val: unitByte, also: &o.apparent}, "b", "bytes, apparent size")
	fs.Var(choiceFlag{dst: &o.unit, val: unitByte, also: &o.apparent}, "bytes", "as -b")
	fs.Var(choiceFlag{dst: &o.unit, val: unitHuman}, "h", "sizes as 1K, 234M, 2G")
	fs.Var(choiceFlag{dst: &o.unit, val: unitHuman}, "human-readable", "as -h")
	fs.BoolVar(&o.apparent, "apparent-size", false, "sizes in bytes, not blocks used")
}

// checkDuOptions refuses -s with -a and makes -s a depth of 0.
func checkDuOptions(env *coreutils.Env, o *duOptions) error {
	if o.summarize && o.all {
		return usageError(env, "du", errSummarizeAll.Error())
	}
	if o.summarize {
		o.maxDepth = 0
	}
	return nil
}

// operand sums one operand and returns its size.
func (r *duRun) operand(op string) uint64 {
	info, err := r.infoOf(op)
	if err != nil {
		r.fail(op, err)
		return 0
	}
	r.rootDev = coreutils.MetaOf(info).Dev
	return r.walk(op, info, 0)
}

// infoOf is p's information: the link itself, unless -L (when a dangling
// link is still itself).
func (r *duRun) infoOf(p string) (fs.FileInfo, error) {
	if r.o.deref {
		if info, err := r.env.FS.Stat(p); err == nil {
			return info, nil
		}
	}
	return r.env.FS.Lstat(p)
}

// walk sums p (and below it, for a directory), printing what the depth and
// -a allow. An inode already counted adds nothing and is not descended.
func (r *duRun) walk(p string, info fs.FileInfo, depth int) uint64 {
	meta := coreutils.MetaOf(info)
	id := fileID{dev: meta.Dev, ino: meta.Ino}
	if r.seen[id] {
		return 0
	}
	r.seen[id] = true
	size := r.sizeOf(info, meta)
	if info.IsDir() {
		size += r.walkChildren(p, depth)
	}
	if r.shown(info.IsDir(), depth) {
		r.print(size, p)
	}
	return size
}

// sizeOf is a file's own size: allocated blocks, or --apparent-size's bytes.
func (r *duRun) sizeOf(info fs.FileInfo, meta coreutils.FileMeta) uint64 {
	if r.o.apparent {
		return uint64(max(info.Size(), 0))
	}
	return uint64(max(meta.Blocks, 0)) * 512
}

// walkChildren sums a directory's entries; with -x those on another file
// system are skipped.
func (r *duRun) walkChildren(dir string, depth int) uint64 {
	des, err := r.env.FS.ReadDir(dir)
	if err != nil {
		r.fail(dir, err)
		return 0
	}
	var total uint64
	for _, de := range des {
		if r.ctx.Err() != nil {
			return total
		}
		p := joinPath(dir, de.Name())
		info, err := r.infoOf(p)
		if err != nil {
			r.fail(p, err)
			continue
		}
		if r.o.oneFS && info.IsDir() && coreutils.MetaOf(info).Dev != r.rootDev {
			continue
		}
		total += r.walk(p, info, depth+1)
	}
	return total
}

// shown is whether a line is printed for something depth levels down:
// an operand always, a directory within -d, a file only with -a.
func (r *duRun) shown(isDir bool, depth int) bool {
	if depth == 0 {
		return true
	}
	if r.o.maxDepth >= 0 && depth > r.o.maxDepth {
		return false
	}
	return isDir || r.o.all
}

// print writes "SIZE\tNAME".
func (r *duRun) print(bytes uint64, name string) {
	_, _ = fmt.Fprintf(r.env.Stdout, "%s\t%s\n", r.sizeText(bytes), name)
}

// sizeText is bytes in du's unit, rounded up.
func (r *duRun) sizeText(bytes uint64) string {
	if r.o.unit == unitHuman {
		return humanSize(bytes, 1024)
	}
	return strconv.FormatUint(ceilDiv(bytes, duUnits[r.o.unit]), 10)
}

// fail reports a path du could not read; the status becomes 1.
func (r *duRun) fail(p string, err error) {
	r.status = coreutils.ReportFile(r.env, "du", p, coreutils.CleanErr(err))
}
