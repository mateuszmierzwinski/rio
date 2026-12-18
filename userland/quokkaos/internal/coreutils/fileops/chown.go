package fileops

import (
	"context"
	"io/fs"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const (
	chownUsage = "chown [-Rhvcf] [OWNER][:[GROUP]] FILE... | chown [-Rhvcf] --reference=RFILE FILE..."
	chgrpUsage = "chgrp [-Rhvcf] GROUP FILE... | chgrp [-Rhvcf] --reference=RFILE FILE..."
)

// chownTool changes files' owner and group, as GNU chown.
type chownTool struct{}

// chgrpTool changes files' group, as GNU chgrp.
type chgrpTool struct{}

// ownerChanger applies one owner change to each path. Under -R, and with
// -h, a symbolic link has its own owner changed (Lchown) and is never
// followed.
type ownerChanger struct {
	env       *coreutils.Env
	name      string
	o         chownOptions
	ch        ownerChange
	groupOnly bool
}

// Run changes each operand's owner.
func (chownTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	return runOwner(ctx, env, args, "chown")
}

// Run changes each operand's group.
func (chgrpTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	return runOwner(ctx, env, args, "chgrp")
}

// runOwner is chown or chgrp, which differ only in how the owner operand
// reads.
func runOwner(ctx context.Context, env *coreutils.Env, args []string, name string) int {
	o, operands, err := parseOwner(env, name, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	oc := ownerChanger{env: env, name: name, o: o, groupOnly: name == "chgrp"}
	files, status := oc.settle(operands)
	if status != 0 {
		return status
	}
	for _, f := range files {
		status |= oc.changeOperand(ctx, f)
	}
	return status
}

// parseOwner reads chown's and chgrp's options.
func parseOwner(env *coreutils.Env, name string, args []string) (chownOptions, []string, error) {
	var o chownOptions
	usage := chownUsage
	if name == "chgrp" {
		usage = chgrpUsage
	}
	fs := getopt.NewFlagSet(name, usage, env.Stderr)
	fs.BoolVar(&o.recursive, "R", false, "operate on files and directories recursively")
	fs.BoolVar(&o.recursive, "recursive", false, "same as -R")
	fs.BoolVar(&o.noDeref, "h", false, "change a symbolic link itself, not its referent")
	fs.BoolVar(&o.noDeref, "no-dereference", false, "same as -h")
	fs.BoolVar(&o.verbose, "v", false, "print a line for every file processed")
	fs.BoolVar(&o.changes, "c", false, "like -v, but only when a change is made")
	fs.BoolVar(&o.quiet, "f", false, "suppress most error messages")
	fs.BoolVar(&o.quiet, "silent", false, "same as -f")
	fs.StringVar(&o.ref, "reference", "", "use RFILE's owner and group")
	operands, err := getopt.Parse(fs, args, "Rhvcf", "")
	return o, operands, err
}

// settle decides the change (from --reference or the owner operand) and
// returns the files left to change.
func (oc *ownerChanger) settle(operands []string) ([]string, int) {
	if oc.o.ref != "" {
		fi, err := oc.env.FS.Stat(oc.o.ref)
		if err != nil {
			return nil, fail(oc.env, oc.name, "failed to get attributes of", oc.o.ref, err)
		}
		m := coreutils.MetaOf(fi)
		oc.ch = ownerChange{uid: m.UID, gid: m.GID}
		if oc.groupOnly {
			oc.ch.uid = -1
		}
		return operands, 0
	}
	if len(operands) < 2 {
		return nil, usageFail(oc.env, oc.name, missingAfter(firstOf(operands)))
	}
	ch, status := oc.parseSpec(operands[0])
	oc.ch = ch
	return operands[1:], status
}

// parseSpec reads the owner operand: a group for chgrp; for chown user,
// user:group, :group, or user: (the user's login group).
func (oc *ownerChanger) parseSpec(spec string) (ownerChange, int) {
	ch := ownerChange{uid: -1, gid: -1}
	user, group, sep := "", spec, false
	if !oc.groupOnly {
		user, group, sep = splitOwnerSpec(spec)
	}
	var err error
	if user != "" {
		if ch.uid, err = coreutils.LookupUID(oc.env, user); err != nil {
			return ch, failPlain(oc.env, oc.name, "invalid user: "+coreutils.QuoteAlways(spec))
		}
	}
	if group != "" {
		if ch.gid, err = coreutils.LookupGID(oc.env, group); err != nil {
			return ch, failPlain(oc.env, oc.name, "invalid group: "+coreutils.QuoteAlways(spec))
		}
	}
	if sep && group == "" && user != "" {
		ch.gid = loginGroup(oc.env, ch.uid)
	}
	return ch, 0
}

// loginGroup is a user's group from /etc/passwd, -1 when it has none.
func loginGroup(env *coreutils.Env, uid int) int {
	for _, u := range coreutils.Users(env) {
		if u.UID == uid {
			return u.GID
		}
	}
	return -1
}

// firstOf is the first operand, "" when there is none.
func firstOf(operands []string) string {
	if len(operands) == 0 {
		return ""
	}
	return operands[0]
}

// changeOperand changes one operand and, under -R, the tree below it,
// which is walked without following links.
func (oc ownerChanger) changeOperand(ctx context.Context, p string) int {
	stat := oc.env.FS.Stat
	if oc.o.noDeref || oc.o.recursive {
		stat = oc.env.FS.Lstat
	}
	fi, err := stat(p)
	if err != nil {
		return oc.failed("cannot access", p, err)
	}
	if !oc.o.recursive {
		return oc.change(p, fi, oc.o.noDeref)
	}
	return walkRun{ctx: ctx, env: oc.env, name: oc.name, visitor: oc}.walk(p, fi)
}

// visit changes one path met while walking: a link itself, never what it
// points to.
func (oc ownerChanger) visit(p string, fi fs.FileInfo) int {
	return oc.change(p, fi, isSymlink(fi))
}

// change sets one file's owner (Lchown when link is set) and prints the
// -v or -c line.
func (oc ownerChanger) change(p string, fi fs.FileInfo, link bool) int {
	call := oc.env.FS.Chown
	if link {
		call = oc.env.FS.Lchown
	}
	before := coreutils.MetaOf(fi)
	if err := call(p, oc.ch.uid, oc.ch.gid); err != nil {
		return oc.failed(oc.failAction(), p, err)
	}
	after := ownerChange{uid: keepID(oc.ch.uid, before.UID), gid: keepID(oc.ch.gid, before.GID)}
	if oc.o.verbose || (oc.o.changes && (after.uid != before.UID || after.gid != before.GID)) {
		what, from, to := oc.describe(ownerChange{uid: before.UID, gid: before.GID}, after)
		writeOwnerChange(oc.env.Stdout, what, p, from, to)
	}
	return 0
}

// keepID is want, or have when want is -1 (unchanged).
func keepID(want, have int) int {
	if want < 0 {
		return have
	}
	return want
}

// describe is what -v names: "group" with group names when only the group
// was asked for, "ownership" with user or user:group names otherwise.
func (oc ownerChanger) describe(before, after ownerChange) (string, string, string) {
	if oc.groupOnly || oc.ch.uid < 0 {
		return "group", coreutils.GroupName(oc.env, before.gid), coreutils.GroupName(oc.env, after.gid)
	}
	if oc.ch.gid < 0 {
		return "ownership", coreutils.UserName(oc.env, before.uid), coreutils.UserName(oc.env, after.uid)
	}
	return "ownership", oc.pairName(before), oc.pairName(after)
}

// pairName is "user:group".
func (oc ownerChanger) pairName(c ownerChange) string {
	return coreutils.UserName(oc.env, c.uid) + ":" + coreutils.GroupName(oc.env, c.gid)
}

// failAction is GNU's wording of a failed change.
func (oc ownerChanger) failAction() string {
	if oc.groupOnly || oc.ch.uid < 0 {
		return "changing group of"
	}
	return "changing ownership of"
}

// failed reports an error unless -f; the status is 1 either way.
func (oc ownerChanger) failed(action, p string, err error) int {
	if oc.o.quiet {
		return 1
	}
	return fail(oc.env, oc.name, action, p, err)
}
