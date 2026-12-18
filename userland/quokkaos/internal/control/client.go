package control

import (
	"bufio"
	"net"
	"time"
)

// dialTimeout bounds how long a client waits for init to accept.
const dialTimeout = 2 * time.Second

// Ask sends one request to init's socket and reads the answer.
func Ask(socket string, req Request) (Response, error) {
	conn, err := net.DialTimeout("unix", socket, dialTimeout)
	if err != nil {
		return Response{}, err
	}
	defer func() { _ = conn.Close() }()
	if err := Encode(conn, req); err != nil {
		return Response{}, err
	}
	return DecodeResponse(bufio.NewReader(conn))
}
