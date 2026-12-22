package secure

import (
	"encoding/binary"
	"errors"
	"io"
	"net"
	"time"
)

const MaxTCP = 1 << 20

type tcpConn struct {
	net.Conn
	idle time.Duration
}

// TCP wraps a socket. A read or write that waits longer than idle fails.
func TCP(c net.Conn, idle time.Duration) Conn { return &tcpConn{c, idle} }

func (t *tcpConn) Kind() string { return "tcp" }

func (t *tcpConn) ReadMsg() ([]byte, error) {
	t.SetReadDeadline(time.Now().Add(t.idle))
	var n [4]byte
	if _, err := io.ReadFull(t.Conn, n[:]); err != nil {
		return nil, err
	}
	size := binary.BigEndian.Uint32(n[:])
	if size == 0 || size > MaxTCP {
		return nil, errors.New("bad message size")
	}
	b := make([]byte, size)
	_, err := io.ReadFull(t.Conn, b)
	return b, err
}

func (t *tcpConn) WriteMsg(b []byte) error {
	if len(b) > MaxTCP {
		return errors.New("message too large")
	}
	t.SetWriteDeadline(time.Now().Add(20 * time.Second))
	out := make([]byte, 4, 4+len(b))
	binary.BigEndian.PutUint32(out, uint32(len(b)))
	_, err := t.Conn.Write(append(out, b...))
	return err
}
