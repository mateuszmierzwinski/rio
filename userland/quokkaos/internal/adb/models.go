package adb

// The protocol's commands, as they travel.
const (
	cmdCNXN uint32 = 0x4e584e43
	cmdAUTH uint32 = 0x48545541
	cmdOPEN uint32 = 0x4e45504f
	cmdOKAY uint32 = 0x59414b4f
	cmdCLSE uint32 = 0x45534c43
	cmdWRTE uint32 = 0x45545257
)

// What an AUTH message carries.
const (
	authToken     = 1
	authSignature = 2
	authPublicKey = 3
)

const (
	headerBytes  = 24
	version      = 0x01000001
	maxData      = 4096      // the payload this side takes
	maxOutput    = 64 << 20  // a command's output
	maxMessages  = 1_000_000 // of one command
	tokenBytes   = 20
	localStream  = 1
	waitsForATap = 4 // waits of the kernel's thirty seconds for the person to allow the key
	hostBanner   = "host::features=shell_v2,cmd"
	keyWords     = KeyBits / 32
)

// message is one protocol message.
type message struct {
	Command    uint32
	Arg0, Arg1 uint32
	Data       []byte
}

// KeyBits is the size of the RSA key a device takes.
const KeyBits = 2048
