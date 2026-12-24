// gomx_transport_test.go
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

package main

import (
	"context"
	"crypto/tls"
	"errors"
	"io"
	"net"
	"net/http"
	"net/http/httptest"
	"sync"
	"sync/atomic"
	"testing"
	"time"

	"maunium.net/go/mautrix"
	"maunium.net/go/mautrix/id"
)

// deadProxy forwards TCP; freeze makes the connections open at that time
// swallow everything, like after a network change: no answer, no error.
type deadProxy struct {
	listener net.Listener
	target   string
	mu       sync.Mutex
	frozen   []*atomic.Bool
	accepted atomic.Int32
}

func newDeadProxy(t *testing.T, target string) *deadProxy {
	listener, err := net.Listen("tcp", "127.0.0.1:0")
	if err != nil {
		t.Fatal(err)
	}

	p := &deadProxy{listener: listener, target: target}
	t.Cleanup(func() { listener.Close() })
	go func() {
		for {
			in, err := listener.Accept()
			if err != nil {
				return
			}

			out, err := net.Dial("tcp", target)
			if err != nil {
				in.Close()
				continue
			}

			p.accepted.Add(1)
			frozen := &atomic.Bool{}
			p.mu.Lock()
			p.frozen = append(p.frozen, frozen)
			p.mu.Unlock()
			t.Cleanup(func() { in.Close(); out.Close() })
			forward := func(dst net.Conn, src net.Conn) {
				buf := make([]byte, 32*1024)
				for {
					n, err := src.Read(buf)
					if n > 0 && !frozen.Load() {
						dst.Write(buf[:n])
					}
					if err != nil {
						return
					}
				}
			}
			go forward(out, in)
			go forward(in, out)
		}
	}()
	return p
}

func (p *deadProxy) freeze() {
	p.mu.Lock()
	defer p.mu.Unlock()
	for _, frozen := range p.frozen {
		frozen.Store(true)
	}
}

func newProxiedClient(t *testing.T, pingAfter time.Duration, handler http.HandlerFunc) (*mautrix.Client, *deadProxy) {
	server := httptest.NewUnstartedServer(handler)
	server.EnableHTTP2 = true
	server.StartTLS()
	t.Cleanup(server.CloseClientConnections)
	proxy := newDeadProxy(t, server.Listener.Addr().String())
	client, err := mautrix.NewClient("https://"+proxy.listener.Addr().String(), "@alice:localhost", "token")
	if err != nil {
		t.Fatal(err)
	}

	client.Client.Transport = newMxTransport(func() *http.Transport {
		transport := newHttpTransport(pingAfter, pingAfter)
		transport.Proxy = nil
		transport.TLSClientConfig = &tls.Config{InsecureSkipVerify: true}
		return transport
	})
	return client, proxy
}

func get(ctx context.Context, client *mautrix.Client, path string) error {
	req, _ := http.NewRequestWithContext(ctx, http.MethodGet, client.HomeserverURL.String()+path, nil)
	resp, err := client.Client.Do(req)
	if err != nil {
		return err
	}

	defer resp.Body.Close()
	if resp.ProtoMajor != 2 {
		return errors.New("not HTTP/2")
	}
	_, err = io.Copy(io.Discard, resp.Body)
	return err
}

func syncAndOther(w http.ResponseWriter, r *http.Request) {
	if r.URL.Path == "/sync" {
		<-r.Context().Done()
	}
}

// #79: a sync hanging on a dead connection must not keep the other requests
// on it after a reconnect.
func TestResetLeavesDeadConnection(t *testing.T) {
	client, proxy := newProxiedClient(t, time.Hour, syncAndOther) // no pings
	ctx, cancel := context.WithTimeout(context.Background(), 20*time.Second)
	defer cancel()
	if err := get(ctx, client, "/other"); err != nil {
		t.Fatal(err)
	}

	go get(ctx, client, "/sync")
	time.Sleep(200 * time.Millisecond)
	proxy.freeze()

	hung, cancelHung := context.WithTimeout(ctx, 500*time.Millisecond)
	defer cancelHung()
	if err := get(hung, client, "/other"); err == nil {
		t.Fatal("the frozen connection answered")
	}

	resetConnections(client)
	soon, cancelSoon := context.WithTimeout(ctx, 5*time.Second)
	defer cancelSoon()
	if err := get(soon, client, "/other"); err != nil {
		t.Fatalf("after the reset: %v", err)
	}
	if n := proxy.accepted.Load(); n != 2 {
		t.Errorf("%d connections, want 2", n)
	}
}

// Without a reconnect: the ping finds the dead connection, and a message
// under way is sent on a new one.
func TestSendSurvivesDeadConnection(t *testing.T) {
	client, proxy := newProxiedClient(t, 300*time.Millisecond, func(w http.ResponseWriter, r *http.Request) {
		w.Header().Set("Content-Type", "application/json")
		w.Write([]byte(`{}`))
	})
	ctx, cancel := context.WithTimeout(context.Background(), 20*time.Second)
	defer cancel()
	if err := get(ctx, client, "/other"); err != nil {
		t.Fatal(err)
	}

	proxy.freeze()
	attempts := 0
	err := retrySend(ctx, client, time.Millisecond, func(ctx context.Context) error {
		attempts++
		_, err := client.MakeRequest(ctx, http.MethodPut, client.BuildClientURL("v3", "send"), map[string]string{}, nil)
		return err
	})
	if err != nil {
		t.Fatalf("not sent: %v", err)
	}
	if attempts > 2 {
		t.Errorf("%d attempts", attempts)
	}
}

func TestRetrySendGivesUp(t *testing.T) {
	cases := []struct {
		name string
		err  error
		want int
	}{
		{"network", mautrix.HTTPError{}, sendAttempts},
		{"refused", mautrix.HTTPError{Response: &http.Response{StatusCode: http.StatusForbidden}}, 1},
		{"other", errors.New("other"), 1},
	}

	for _, c := range cases {
		attempts := 0
		err := retrySend(context.Background(), nil, time.Millisecond, func(ctx context.Context) error {
			attempts++
			return c.err
		})
		if err == nil || attempts != c.want {
			t.Errorf("%s: %d attempts (%v), want %d", c.name, attempts, err, c.want)
		}
	}
}

func TestIdentityChanged(t *testing.T) {
	key := func(first, now id.Ed25519) id.CrossSigningKey { return id.CrossSigningKey{First: first, Key: now} }
	cases := []struct {
		name     string
		known    id.Ed25519
		key      id.CrossSigningKey
		useFirst bool
		want     bool
	}{
		{"same", "a", key("a", "a"), true, false},
		{"changed", "a", key("a", "b"), true, true},
		{"already told", "b", key("a", "b"), true, false},
		{"new contact", "", key("a", "a"), true, false},
		{"changed before it was noted", "", key("a", "b"), true, true},
		{"changed before the update", "", key("a", "b"), false, false},
	}

	for _, c := range cases {
		if got := identityChanged(c.known, c.key, c.useFirst); got != c.want {
			t.Errorf("%s: %v", c.name, got)
		}
	}
}
