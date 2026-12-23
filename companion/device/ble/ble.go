// Package ble offers ZeroLink over Bluetooth LE with BlueZ (see PROTOCOL.md).
package ble

import (
	"encoding/hex"
	"errors"
	"log"
	"strings"
	"sync"
	"time"

	"github.com/godbus/dbus/v5"
	"github.com/godbus/dbus/v5/introspect"

	"zerolink/secure"
)

const (
	ServiceUUID = "7a65726f-6c69-4e6b-8001-00805f9b34fb"
	rxUUID      = "7a65726f-6c69-4e6b-8002-00805f9b34fb"
	txUUID      = "7a65726f-6c69-4e6b-8003-00805f9b34fb"

	bluez   = "org.bluez"
	root    = dbus.ObjectPath("/zerolink")
	svcPath = root + "/service0"
	rxPath  = svcPath + "/rx"
	txPath  = svcPath + "/tx"
	advPath = root + "/adv0"
	svcIf   = "org.bluez.GattService1"
	chrIf   = "org.bluez.GattCharacteristic1"
	advIf   = "org.bluez.LEAdvertisement1"
	propIf  = "org.freedesktop.DBus.Properties"
	omIf    = "org.freedesktop.DBus.ObjectManager"
)

type props = map[string]dbus.Variant // an alias: godbus does not store into named map types

func v(x any) dbus.Variant { return dbus.MakeVariant(x) }

type Server struct {
	bus    *dbus.Conn
	name   string
	handle func(secure.Conn)

	mu      sync.Mutex
	cur     *conn
	ready   bool
	lastErr string
	power   chan struct{}

	lookupErr string          // only used by loop
	switched  dbus.ObjectPath // the adapter that was off before PowerOn
}

// Start registers with BlueZ and keeps trying, so Bluetooth may be switched on later.
func Start(id string, handle func(secure.Conn)) (*Server, error) {
	tail, err := hex.DecodeString(id[len(id)-8:])
	if err != nil {
		return nil, err
	}
	name := "ZeroLink-" + strings.ToUpper(id[len(id)-4:])
	bus, err := dbus.ConnectSystemBus()
	if err != nil {
		return nil, err
	}
	s := &Server{bus: bus, name: name, handle: handle, power: make(chan struct{}, 1), lastErr: "Bluetooth is starting"}
	objects := map[dbus.ObjectPath]map[string]props{
		svcPath: {svcIf: {"UUID": v(ServiceUUID), "Primary": v(true)}},
		rxPath:  {chrIf: {"UUID": v(rxUUID), "Service": v(svcPath), "Flags": v([]string{"write"})}},
		txPath:  {chrIf: {"UUID": v(txUUID), "Service": v(svcPath), "Flags": v([]string{"notify"})}},
		advPath: {advIf: {"Type": v("peripheral"), "ServiceUUIDs": v([]string{ServiceUUID}), "LocalName": v(name),
			// The name only fits into the scan response, which phones may miss; this is in every packet.
			"ManufacturerData": v(map[uint16]dbus.Variant{0xffff: v(tail)})}},
	}
	managed := map[dbus.ObjectPath]map[string]props{}
	for p, o := range objects {
		bus.Export(properties(o), p, propIf)
		bus.Export(introspect.Introspectable(introspect.IntrospectDeclarationString+"<node></node>"), p, "org.freedesktop.DBus.Introspectable")
		if p != advPath {
			managed[p] = o
		}
	}
	bus.Export(manager(managed), root, omIf)
	bus.Export(&rx{s}, rxPath, chrIf)
	bus.Export(&tx{s}, txPath, chrIf)
	bus.Export(&adv{}, advPath, advIf)
	bus.AddMatchSignal(dbus.WithMatchInterface(propIf), dbus.WithMatchMember("PropertiesChanged"), dbus.WithMatchPathNamespace("/org/bluez"))
	bus.AddMatchSignal(dbus.WithMatchInterface("org.freedesktop.DBus"), dbus.WithMatchMember("NameOwnerChanged"), dbus.WithMatchArg(0, bluez))
	sig := make(chan *dbus.Signal, 64)
	bus.Signal(sig)
	go s.loop(sig)
	return s, nil
}

// PowerOn switches the Bluetooth adapter on. Called when the pairing screen opens.
func (s *Server) PowerOn() {
	select {
	case s.power <- struct{}{}:
	default:
	}
}

