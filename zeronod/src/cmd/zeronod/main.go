// zeronod is the app on the Cardputer Zero: a remote control for Claude Code on a PC or server.
package main

import (
	"context"
	"log"
	"net"
	"os"
	"os/signal"
	"path/filepath"
	"syscall"

	"zeronod/engine"
	"zeronod/link"
	"zeronod/ui"
)

var version = "dev"

// address is the Zero's address in the local network.
func address() string {
	c, err := net.Dial("udp4", "192.0.2.1:9") // sends nothing, only picks the route
	if err != nil {
		return ""
	}
	defer c.Close()
	return c.LocalAddr().(*net.UDPAddr).IP.String()
}

func main() {
	log.SetFlags(log.Ltime)
	log.Println("ZeroNod", version)
	conf, err := os.UserConfigDir()
	if err != nil {
		log.Fatal(err)
	}
	dir := filepath.Join(conf, "zeronod")
	ctx, cancel := signal.NotifyContext(context.Background(), syscall.SIGTERM, syscall.SIGINT)
	defer cancel()

	name, _ := os.Hostname()
	calls := make(chan func(), 256)
	server := &link.Server{Name: name, Dir: dir}
	app := ui.NewApp(server, dir)
	app.Name, app.Address, app.Chime = name, address, ui.Chime
	server.State = func(pc link.PC, up bool) { calls <- func() { app.State(pc, up) } }
	server.Event = func(pc link.PC, ev engine.Event) { calls <- func() { app.Event(pc, ev) } }
	if err := server.Listen(ctx); err != nil {
		log.Println("link:", err)
		app.Problem("PCs can't connect: " + err.Error())
	}
	for _, pc := range server.PCs() {
		app.Known(pc)
	}
	if err := app.Run(ctx, calls); err != nil {
		log.Fatal(err)
	}
}
