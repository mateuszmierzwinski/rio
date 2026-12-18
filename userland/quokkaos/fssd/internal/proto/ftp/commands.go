package ftp

// newCommandTable is every command the server knows, by verb. Aliases
// (XPWD, XCWD, XMKD, XRMD) share their handler. Commands that need an
// argument are wrapped in needsArg; those that move data in needsData, so a
// missing argument or data connection is refused before anything is touched.
func newCommandTable(allowActive bool) map[string]commandHandler {
	t := map[string]commandHandler{}
	addSessionCommands(t, allowActive)
	addNavigationCommands(t)
	addDataCommands(t)
	addListingCommands(t)
	addTransferCommands(t)
	addFileCommands(t)
	return t
}

// addSessionCommands are sign-in and the session's settings.
func addSessionCommands(t map[string]commandHandler, allowActive bool) {
	t["USER"] = needsArg{userCmd{}}
	t["PASS"] = needsArg{passCmd{}}
	t["QUIT"] = quitCmd{}
	t["NOOP"] = fixedReply{200, msgOK}
	t["SYST"] = fixedReply{215, msgSystem}
	t["ALLO"] = fixedReply{202, msgAllo}
	t["SITE"] = fixedReply{502, msgNotImplemented}
	t["FEAT"] = featCmd{features: featureList(allowActive)}
	t["OPTS"] = needsArg{optsCmd{}}
	t["HELP"] = helpCmd{}
	t["STAT"] = statCmd{}
	t["TYPE"] = needsArg{typeCmd{}}
	t["MODE"] = needsArg{onlyValue{want: "S", text: msgModeS}}
	t["STRU"] = needsArg{onlyValue{want: "F", text: msgStruF}}
}

// addNavigationCommands are the working directory.
func addNavigationCommands(t map[string]commandHandler) {
	t["PWD"] = pwdCmd{}
	t["XPWD"] = pwdCmd{}
	t["CWD"] = needsArg{changeDirCmd{code: 250}}
	t["XCWD"] = needsArg{changeDirCmd{code: 250}}
	t["CDUP"] = cdupCmd{}
}

// addDataCommands prepare the data connection.
func addDataCommands(t map[string]commandHandler) {
	t["PASV"] = pasvCmd{}
	t["EPSV"] = epsvCmd{}
	t["PORT"] = needsArg{activeCmd{extended: false}}
	t["EPRT"] = needsArg{activeCmd{extended: true}}
}

// addListingCommands are the directory listings.
func addListingCommands(t map[string]commandHandler) {
	t["LIST"] = needsData{listCmd{namesOnly: false}}
	t["NLST"] = needsData{listCmd{namesOnly: true}}
	t["MLSD"] = needsData{mlsdCmd{}}
	t["MLST"] = mlstCmd{}
}

// addTransferCommands move files.
func addTransferCommands(t map[string]commandHandler) {
	t["RETR"] = needsArg{needsData{retrCmd{}}}
	t["STOR"] = needsArg{needsData{storCmd{}}}
	t["APPE"] = needsArg{needsData{appeCmd{}}}
	t["REST"] = needsArg{restCmd{}}
	t["ABOR"] = aborCmd{}
}

// addFileCommands change and describe files.
func addFileCommands(t map[string]commandHandler) {
	t["SIZE"] = needsArg{sizeCmd{}}
	t["MDTM"] = needsArg{mdtmCmd{}}
	t["DELE"] = needsArg{deleCmd{}}
	t["MKD"] = needsArg{mkdCmd{}}
	t["XMKD"] = needsArg{mkdCmd{}}
	t["RMD"] = needsArg{rmdCmd{}}
	t["XRMD"] = needsArg{rmdCmd{}}
	t["RNFR"] = needsArg{rnfrCmd{}}
	t["RNTO"] = needsArg{rntoCmd{}}
}

// newPreAuthSet is the commands allowed before login.
func newPreAuthSet() map[string]bool {
	return map[string]bool{
		"USER": true, "PASS": true, "QUIT": true, "FEAT": true,
		"SYST": true, "NOOP": true, "OPTS": true,
	}
}

// needsArg refuses a command sent without its argument (501).
type needsArg struct{ next commandHandler }

func (n needsArg) handle(s *session, arg string) {
	if arg == "" {
		s.reply(501, msgArgSyntax)
		return
	}
	n.next.handle(s, arg)
}

// needsData refuses a transfer when no data connection was prepared (425).
type needsData struct{ next commandHandler }

func (n needsData) handle(s *session, arg string) {
	if s.data == nil {
		s.reply(425, msgNoData)
		return
	}
	n.next.handle(s, arg)
}

// fixedReply is a command answered with one fixed line (NOOP, SYST, ALLO,
// SITE).
type fixedReply struct {
	code int
	text string
}

func (f fixedReply) handle(s *session, _ string) {
	s.reply(f.code, f.text)
}