// Stop ends the connection and the advertising. It switches Bluetooth off only if it was off before,
// and nothing else, such as a keyboard, is using it.
func (s *Server) Stop() {
	s.mu.Lock()
	c, a := s.cur, s.switched
	s.mu.Unlock()
	var ours dbus.ObjectPath
	if c != nil {
		ours = c.dev
		c.Close()
	}
	if a != "" {
		var objs map[dbus.ObjectPath]map[string]props
		if s.bus.Object(bluez, "/").Call(omIf+".GetManagedObjects", 0).Store(&objs) == nil {
			free := true
			for p, o := range objs {
				if d, ok := o["org.bluez.Device1"]; ok && p != ours && d["Connected"].Value() == true {
					free = false
				}
			}
			if free {
				s.bus.Object(bluez, a).SetProperty("org.bluez.Adapter1.Powered", v(false))
			}
		}
	}
	s.bus.Close()
}

// State says whether phones can find the device, and why not.
func (s *Server) State() (bool, string) {
	s.mu.Lock()
	defer s.mu.Unlock()
	return s.ready, s.lastErr
}

func (s *Server) setState(ok bool, msg string) {
	s.mu.Lock()
	defer s.mu.Unlock()
	if s.ready != ok || s.lastErr != msg {
		log.Printf("bluetooth: ready=%v %s", ok, msg)
	}
	s.ready, s.lastErr = ok, msg
}

func (s *Server) adapter() (dbus.ObjectPath, bool) {
	var objs map[dbus.ObjectPath]map[string]props
	if err := s.bus.Object(bluez, "/").Call(omIf+".GetManagedObjects", 0).Store(&objs); err != nil {
		if err.Error() != s.lookupErr {
			s.lookupErr = err.Error()
			log.Printf("bluetooth: %v", err)
		}
		return "", false
	}
	var best dbus.ObjectPath
	for p, o := range objs {
		if _, ok := o["org.bluez.GattManager1"]; ok && (best == "" || p < best) {
			best = p
		}
	}
	return best, best != ""
}

func (s *Server) loop(sig chan *dbus.Signal) {
	tick := time.NewTicker(10 * time.Second)
	defer tick.Stop()
	registered := false
	try := func(powerOn bool) {
		a, ok := s.adapter()
		if !ok {
			registered = false
			s.setState(false, "No Bluetooth adapter")
			return
		}
		o := s.bus.Object(bluez, a)
		if powerOn {
			p, _ := o.GetProperty("org.bluez.Adapter1.Powered")
			if err := o.SetProperty("org.bluez.Adapter1.Powered", v(true)); err != nil {
				log.Printf("bluetooth: power on: %v", err)
			} else if p.Value() == false {
				s.mu.Lock()
				s.switched = a
				s.mu.Unlock()
			}
		}
		if p, err := o.GetProperty("org.bluez.Adapter1.Powered"); err != nil || p.Value() != true {
			registered = false
			s.setState(false, "Bluetooth is off")
			return
		}
		if registered {
			return
		}
		none := map[string]dbus.Variant{}
		err := o.Call("org.bluez.GattManager1.RegisterApplication", 0, root, none).Err
		if err != nil && !strings.Contains(err.Error(), "Already") {
			s.setState(false, "GATT: "+err.Error())
			return
		}
		err = o.Call("org.bluez.LEAdvertisingManager1.RegisterAdvertisement", 0, advPath, none).Err
		if err != nil && !strings.Contains(err.Error(), "Already") {
			s.setState(false, "advertising: "+err.Error())
			return
		}
		registered = true
		s.setState(true, "")
	}
	try(false)
	for {
		select {
		case <-s.power:
			try(true)
		case <-tick.C:
			try(false)
		case m, ok := <-sig:
			if !ok {
				s.setState(false, "the system bus closed")
				return
			}
			switch {
			case m.Name == "org.freedesktop.DBus.NameOwnerChanged":
				registered = false
				s.drop("")
			case len(m.Body) >= 2 && m.Body[0] == "org.bluez.Device1":
				ch, _ := m.Body[1].(map[string]dbus.Variant)
				if c, ok := ch["Connected"]; ok && c.Value() == false {
					s.drop(m.Path)
				}
			case len(m.Body) >= 2 && m.Body[0] == "org.bluez.Adapter1":
				ch, _ := m.Body[1].(map[string]dbus.Variant)
				if _, ok := ch["Powered"]; ok {
					registered = false
					try(false)
				}
			}
		}
	}
}

