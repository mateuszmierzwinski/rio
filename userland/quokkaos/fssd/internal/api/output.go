package api

import (
	"errors"
	"log/slog"
	"net/http"

	"github.com/gin-gonic/gin"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/accounts"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/drives"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/files"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/fsys"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/protocols"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/sharecfg"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/supervisor"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/uploads"
)

// statusTable maps every error the panel may show to its status. An error
// in this table is a fixed sentence written for the user and is shown as
// it is; anything else is answered "internal error" and only its class is
// logged, so no path or system message reaches a response.
var statusTable = []errorStatus{
	{ErrUnauthenticated, http.StatusUnauthorized}, {ErrSignIn, http.StatusUnauthorized},
	{ErrForbidden, http.StatusForbidden}, {ErrCSRF, http.StatusForbidden},
	{ErrBadJSON, http.StatusBadRequest}, {ErrBadRange, http.StatusBadRequest},
	{ErrNotFound, http.StatusNotFound}, {ErrTooLarge, http.StatusRequestEntityTooLarge},
	{auth.ErrLocked, http.StatusTooManyRequests},
	{accounts.ErrSetupDone, http.StatusConflict}, {accounts.ErrInvalidName, http.StatusBadRequest},
	{accounts.ErrWeakPassword, http.StatusBadRequest}, {accounts.ErrExists, http.StatusConflict},
	{accounts.ErrNotFound, http.StatusNotFound}, {accounts.ErrWrongPassword, http.StatusForbidden},
	{accounts.ErrLastAdmin, http.StatusConflict},
	{sharecfg.ErrInvalidName, http.StatusBadRequest}, {sharecfg.ErrInvalidPath, http.StatusBadRequest},
	{sharecfg.ErrNoDrive, http.StatusBadRequest}, {sharecfg.ErrDriveNotMounted, http.StatusConflict},
	{sharecfg.ErrNoDirectory, http.StatusBadRequest}, {sharecfg.ErrUnknownProtocol, http.StatusBadRequest},
	{sharecfg.ErrUnknownUser, http.StatusBadRequest}, {sharecfg.ErrInvalidAccess, http.StatusBadRequest},
	{sharecfg.ErrExists, http.StatusConflict}, {sharecfg.ErrNotFound, http.StatusNotFound},
	{sharecfg.ErrBootNeedsTFTP, http.StatusBadRequest}, {sharecfg.ErrOverlap, http.StatusConflict},
	{protocols.ErrUnknownProtocol, http.StatusNotFound}, {protocols.ErrInvalidPort, http.StatusBadRequest},
	{protocols.ErrPortTaken, http.StatusConflict}, {protocols.ErrInvalidPassive, http.StatusBadRequest},
	{protocols.ErrInvalidHost, http.StatusBadRequest}, {protocols.ErrInvalidRegion, http.StatusBadRequest},
	{drives.ErrNotFound, http.StatusNotFound}, {drives.ErrMounted, http.StatusConflict},
	{drives.ErrNotMounted, http.StatusConflict}, {drives.ErrSystemDrive, http.StatusConflict},
	{drives.ErrUnsupported, http.StatusBadRequest}, {drives.ErrBusy, http.StatusConflict},
	{drives.ErrPermission, http.StatusForbidden}, {drives.ErrHostMode, http.StatusNotImplemented},
	{drives.ErrMountFailed, http.StatusInternalServerError}, {drives.ErrUnmount, http.StatusInternalServerError},
	{drives.ErrList, http.StatusInternalServerError},
	{shares.ErrNoShare, http.StatusNotFound},
	{fsys.ErrNotFound, http.StatusNotFound}, {fsys.ErrExists, http.StatusConflict},
	{fsys.ErrReadOnly, http.StatusForbidden}, {fsys.ErrInvalidName, http.StatusBadRequest},
	{fsys.ErrIsDir, http.StatusConflict}, {fsys.ErrNotDir, http.StatusConflict},
	{fsys.ErrNotEmpty, http.StatusConflict}, {fsys.ErrNoSpace, http.StatusInsufficientStorage},
	{fsys.ErrBadOffset, http.StatusRequestedRangeNotSatisfiable},
	{files.ErrTooLarge, http.StatusInsufficientStorage},
	{uploads.ErrNotFound, http.StatusNotFound}, {uploads.ErrBadSize, http.StatusBadRequest},
	{uploads.ErrNoSpace, http.StatusInsufficientStorage}, {uploads.ErrTooMany, http.StatusTooManyRequests},
	{uploads.ErrBadRange, http.StatusRequestedRangeNotSatisfiable}, {uploads.ErrShortChunk, http.StatusBadRequest},
	{uploads.ErrIncomplete, http.StatusConflict}, {uploads.ErrBadPath, http.StatusBadRequest},
}

// classify is an error's status and the sentence shown for it.
func classify(err error) (int, string) {
	for _, e := range statusTable {
		if errors.Is(err, e.err) {
			return e.status, e.err.Error()
		}
	}
	return http.StatusInternalServerError, ErrInternal.Error()
}

