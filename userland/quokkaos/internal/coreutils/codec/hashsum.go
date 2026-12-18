package codec

import (
	"context"
	"encoding/hex"
	"flag"
	"hash"
	"io"

	"mattmierzwinski.com/rio/userland/quokkaos/internal/coreutils"
	"mattmierzwinski.com/rio/userland/quokkaos/internal/getopt"
)

// hashTool is one of the digest commands (md5sum, sha1sum, sha2's four):
// it prints each input's digest, or checks a list of them with -c.
type hashTool struct {
	name    string
	tag     string // the BSD tag: MD5, SHA256 …
	newHash func() hash.Hash
}

// Run prints or checks digests.
func (t hashTool) Run(ctx context.Context, env *coreutils.Env, args []string) int {
	o, err := t.parseArgs(env, args)
	if err != nil {
		return reportArgError(env, t.name, err)
	}
	if o.check {
		return t.checkLists(ctx, env, o)
	}
	return t.printDigests(ctx, env, o)
}

// parseArgs reads the options and refuses the combinations GNU refuses.
func (t hashTool) parseArgs(env *coreutils.Env, args []string) (hashOptions, error) {
	var o hashOptions
	fs := getopt.NewFlagSet(t.name, t.name+" [-bctw] [--tag] [--status] [--quiet] [--strict] [FILE]...", env.Stderr)
	defineHashFlags(fs, &o)
	files, err := getopt.Parse(fs, args, "bctw", "")
	if err != nil {
		return o, err
	}
	o.files = files
	return o, validateHashOptions(o)
}

// defineHashFlags binds every option to o.
func defineHashFlags(fs *flag.FlagSet, o *hashOptions) {
	boolFlag(fs, &o.binary, "read in binary mode (marks the name with *)", "b", "binary")
	boolFlag(fs, &o.text, "read in text mode (the default)", "t", "text")
	boolFlag(fs, &o.check, "read checksums from the FILEs and check them", "c", "check")
	boolFlag(fs, &o.tag, "create a BSD-style checksum", "tag")
	boolFlag(fs, &o.status, "print nothing when checking; the status tells", "status")
	boolFlag(fs, &o.quiet, "do not print OK for each verified file", "quiet")
	boolFlag(fs, &o.strict, "fail on improperly formatted checksum lines", "strict")
	boolFlag(fs, &o.warn, "warn about improperly formatted checksum lines", "w", "warn")
	boolFlag(fs, &o.ignoreMissing, "do not fail or report status for missing files", "ignore-missing")
}

// validateHashOptions is GNU's refusals: --tag or -b/-t with -c, --tag
// with -t, and the checking options without -c.
func validateHashOptions(o hashOptions) error {
	switch {
	case o.check && o.tag:
		return usageError{msg: "the --tag option is meaningless when verifying checksums"}
	case o.check && (o.binary || o.text):
		return usageError{msg: "the --binary and --text options are meaningless when verifying checksums"}
	case o.tag && o.text:
		return usageError{msg: "--tag does not support --text mode"}
	case o.check:
		return nil
	}
	for _, c := range checkOnlyOptions(o) {
		if c.set {
			return usageError{msg: "the --" + c.name + " option is meaningful only when verifying checksums"}
		}
	}
	return nil
}

// checkOnlyOptions is the options that mean something only with -c, in
// the order GNU names them.
func checkOnlyOptions(o hashOptions) []namedOption {
	return []namedOption{{"ignore-missing", o.ignoreMissing}, {"status", o.status},
		{"warn", o.warn}, {"quiet", o.quiet}, {"strict", o.strict}}
}

// printDigests prints "DIGEST  name" (or the BSD form) for each input.
func (t hashTool) printDigests(ctx context.Context, env *coreutils.Env, o hashOptions) int {
	return coreutils.ForEachInput(env, t.name, o.files, func(r io.Reader, file string) error {
		digest, err := t.digestOf(ctxReader{ctx: ctx, r: r})
		if err != nil {
			return err
		}
		_, err = io.WriteString(env.Stdout, formatDigestLine(t.tag, digest, file, o.tag, o.binary && !o.text))
		return err
	})
}

// digestOf is r's digest in lower-case hex, read as a stream.
func (t hashTool) digestOf(r io.Reader) (string, error) {
	h := t.newHash()
	if _, err := io.CopyBuffer(h, r, make([]byte, readChunk)); err != nil {
		return "", err
	}
	return hex.EncodeToString(h.Sum(nil)), nil
}

// hexLen is the length of this tool's digest in hex.
func (t hashTool) hexLen() int { return 2 * t.newHash().Size() }
