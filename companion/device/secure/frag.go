package secure

import "errors"

const MaxBLE = 64 << 10

// Split cuts a message into Bluetooth fragments of at most size bytes.
func Split(msg []byte, size int) [][]byte {
	var out [][]byte
	for {
		n := min(size-1, len(msg))
		last := byte(0)
		if n == len(msg) {
			last = 1
		}
		out = append(out, append([]byte{last}, msg[:n]...))
		msg = msg[n:]
		if last == 1 {
			return out
		}
	}
}

// Joiner puts fragments back together.
type Joiner struct{ buf []byte }

func (j *Joiner) Add(f []byte) (msg []byte, err error) {
	if len(f) == 0 || f[0] > 1 || len(j.buf)+len(f)-1 > MaxBLE {
		j.buf = nil
		return nil, errors.New("bad fragment")
	}
	j.buf = append(j.buf, f[1:]...)
	if f[0] == 0 {
		return nil, nil
	}
	msg, j.buf = j.buf, nil
	return msg, nil
}