// writeJSON answers v with status.
func writeJSON(c *gin.Context, status int, v any) {
	c.JSON(status, v)
}

// writeOK answers {"ok": true}.
func writeOK(c *gin.Context) {
	writeJSON(c, http.StatusOK, okResponse{OK: true})
}

// writeError answers err as JSON and stops the handler chain. An
// unexpected error is logged by its type only.
func writeError(c *gin.Context, log *slog.Logger, err error) {
	status, text := classify(err)
	if status == http.StatusInternalServerError {
		log.Warn("request failed", "method", c.Request.Method, "route", c.FullPath(), "class", errorClass(err))
	}
	c.AbortWithStatusJSON(status, errorResponse{Error: text})
}

// errorClass names an error for a log line without its text (which may
// carry a path): the sentinel's own sentence when it is one of ours.
func errorClass(err error) string {
	if _, text := classify(err); text != ErrInternal.Error() {
		return text
	}
	return "unclassified"
}

// ── Conversions to response models ───────────────────────────────────────

func toSession(p auth.Principal) sessionResponse {
	return sessionResponse{User: p.User, Admin: p.Admin}
}

func toS3(c accounts.S3Credentials) s3CredentialsResponse {
	return s3CredentialsResponse{AccessKey: c.AccessKey, Secret: c.Secret}
}

func toUser(u accounts.UserInfo) userResponse {
	return userResponse{Name: u.Name, Admin: u.Admin, S3AccessKey: u.S3AccessKey, Created: u.Created}
}

func toUsers(list []accounts.UserInfo) usersResponse {
	out := usersResponse{Users: make([]userResponse, 0, len(list))}
	for _, u := range list {
		out.Users = append(out.Users, toUser(u))
	}
	return out
}

func toDrive(d drives.Drive) driveResponse {
	return driveResponse{
		ID: d.ID, Name: d.Name, FSType: d.FSType, Label: d.Label, Bytes: d.Bytes, MountPoint: d.MountPoint,
		Mounted: d.Mounted, ReadOnly: d.ReadOnly, Root: d.Root, Automount: d.Automount, AutoReadOnly: d.AutoReadOnly,
	}
}

func toDrives(list []drives.Drive) []driveResponse {
	out := make([]driveResponse, 0, len(list))
	for _, d := range list {
		out = append(out, toDrive(d))
	}
	return out
}

func toShareBody(s config.Share) shareBody {
	out := shareBody{Name: s.Name, Drive: s.Drive, Path: s.Path, Protocols: []string{}, Grants: map[string]string{}}
	for _, p := range s.Protocols {
		out.Protocols = append(out.Protocols, string(p))
	}
	for user, a := range s.Grants {
		out.Grants[user] = string(a)
	}
	return out
}

func toShares(list []config.Share, boot string) sharesResponse {
	out := sharesResponse{Shares: make([]shareBody, 0, len(list)), BootShare: boot}
	for _, s := range list {
		out.Shares = append(out.Shares, toShareBody(s))
	}
	return out
}

func toProtocols(settings map[shares.Protocol]config.ProtocolConfig, status map[shares.Protocol]supervisor.Status) []protocolResponse {
	out := make([]protocolResponse, 0, len(config.Supervised))
	for _, p := range config.Supervised {
		c, st := settings[p], status[p]
		out = append(out, protocolResponse{
			protocolSettings: protocolSettings{Enabled: c.Enabled, Port: c.Port, PassiveMin: c.PassiveMin,
				PassiveMax: c.PassiveMax, PublicHost: c.PublicHost, Region: c.Region},
			Protocol: string(p), State: string(stateOr(st.State)), Error: st.Error,
		})
	}
	return out
}

// stateOr is a state, "stopped" when none was reported.
func stateOr(s supervisor.State) supervisor.State {
	if s == "" {
		return supervisor.StateStopped
	}
	return s
}

func toFileShares(views []shares.View) []fileShare {
	out := make([]fileShare, 0, len(views))
	for _, v := range views {
		out = append(out, fileShare{Name: v.Name, Perm: permName(v.Perm)})
	}
	return out
}

func toListing(l files.Listing) listingResponse {
	out := listingResponse{Share: l.Share, Path: l.Path, Perm: permName(l.Perm), Entries: make([]entryResponse, 0, len(l.Entries))}
	for _, e := range l.Entries {
		out.Entries = append(out.Entries, entryResponse{Name: e.Name, Size: e.Size, ModTime: e.ModTime, Dir: e.Dir})
	}
	return out
}

func toUpload(s uploads.Status) uploadResponse {
	out := uploadResponse{ID: s.ID, Share: s.Share, Path: s.Path, Size: s.Size, ChunkSize: s.ChunkSize,
		Received: s.Received, Ranges: make([]rangeResponse, 0, len(s.Ranges)), Complete: s.Complete, Expires: s.Expires}
	for _, r := range s.Ranges {
		out.Ranges = append(out.Ranges, rangeResponse{Start: r.Start, End: r.End})
	}
	return out
}
