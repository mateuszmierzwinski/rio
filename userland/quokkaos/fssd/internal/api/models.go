package api

import (
	"io/fs"
	"log/slog"
	"time"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/accounts"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/drives"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/files"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/protocols"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/sessions"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/sharecfg"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/uploads"
)

// Deps is everything the panel is built from: the core services, through
// their interfaces, and the embedded web assets.
type Deps struct {
	Accounts  accounts.Service
	Auth      auth.Authenticator
	Sessions  sessions.Store
	Shares    sharecfg.Service
	Protocols protocols.Service
	Status    StatusSource
	Drives    drives.Service
	Files     files.Service
	Uploads   uploads.Service
	// Web holds app.html, login.html and static/.
	Web fs.FS
	Log *slog.Logger
	// ChunkSize is the uploads' chunk size (a chunk body may be no larger).
	ChunkSize int64
}

// ── Generic ──────────────────────────────────────────────────────────────

type errorResponse struct {
	Error string `json:"error"`
}

type okResponse struct {
	OK bool `json:"ok"`
}

// ── Setup and sessions ───────────────────────────────────────────────────

type setupStatusResponse struct {
	Needed bool `json:"needed"`
}

type credentialsRequest struct {
	Name     string `json:"name"`
	Password string `json:"password"`
}

type sessionResponse struct {
	User  string `json:"user"`
	Admin bool   `json:"admin"`
}

type s3CredentialsResponse struct {
	AccessKey string `json:"access_key"`
	// Secret is shown once: in the answer to the request that made it.
	Secret string `json:"secret"`
}

type setupResponse struct {
	sessionResponse
	S3 s3CredentialsResponse `json:"s3"`
}

type passwordChangeRequest struct {
	Current string `json:"current"`
	New     string `json:"new"`
}

// ── Users ────────────────────────────────────────────────────────────────

type passwordResetRequest struct {
	Password string `json:"password"`
}

type userCreateRequest struct {
	credentialsRequest
	Admin bool `json:"admin"`
}

type userUpdateRequest struct {
	Admin bool `json:"admin"`
}

type userResponse struct {
	Name        string    `json:"name"`
	Admin       bool      `json:"admin"`
	S3AccessKey string    `json:"s3_access_key"`
	Created     time.Time `json:"created"`
}

type usersResponse struct {
	Users []userResponse `json:"users"`
}

type userCreatedResponse struct {
	User userResponse          `json:"user"`
	S3   s3CredentialsResponse `json:"s3"`
}

// ── Drives ───────────────────────────────────────────────────────────────

type driveResponse struct {
	ID           string `json:"id"`
	Name         string `json:"name"`
	FSType       string `json:"fstype"`
	Label        string `json:"label"`
	Bytes        int64  `json:"bytes"`
	MountPoint   string `json:"mount_point"`
	Mounted      bool   `json:"mounted"`
	ReadOnly     bool   `json:"read_only"`
	Root         bool   `json:"root"`
	Automount    bool   `json:"automount"`
	AutoReadOnly bool   `json:"auto_read_only"`
}

type drivesResponse struct {
	Drives []driveResponse `json:"drives"`
}

type mountRequest struct {
	ReadOnly bool `json:"read_only"`
}

type automountRequest struct {
	Automount bool `json:"automount"`
	ReadOnly  bool `json:"read_only"`
}

type dirsResponse struct {
	Dirs []string `json:"dirs"`
}

// ── Shares ───────────────────────────────────────────────────────────────

type shareBody struct {
	Name      string            `json:"name"`
	Drive     string            `json:"drive"`
	Path      string            `json:"path"`
	Protocols []string          `json:"protocols"`
	Grants    map[string]string `json:"grants"`
}

type sharesResponse struct {
	Shares    []shareBody `json:"shares"`
	BootShare string      `json:"boot_share"`
}

type bootRequest struct {
	Share string `json:"share"`
}

// ── Protocols ────────────────────────────────────────────────────────────

type protocolSettings struct {
	Enabled    bool   `json:"enabled"`
	Port       int    `json:"port"`
	PassiveMin int    `json:"passive_min"`
	PassiveMax int    `json:"passive_max"`
	PublicHost string `json:"public_host"`
	Region     string `json:"region"`
}

type protocolResponse struct {
	protocolSettings
	Protocol string `json:"protocol"`
	State    string `json:"state"`
	Error    string `json:"error"`
}

type protocolsResponse struct {
	Protocols []protocolResponse `json:"protocols"`
}

// ── Dashboard ────────────────────────────────────────────────────────────

type dashboardResponse struct {
	sessionResponse
	Drives     []driveResponse    `json:"drives"`
	Protocols  []protocolResponse `json:"protocols"`
	ShareCount int                `json:"share_count"`
	MyShares   []fileShare        `json:"my_shares"`
}

// ── Files ────────────────────────────────────────────────────────────────

type fileShare struct {
	Name string `json:"name"`
	Perm string `json:"perm"`
}

type fileSharesResponse struct {
	Shares []fileShare `json:"shares"`
}

type entryResponse struct {
	Name    string    `json:"name"`
	Size    int64     `json:"size"`
	ModTime time.Time `json:"mod_time"`
	Dir     bool      `json:"dir"`
}

type listingResponse struct {
	Share   string          `json:"share"`
	Path    string          `json:"path"`
	Perm    string          `json:"perm"`
	Entries []entryResponse `json:"entries"`
}

type pathRequest struct {
	Path string `json:"path"`
}

type renameRequest struct {
	From string `json:"from"`
	To   string `json:"to"`
}

type putResponse struct {
	Written int64 `json:"written"`
}

// ── Uploads ──────────────────────────────────────────────────────────────

type uploadBeginRequest struct {
	Share string `json:"share"`
	Path  string `json:"path"`
	Size  int64  `json:"size"`
}

type rangeResponse struct {
	Start int64 `json:"start"`
	End   int64 `json:"end"`
}

type uploadResponse struct {
	ID        string          `json:"id"`
	Share     string          `json:"share"`
	Path      string          `json:"path"`
	Size      int64           `json:"size"`
	ChunkSize int64           `json:"chunk_size"`
	Received  int64           `json:"received"`
	Ranges    []rangeResponse `json:"ranges"`
	Complete  bool            `json:"complete"`
	Expires   time.Time       `json:"expires"`
}

// contentRange is a parsed "bytes a-b/size" header.
type contentRange struct {
	Start, End, Total int64
}

// errorStatus pairs an error with the HTTP status it answers.
type errorStatus struct {
	err    error
	status int
}
