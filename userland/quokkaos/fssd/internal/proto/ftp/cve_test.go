package ftp

// The FTP product-class CVE regression suite (Rule 25). Each test is an
// attack that has worked on some FTP server — vsftpd, ProFTPD, Pure-FTPd,
// wu-ftpd, FileZilla Server, Serv-U — replayed against this one.

import (
	"bufio"
	"fmt"
	"io"
	"net"
	"os"
	"path/filepath"
	"strings"
	"testing"
	"time"
)

const secretBody = "TOP-SECRET-HOST-FILE"

// plantSecret puts a file beside (outside) the shares.
func (e *testEnv) plantSecret(t *testing.T) string {
	t.Helper()
	p := filepath.Join(e.root, "secret.txt")
	if err := os.WriteFile(p, []byte(secretBody), 0o644); err != nil {
		t.Fatal(err)
	}
	return p
}

// refused asserts a command is answered with a 5xx and never starts a
// transfer.
func (c *client) refused(format string, args ...any) string {
	c.t.Helper()
	code, msg := c.send(format, args...)
	if code < 500 || code > 599 {
		c.t.Errorf("%q: reply %d %q; want 5xx", fmt.Sprintf(format, args...), code, msg)
	}
	return msg
}

// Path traversal: wu-ftpd/ProFTPD/Serv-U "../" and backslash classes
// (CVE-2001-0054, CVE-2004-1135, CVE-2011-4130 family), FileZilla's
// encoded-dot variants, absolute host paths, the reserved area.
func TestCVEPathTraversal(t *testing.T) {
	e := startServer(t, fastConfig())
	e.plantSecret(t)
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.expect(250, "CWD /pub")
	attacks := []string{
		"../secret.txt", "../../secret.txt", "/pub/../../secret.txt", "/../secret.txt",
		"..\\secret.txt", "..\\..\\secret.txt", "/pub/a\\..\\..\\secret.txt",
		"%2e%2e/secret.txt", "..%2fsecret.txt", "%2e%2e%5csecret.txt", "....//secret.txt",
		"/etc/passwd", "//etc/passwd", e.root + "/secret.txt", "~/secret.txt", "/pub/.fssd/tmp",
		"/pub/.FSSD", "...", "/pub/\xc0\xae\xc0\xae/secret.txt",
	}
	d := c.epsv()
	defer func() { _ = d.Close() }()
	for _, a := range attacks {
		c.refused("RETR %s", a)
		c.refused("SIZE %s", a)
		c.refused("CWD %s", a)
	}
	if got := c.pwd(); got != "/pub" {
		t.Errorf("traversal moved the CWD to %q", got)
	}
	for range 10 {
		c.send("CWD ..")
	}
	if got := c.pwd(); got != "/" {
		t.Errorf("CWD .. past the root reached %q", got)
	}
}

// FTP bounce (CVE-1999-0017, CERT CA-1997-27): PORT/EPRT naming a third
// party or a privileged port must be refused, and refused before any dial.
func TestCVEFTPBounce(t *testing.T) {
	cfg := fastConfig()
	cfg.AllowActive = true
	e := startServer(t, cfg)
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	for _, a := range []string{"PORT 192,0,2,1,31,144", "PORT 127,0,0,2,200,1", "PORT 127,0,0,1,0,25",
		"PORT 127,0,0,1,0,21", "EPRT |1|192.0.2.1|8080|", "EPRT |1|127.0.0.1|22|", "EPRT |2|::1|50000|"} {
		c.expect(500, "%s", a)
	}
	c.expect(425, "RETR /pub/x") // nothing was prepared
	off := startServer(t, fastConfig())
	c2 := dial(t, off.addr)
	c2.login("alice", "wonderland")
	c2.expect(502, "PORT 127,0,0,1,200,1")
}

// PASV port stealing / data hijack (CVE-1999-0351; Pure-FTPd and vsftpd
// "data connection from a different address"): a third party racing to the
// passive port must not get or feed the data.
func TestCVEPassivePortStealing(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	msg := c.expect(229, "EPSV")
	port := msg[strings.Index(msg, "|||")+3 : strings.LastIndex(msg, "|)")]
	thief := dialFrom(t, "127.0.0.2", "127.0.0.1:"+port)
	defer func() { _ = thief.Close() }()
	_, _ = io.WriteString(thief, "EVIL")
	c.expect(150, "STOR /pub/stolen.txt")
	time.Sleep(100 * time.Millisecond) // the server sees the thief first
	good := c.dialData("127.0.0.1:" + port)
	_, _ = io.WriteString(good, "GOOD")
	_ = good.Close()
	c.read(226)
	if got := e.readFile(t, "pub", "stolen.txt"); got != "GOOD" {
		t.Errorf("stored %q; the foreign data connection was used", got)
	}
	_ = thief.SetReadDeadline(time.Now().Add(5 * time.Second))
	if _, err := thief.Read(make([]byte, 1)); err == nil || isTimeout(err) {
		t.Error("the foreign data connection was not closed")
	}
}

