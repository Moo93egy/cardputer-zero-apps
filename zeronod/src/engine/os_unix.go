//go:build !windows

package engine

import "os/exec"

func hide(*exec.Cmd) {}