// drop ends the connection of dev, or any if dev is empty.
func (s *Server) drop(dev dbus.ObjectPath) {
	s.mu.Lock()
	c := s.cur
	s.mu.Unlock()
	if c != nil && (dev == "" || c.dev == dev) {
		c.Close()
	}
}

// ---- one phone ----

type conn struct {
	s    *Server
	dev  dbus.ObjectPath
	in   chan []byte
	done chan struct{}
	once sync.Once
	join secure.Joiner
	mtu  int
	used time.Time
}

func (c *conn) Kind() string { return "ble" }

func (c *conn) ReadMsg() ([]byte, error) {
	select {
	case m := <-c.in:
		return m, nil
	case <-c.done:
		return nil, errors.New("disconnected")
	}
}

func (c *conn) WriteMsg(b []byte) error {
	if len(b) > secure.MaxBLE {
		return errors.New("message too large for Bluetooth")
	}
	c.s.mu.Lock()
	size := min(c.mtu-3, 509)
	c.s.mu.Unlock()
	for _, f := range secure.Split(b, size) {
		select {
		case <-c.done:
			return errors.New("disconnected")
		default:
		}
		if err := c.s.bus.Emit(txPath, propIf+".PropertiesChanged", chrIf, map[string]dbus.Variant{"Value": v(f)}, []string{}); err != nil {
			return err
		}
	}
	return nil
}

func (c *conn) Close() error {
	c.once.Do(func() {
		close(c.done)
		c.s.mu.Lock()
		if c.s.cur == c {
			c.s.cur = nil
		}
		c.s.mu.Unlock()
	})
	return nil
}

// ---- objects BlueZ calls ----

type rx struct{ s *Server }

func fail(name, msg string) *dbus.Error { return dbus.NewError("org.bluez.Error."+name, []any{msg}) }

func (r *rx) ReadValue(map[string]dbus.Variant) ([]byte, *dbus.Error) {
	return nil, fail("NotPermitted", "write only")
}

func (r *rx) WriteValue(value []byte, opt map[string]dbus.Variant) *dbus.Error {
	s := r.s
	dev, _ := opt["device"].Value().(dbus.ObjectPath)
	mtu := 23
	if m, ok := opt["mtu"].Value().(uint16); ok && m >= 23 {
		mtu = int(m)
	}
	s.mu.Lock()
	c := s.cur
	if c != nil && c.dev != dev {
		if time.Since(c.used) < 30*time.Second {
			s.mu.Unlock()
			return fail("InProgress", "another phone is connected")
		}
		s.mu.Unlock()
		c.Close()
		s.mu.Lock()
		c = s.cur
	}
	if c == nil {
		c = &conn{s: s, dev: dev, in: make(chan []byte, 16), done: make(chan struct{})}
		s.cur = c
		go func() {
			defer c.Close()
			s.handle(c)
		}()
	}
	c.mtu, c.used = mtu, time.Now()
	msg, err := c.join.Add(value)
	s.mu.Unlock()
	if err != nil {
		c.Close()
		return fail("Failed", err.Error())
	}
	if msg != nil {
		select {
		case c.in <- msg:
		case <-c.done:
			return fail("Failed", "disconnected")
		case <-time.After(5 * time.Second):
			c.Close()
			return fail("Failed", "busy")
		}
	}
	return nil
}

type tx struct{ s *Server }

func (t *tx) StartNotify() *dbus.Error { return nil }
func (t *tx) StopNotify() *dbus.Error {
	t.s.drop("")
	return nil
}

type adv struct{}

func (*adv) Release() *dbus.Error { return nil }

type properties map[string]props

func (p properties) Get(iface, name string) (dbus.Variant, *dbus.Error) {
	if x, ok := p[iface][name]; ok {
		return x, nil
	}
	return dbus.Variant{}, dbus.NewError("org.freedesktop.DBus.Error.InvalidArgs", []any{"no such property"})
}

func (p properties) GetAll(iface string) (map[string]dbus.Variant, *dbus.Error) { return p[iface], nil }

func (p properties) Set(string, string, dbus.Variant) *dbus.Error {
	return dbus.NewError("org.freedesktop.DBus.Error.PropertyReadOnly", nil)
}

type manager map[dbus.ObjectPath]map[string]props

func (m manager) GetManagedObjects() (map[dbus.ObjectPath]map[string]props, *dbus.Error) {
	return m, nil
}