// dialFrom dials addr from a chosen local loopback address.
func dialFrom(t *testing.T, local, addr string) net.Conn {
	t.Helper()
	d := net.Dialer{LocalAddr: &net.TCPAddr{IP: net.ParseIP(local)}, Timeout: 5 * time.Second}
	c, err := d.Dial("tcp", addr)
	if err != nil {
		t.Fatalf("dial from %s: %v", local, err)
	}
	return c
}

// Pre-authentication command use (vsftpd/ProFTPD pre-auth bugs, e.g.
// ProFTPD mod_copy CVE-2015-3306 reached SITE before login).
func TestCVEPreAuthCommands(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	for _, cmd := range []string{"PASV", "EPSV", "PORT 127,0,0,1,200,1", "LIST", "NLST", "MLSD", "MLST /",
		"RETR /pub/x", "STOR /pub/x", "APPE /pub/x", "DELE /pub/x", "MKD /pub/x", "RMD /pub/x",
		"RNFR /pub/x", "RNTO /pub/y", "CWD /pub", "PWD", "SIZE /pub/x", "MDTM /pub/x", "REST 1",
		"SITE CPFR /etc/passwd", "SITE CPTO /pub/x", "STAT /", "HELP", "TYPE I", "ABOR", "ALLO 1"} {
		c.expect(530, "%s", cmd)
	}
	if names := e.readDirNames(t, "pub"); names != "" {
		t.Errorf("pre-auth commands touched the share: %q", names)
	}
}

// Brute force (Pure-FTPd/FileZilla Server lack of lockout class): a wrong
// password costs FailDelay, the connection closes after MaxLoginFailures,
// a lockout from the Authenticator closes it at once, and a wrong user
// reads exactly like a wrong password (no user enumeration).
func TestCVEBruteForce(t *testing.T) {
	cfg := fastConfig()
	cfg.FailDelay = 50 * time.Millisecond
	e := startServer(t, cfg)
	c := dial(t, e.addr)
	start := time.Now()
	c.expect(331, "USER alice")
	wrongPass := c.expect(530, "PASS guess1")
	c.expect(331, "USER nosuchuser")
	wrongUser := c.expect(530, "PASS guess2")
	if wrongPass != wrongUser {
		t.Errorf("wrong user %q differs from wrong password %q", wrongUser, wrongPass)
	}
	c.expect(331, "USER alice")
	c.expect(421, "PASS guess3")
	if time.Since(start) < 3*cfg.FailDelay {
		t.Error("failures were not delayed")
	}
	if !c.closedByServer() {
		t.Error("connection left open after MaxLoginFailures")
	}
	l := dial(t, e.addr)
	l.expect(331, "USER locked")
	l.expect(421, "PASS anything")
	if !l.closedByServer() {
		t.Error("locked-out connection left open")
	}
}

// Overlong lines / memory exhaustion (wu-ftpd/ProFTPD/Serv-U long-command
// overflows, CVE-2000-0573, CVE-2004-0330 class).
func TestCVEOverlongLine(t *testing.T) {
	e := startServer(t, fastConfig())
	ok := dial(t, e.addr)
	ok.expect(200, "NOOP %s", strings.Repeat("x", maxLineBytes-6))
	c := dial(t, e.addr)
	go func() { _, _ = io.WriteString(c.raw, strings.Repeat("A", 4<<20)) }()
	if code, _ := c.readAny(); code != 500 {
		t.Errorf("overlong line got %d", code)
	}
	if !c.closedByServer() {
		t.Error("connection left open after an overlong line")
	}
	long := dial(t, e.addr)
	long.login("alice", "wonderland")
	long.refused("MKD /pub/%s", strings.Repeat("d", 300)) // one component over 255
}

