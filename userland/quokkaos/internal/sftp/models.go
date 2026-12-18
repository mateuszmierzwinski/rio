package sftp

// Packet types (draft-ietf-secsh-filexfer-02, version 3).
const (
	fxpInit     byte = 1
	fxpVersion  byte = 2
	fxpOpen     byte = 3
	fxpClose    byte = 4
	fxpRead     byte = 5
	fxpWrite    byte = 6
	fxpLstat    byte = 7
	fxpFstat    byte = 8
	fxpSetstat  byte = 9
	fxpFsetstat byte = 10
	fxpOpendir  byte = 11
	fxpReaddir  byte = 12
	fxpRemove   byte = 13
	fxpMkdir    byte = 14
	fxpRmdir    byte = 15
	fxpRealpath byte = 16
	fxpStat     byte = 17
	fxpRename   byte = 18
	fxpReadlink byte = 19
	fxpSymlink  byte = 20
	fxpStatus   byte = 101
	fxpHandle   byte = 102
	fxpData     byte = 103
	fxpName     byte = 104
	fxpAttrs    byte = 105
	fxpExtended byte = 200
)

// Status codes.
const (
	statusOK               uint32 = 0
	statusEOF              uint32 = 1
	statusNoSuchFile       uint32 = 2
	statusPermissionDenied uint32 = 3
	statusFailure          uint32 = 4
	statusBadMessage       uint32 = 5
	statusOpUnsupported    uint32 = 8
)

// Open flags (SSH_FXF_*).
const (
	openRead   uint32 = 0x01
	openWrite  uint32 = 0x02
	openAppend uint32 = 0x04
	openCreat  uint32 = 0x08
	openTrunc  uint32 = 0x10
	openExcl   uint32 = 0x20
)

// Attribute flags (SSH_FILEXFER_ATTR_*).
const (
	attrSize        uint32 = 0x00000001
	attrUIDGID      uint32 = 0x00000002
	attrPermissions uint32 = 0x00000004
	attrACModTime   uint32 = 0x00000008
	attrExtended    uint32 = 0x80000000
)

// POSIX file-type bits carried in the permissions attribute.
const (
	modeTypeMask uint32 = 0o170000
	modeDir      uint32 = 0o040000
	modeRegular  uint32 = 0o100000
	modeSymlink  uint32 = 0o120000
)

// protocolVersion is the version this server speaks.
const protocolVersion uint32 = 3

// Limits that keep one session from exhausting the board.
const (
	maxPacket     = 1 << 18 // 256 KiB: OpenSSH's own server limit
	maxReadLength = 1 << 16 // a read returns at most 64 KiB (clients ask for 32 KiB)
	maxHandles    = 64
	dirBatch      = 64 // directory entries per READDIR reply
)

// The extensions advertised in VERSION.
const (
	extPosixRename = "posix-rename@openssh.com"
	extFsync       = "fsync@openssh.com"
)

// attributes are a file's SFTP attributes; flags says which are set.
type attributes struct {
	flags        uint32
	size         uint64
	uid, gid     uint32
	permissions  uint32
	atime, mtime uint32
}

// nameEntry is one entry of a NAME reply.
type nameEntry struct {
	name, longName string
	attrs          attributes
}
