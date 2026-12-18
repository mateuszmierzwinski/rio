package main

import (
	"context"
	"log/slog"
	"net"
	"strconv"

	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/auth"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/config"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/shares"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/core/supervisor"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/proto/ftp"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/proto/s3"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/proto/tftp"
	"mattmierzwinski.com/rio/userland/quokkaos/fssd/internal/proto/webdav"
)

// streamServer is what the TCP protocols' servers have in common.
type streamServer interface {
	Serve(ctx context.Context, ln net.Listener) error
}

// streamRunner is a bound TCP server.
type streamRunner struct {
	srv streamServer
	ln  net.Listener
}

func (r streamRunner) Serve(ctx context.Context) error { return r.srv.Serve(ctx, r.ln) }

// packetRunner is the bound TFTP server.
type packetRunner struct {
	srv tftp.Server
	pc  net.PacketConn
}

func (r packetRunner) Serve(ctx context.Context) error { return r.srv.Serve(ctx, r.pc) }

// common is what every launcher needs: the contracts and the address to
// bind ("" for every interface).
type common struct {
	dir  shares.Directory
	auth auth.Authenticator
	log  *slog.Logger
	ip   string
}

// listenTCP binds the TCP port of cfg.
func (c common) listenTCP(cfg config.ProtocolConfig, srv streamServer) (supervisor.Runner, error) {
	ln, err := net.Listen("tcp", net.JoinHostPort(c.ip, strconv.Itoa(cfg.Port)))
	if err != nil {
		return nil, err
	}
	return streamRunner{srv: srv, ln: ln}, nil
}

// ftpLauncher starts the FTP server.
type ftpLauncher struct{ common }

func (l ftpLauncher) Open(cfg config.ProtocolConfig) (supervisor.Runner, error) {
	srv := ftp.New(ftp.Config{PassiveMin: cfg.PassiveMin, PassiveMax: cfg.PassiveMax, PublicHost: cfg.PublicHost},
		ftp.Deps{Directory: l.dir, Auth: l.auth, Log: l.log.With("protocol", "ftp")})
	return l.listenTCP(cfg, srv)
}

// webdavLauncher starts the WebDAV server.
type webdavLauncher struct{ common }

func (l webdavLauncher) Open(cfg config.ProtocolConfig) (supervisor.Runner, error) {
	srv := webdav.New(webdav.Config{}, webdav.Deps{Directory: l.dir, Auth: l.auth, Log: l.log.With("protocol", "webdav")})
	return l.listenTCP(cfg, srv)
}

// s3Launcher starts the S3 server.
type s3Launcher struct{ common }

func (l s3Launcher) Open(cfg config.ProtocolConfig) (supervisor.Runner, error) {
	srv := s3.New(s3.Config{Region: cfg.Region}, s3.Deps{Directory: l.dir, Auth: l.auth, Log: l.log.With("protocol", "s3")})
	return l.listenTCP(cfg, srv)
}

// tftpLauncher starts the TFTP server on UDP. With -listen set it binds
// that address, so its replies leave from the address the client asked.
type tftpLauncher struct{ common }

func (l tftpLauncher) Open(cfg config.ProtocolConfig) (supervisor.Runner, error) {
	pc, err := net.ListenPacket("udp", net.JoinHostPort(l.ip, strconv.Itoa(cfg.Port)))
	if err != nil {
		return nil, err
	}
	srv := tftp.New(tftp.Config{}, tftp.Deps{Directory: l.dir, Auth: l.auth, Log: l.log.With("protocol", "tftp")})
	return packetRunner{srv: srv, pc: pc}, nil
}

// plugins plugs the four protocols into the supervisor.
type plugins struct{ ip string }

func (p plugins) Launchers(dir shares.Directory, a auth.Authenticator, log *slog.Logger) map[shares.Protocol]supervisor.Launcher {
	c := common{dir: dir, auth: a, log: log, ip: p.ip}
	return map[shares.Protocol]supervisor.Launcher{
		shares.FTP: ftpLauncher{c}, shares.WebDAV: webdavLauncher{c}, shares.S3: s3Launcher{c}, shares.TFTP: tftpLauncher{c},
	}
}