// Connection floods (vsftpd max_clients/max_per_ip, CVE-2004-2259 class
// resource exhaustion): caps hold and the service keeps serving.
func TestCVEConnectionFlood(t *testing.T) {
	cfg := fastConfig()
	cfg.MaxConns, cfg.MaxConnsPerIP = 4, 4
	e := startServer(t, cfg)
	var held []net.Conn
	greeted := 0
	for range 20 {
		raw, err := net.Dial("tcp", e.addr)
		if err != nil {
			t.Fatal(err)
		}
		held = append(held, raw)
		_ = raw.SetReadDeadline(time.Now().Add(5 * time.Second))
		line, _ := bufio.NewReader(raw).ReadString('\n')
		if strings.HasPrefix(line, "220 ") {
			greeted++
		}
	}
	if greeted != 4 {
		t.Errorf("%d connections admitted; cap is 4", greeted)
	}
	for _, h := range held {
		_ = h.Close()
	}
	time.Sleep(200 * time.Millisecond)
	dial(t, e.addr).login("alice", "wonderland")
}

// CRLF / command injection through arguments and names (ProFTPD
// CVE-2010-3867-style Telnet IAC handling, FileZilla reply injection,
// SMTP-smuggling-like bare CR): a bare CR, LF or NUL in a command is a
// syntax error, and no name can break a reply or listing line.
func TestCVECRLFInjection(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.rawWrite("MKD /pub/a\rDELE /pub/b\r\n")
	if code, _ := c.readAny(); code != 500 {
		t.Errorf("bare CR got %d", code)
	}
	c.rawWrite("MKD /pub/a\x00b\r\n")
	if code, _ := c.readAny(); code != 500 {
		t.Errorf("NUL got %d", code)
	}
	if got := c.expect(257, `MKD /pub/q"uote`); got != `"/pub/q""uote" created.` {
		t.Errorf("257 quoting = %q", got)
	}
	c.rawWrite("\xff\xf4\xff\xf2ABOR\r\n")
	if code, _ := c.readAny(); code != 225 {
		t.Errorf("Telnet IP/DM + ABOR got %d", code)
	}
	e.writeFile(t, "pub", "evil\r\n226 Transfer complete.", "x")
	if list := c.download("NLST /pub"); strings.Contains(list, "226 Transfer") {
		t.Errorf("a name with CRLF reached the listing: %q", list)
	}
	if names := e.readDirNames(t, "pub"); strings.Contains(names, "DELE") || strings.Contains(names, "a\x00") {
		t.Errorf("injected command ran: %q", names)
	}
}

// Symlink escape (vsftpd/ProFTPD symlink-following, CVE-2021-46854 and the
// mod_copy symlink class): links placed in a share are invisible.
func TestCVESymlinkEscape(t *testing.T) {
	e := startServer(t, fastConfig())
	secret := e.plantSecret(t)
	pub := e.dirs["pub"]
	if os.Symlink(secret, filepath.Join(pub, "link.txt")) != nil || os.Symlink(e.root, filepath.Join(pub, "rootdir")) != nil {
		t.Fatal("cannot create symlinks")
	}
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	d := c.epsv()
	defer func() { _ = d.Close() }()
	c.refused("RETR /pub/link.txt")
	c.refused("RETR /pub/rootdir/secret.txt")
	c.refused("CWD /pub/rootdir")
	c.refused("SIZE /pub/link.txt")
	c.refused("DELE /pub/link.txt")
	c.refused("STOR /pub/rootdir/planted.txt")
	if list := c.download("LIST /pub"); strings.Contains(list, "link") || strings.Contains(list, "rootdir") {
		t.Errorf("links listed: %q", list)
	}
	if _, err := os.Stat(filepath.Join(e.root, "planted.txt")); err == nil {
		t.Error("a write escaped through a directory link")
	}
}

// Writes to a read-only share (ProFTPD <Limit> bypass class, CVE-2011-4130
// family; IDOR across shares).
func TestCVEReadOnlyShare(t *testing.T) {
	e := startServer(t, fastConfig())
	e.writeFile(t, "pub", "keep.txt", "keep")
	e.writeFile(t, "pub", "d/x", "")
	c := dial(t, e.addr)
	c.login("bob", "builder") // read-only on pub
	d := c.epsv()
	defer func() { _ = d.Close() }()
	c.refused("STOR /pub/new.txt")
	c.refused("STOR /pub/keep.txt")
	c.refused("APPE /pub/keep.txt")
	c.expect(350, "REST 2")
	c.refused("STOR /pub/keep.txt")
	c.refused("DELE /pub/keep.txt")
	c.refused("MKD /pub/m")
	c.refused("RMD /pub/d")
	c.expect(350, "RNFR /pub/keep.txt")
	c.refused("RNTO /pub/moved.txt")
	if got := e.readFile(t, "pub", "keep.txt"); got != "keep" {
		t.Errorf("read-only file changed: %q", got)
	}
	if mlsd := c.download("MLSD /pub"); !strings.Contains(mlsd, "perm=r; keep.txt") {
		t.Errorf("MLSD advertises write on a read-only share: %q", mlsd)
	}
}

