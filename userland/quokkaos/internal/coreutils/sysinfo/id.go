package sysinfo

import (
	"context"
	"errors"
	"strconv"
	"strings"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

const idUsage = "id [-u|-g|-G] [-nrz] [USER]..."

// Messages of id's refused option combinations.
const (
	idOnlyOneChoice = `cannot print "only" of more than one choice`
	idDefaultFormat = "cannot print only names or real IDs in default format"
	idZeroDefault   = "option --zero not permitted in default format"
)

// idTool prints user and group ids, as GNU id: the default line
// `uid=0(root) gid=0(root) groups=0(root)` (with euid= and egid= when they
// differ), or with -u, -g or -G only those, by name with -n, real rather
// than effective with -r. A USER is read from /etc/passwd and /etc/group.
type idTool struct{}

func (idTool) Run(_ context.Context, env *coreutils.Env, args []string) int {
	o, users, err := parseIDArgs(env, args)
	if err != nil {
		return getopt.ExitStatus(err)
	}
	if msg := checkIDOptions(o); msg != "" {
		return usageFail(env, "id", msg, 1)
	}
	if len(users) == 0 {
		return printIdentity(env, o, processIdentity(env.Sys.IDs()))
	}
	status := 0
	for _, name := range users {
		who, err := userIdentity(env, name)
		if err != nil {
			status = coreutils.Report(env, "id", errors.New(coreutils.QuoteAlways(name)+": "+coreutils.ErrText(err)))
			continue
		}
		status = max(status, printIdentity(env, o, who))
	}
	return status
}

// parseIDArgs reads id's options and USER operands.
func parseIDArgs(env *coreutils.Env, args []string) (idOptions, []string, error) {
	var o idOptions
	fs := getopt.NewFlagSet("id", idUsage, env.Stderr)
	for _, f := range o.flagBindings() {
		fs.BoolVar(f.v, f.short, false, "print only the "+f.long)
		fs.BoolVar(f.v, f.long, false, "same as -"+f.short)
	}
	users, err := getopt.Parse(fs, args, "ugGnrz", "")
	return o, users, err
}

// checkIDOptions is what GNU's id refuses in o, "" when nothing.
func checkIDOptions(o idOptions) string {
	only := countTrue(o.user, o.group, o.groups)
	switch {
	case only > 1:
		return idOnlyOneChoice
	case only == 0 && (o.names || o.real):
		return idDefaultFormat
	case only == 0 && o.zero:
		return idZeroDefault
	}
	return ""
}

// processIdentity is the running process's ids.
func processIdentity(ids coreutils.IDs) identity {
	return identity{uid: ids.UID, gid: ids.GID, euid: ids.EUID, egid: ids.EGID, groups: ids.Groups}
}

// userIdentity is a USER's ids (a name, or a number /etc/passwd lists):
// its uid and primary group, and the groups /etc/group names it in.
func userIdentity(env *coreutils.Env, name string) (identity, error) {
	u, ok := findUser(coreutils.Users(env), name)
	if !ok {
		return identity{}, errNoSuchUser
	}
	return identity{uid: u.UID, gid: u.GID, euid: u.UID, egid: u.GID,
		groups: memberGroups(coreutils.Groups(env), u.Name)}, nil
}

// printIdentity prints one identity as o asks.
func printIdentity(env *coreutils.Env, o idOptions, who identity) int {
	if !o.user && !o.group && !o.groups {
		return emit(env, "id", defaultIDLine(env, who)+"\n")
	}
	ids, kind := idsToPrint(o, who)
	words, status := idWords(env, "id", ids, kind, o.names)
	sep := " "
	if o.zero {
		sep = "\x00"
	}
	end := string(terminator(o.zero))
	return max(emit(env, "id", strings.Join(words, sep)+end), status)
}

// idsToPrint is the ids -u, -g or -G asks for and whether they are user
// ids: effective ones unless -r.
func idsToPrint(o idOptions, who identity) ([]int, idKind) {
	switch {
	case o.user && o.real:
		return []int{who.uid}, userID
	case o.user:
		return []int{who.euid}, userID
	case o.group && o.real:
		return []int{who.gid}, groupID
	case o.group:
		return []int{who.egid}, groupID
	}
	return groupList(who), groupID
}

// idWords is each id as text, by name when names is set; an id with no
// name is printed as its number with a warning (from cmd) and status 1,
// as GNU's.
func idWords(env *coreutils.Env, cmd string, ids []int, kind idKind, names bool) ([]string, int) {
	words := make([]string, 0, len(ids))
	status := 0
	for _, id := range ids {
		if !names {
			words = append(words, strconv.Itoa(id))
			continue
		}
		name, ok := idName(env, id, kind)
		if !ok {
			status = coreutils.Report(env, cmd, errors.New("cannot find name for "+kind.String()+" ID "+name))
		}
		words = append(words, name)
	}
	return words, status
}

// defaultIDLine is id's line with no -u, -g or -G.
func defaultIDLine(env *coreutils.Env, who identity) string {
	parts := []string{"uid=" + idWithName(env, who.uid, userID), "gid=" + idWithName(env, who.gid, groupID)}
	if who.euid != who.uid {
		parts = append(parts, "euid="+idWithName(env, who.euid, userID))
	}
	if who.egid != who.gid {
		parts = append(parts, "egid="+idWithName(env, who.egid, groupID))
	}
	groups := groupList(who)
	named := make([]string, len(groups))
	for i, g := range groups {
		named[i] = idWithName(env, g, groupID)
	}
	return strings.Join(parts, " ") + " groups=" + strings.Join(named, ",")
}

// idWithName is "N(name)", or "N" when the id has no name.
func idWithName(env *coreutils.Env, id int, kind idKind) string {
	name, ok := idName(env, id, kind)
	if !ok {
		return strconv.Itoa(id)
	}
	return strconv.Itoa(id) + "(" + name + ")"
}

// idName is a user's or group's name; the number itself and false when
// /etc lists none.
func idName(env *coreutils.Env, id int, kind idKind) (string, bool) {
	if kind == userID {
		return nameOfUID(coreutils.Users(env), id)
	}
	return nameOfGID(coreutils.Groups(env), id)
}

// flagBindings is each of id's options with the field it sets.
func (o *idOptions) flagBindings() []boolFlag {
	return []boolFlag{{&o.user, "u", "user"}, {&o.group, "g", "group"}, {&o.groups, "G", "groups"},
		{&o.names, "n", "name"}, {&o.real, "r", "real"}, {&o.zero, "z", "zero"}}
}