// Broken access control between users: a share not given to a caller is
// indistinguishable from one that does not exist.
func TestCVEShareIsolation(t *testing.T) {
	e := startServer(t, fastConfig())
	e.writeFile(t, "private", "bob.txt", "bob's")
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	forbidden := c.refused("CWD /private")
	missing := c.refused("CWD /doesnotexist")
	if forbidden != missing {
		t.Errorf("forbidden %q differs from missing %q", forbidden, missing)
	}
	c.refused("SIZE /private/bob.txt")
	c.refused("MLST /private")
	c.refused("RNFR /private/bob.txt")
	if root := c.download("NLST /"); strings.Contains(root, "private") {
		t.Errorf("root lists bob's share: %q", root)
	}
}

// ABOR and REST edge cases (wu-ftpd/ProFTPD ABOR races, REST overflows).
func TestCVEAborRestEdges(t *testing.T) {
	e := startServer(t, fastConfig())
	e.writeFile(t, "pub", "big.bin", strings.Repeat("B", 32<<20))
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.expect(225, "ABOR")
	c.expect(225, "ABOR")
	c.expect(350, "REST 9223372036854775807")
	c.epsv()
	c.expect(554, "RETR /pub/big.bin")
	c.expect(501, "REST 9223372036854775808")
	c.expect(350, "REST 5")
	c.expect(550, "DELE /pub/nothing")
	if got := c.download("RETR /pub/big.bin"); len(got) != 32<<20 {
		t.Errorf("REST survived another command: got %d bytes", len(got))
	}
	d := c.epsv()
	c.expect(150, "RETR /pub/big.bin")
	time.Sleep(100 * time.Millisecond) // the server blocks: nobody reads
	c.expect(426, "ABOR")
	c.read(226)
	_ = d.Close()
	c.expect(200, "NOOP")
}

// Slowloris on the control connection (vsftpd/Pure-FTPd idle-session DoS):
// a line trickled one byte at a time must still arrive within IdleTimeout.
func TestCVESlowloris(t *testing.T) {
	cfg := fastConfig()
	cfg.IdleTimeout = 300 * time.Millisecond
	e := startServer(t, cfg)
	c := dial(t, e.addr)
	start := time.Now()
	for i := 0; i < 30 && time.Since(start) < 3*time.Second; i++ {
		if _, err := c.raw.Write([]byte("N")); err != nil {
			break
		}
		time.Sleep(50 * time.Millisecond)
	}
	if !c.closedByServer() {
		t.Error("a trickled line kept the session alive")
	}
	if time.Since(start) > 4*time.Second {
		t.Error("slowloris not cut off in time")
	}
}

// A passive listener nobody connects to is released after DataTimeout
// (passive-port exhaustion class), and the session carries on.
func TestCVEDataAcceptTimeout(t *testing.T) {
	cfg := fastConfig()
	cfg.DataTimeout = 300 * time.Millisecond
	e := startServer(t, cfg)
	e.writeFile(t, "pub", "a.txt", "a")
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	c.expect(229, "EPSV")
	c.expect(150, "RETR /pub/a.txt")
	c.read(425)
	c.expect(200, "NOOP")
}

// Error replies never carry host paths or OS text (information leak class,
// e.g. ProFTPD/Serv-U path disclosure in 550 replies).
func TestCVENoPathDisclosure(t *testing.T) {
	e := startServer(t, fastConfig())
	c := dial(t, e.addr)
	c.login("alice", "wonderland")
	var replies []string
	for _, cmd := range []string{"CWD /pub/none", "SIZE /pub/none", "MKD /docs/x", "RMD /pub", "DELE /pub/none",
		"MKD /pub/a/b/c", "RNFR /pub/none", "MLST /pub/none", "STAT /pub/none"} {
		_, msg := c.send("%s", cmd)
		replies = append(replies, msg)
	}
	all := strings.Join(replies, "\n")
	for _, leak := range []string{e.root, "/tmp", "no such file or directory:", "errno", "lstat", "open "} {
		if strings.Contains(all, leak) {
			t.Errorf("replies leak %q: %s", leak, all)
		}
	}
}
