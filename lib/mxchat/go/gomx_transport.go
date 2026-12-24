// gomx_transport.go
//
// Copyright (c) 2026 braids contributors
//
// braids is distributed under the GNU AGPL v3 license, see LICENSE for details.

package main

import (
	"context"
	"fmt"
	"net/http"
	"sync"
	"time"

	"maunium.net/go/mautrix"
	"maunium.net/go/mautrix/event"
	"maunium.net/go/mautrix/id"
)

// A homeserver's requests all share one HTTP/2 connection. When it dies
// unnoticed (sleep, network change), the requests on it hang, and as long as
// one does, the connection is not idle: CloseIdleConnections leaves it and new
// requests join it (#79). So it is pinged when quiet, and a reconnect leaves
// it behind for a new one.
const (
	connPingAfter   = 15 * time.Second // nothing received for this long: ping
	connPingTimeout = 20 * time.Second // no answer: the connection is closed (slow uploads delay it)

	sendAttempts = 3
	// typing, read markers, presence: not worth holding up a message for
	minorRequestTimeout = 10 * time.Second
)

type mxTransport struct {
	mu      sync.Mutex
	current *http.Transport
	create  func() *http.Transport
}

func newHttpTransport(pingAfter time.Duration, pingTimeout time.Duration) *http.Transport {
	transport := http.DefaultTransport.(*http.Transport).Clone()
	transport.HTTP2 = &http.HTTP2Config{SendPingTimeout: pingAfter, PingTimeout: pingTimeout}
	return transport
}

func newMxTransport(create func() *http.Transport) *mxTransport {
	return &mxTransport{current: create(), create: create}
}

func (t *mxTransport) get() *http.Transport {
	t.mu.Lock()
	defer t.mu.Unlock()
	return t.current
}

func (t *mxTransport) RoundTrip(req *http.Request) (*http.Response, error) {
	return t.get().RoundTrip(req)
}

// CloseIdleConnections is what http.Client.CloseIdleConnections calls.
func (t *mxTransport) CloseIdleConnections() {
	t.get().CloseIdleConnections()
}

// reset makes the next requests use new connections. Requests under way
// finish on the old ones, or fail when those turn out dead.
func (t *mxTransport) reset() {
	t.mu.Lock()
	old := t.current
	t.current = t.create()
	t.mu.Unlock()
	old.CloseIdleConnections()
}

// resetConnections leaves the client's connections behind (see mxTransport).
func resetConnections(client *mautrix.Client) {
	if client == nil || client.Client == nil {
		return
	}

	if transport, ok := client.Client.Transport.(*mxTransport); ok {
		transport.reset()
	}
}

// retrySend calls send until it succeeds, fails for good (refused by the
// server) or has failed sendAttempts times; after a network error the next
// attempt uses a new connection.
func retrySend(ctx context.Context, client *mautrix.Client, wait time.Duration, send func(ctx context.Context) error) error {
	var err error
	for attempt := 1; ; attempt++ {
		attemptCtx, cancel := context.WithTimeout(ctx, 60*time.Second)
		err = send(attemptCtx)
		cancel()
		if err == nil || ctx.Err() != nil || attempt == sendAttempts || !isTransientError(err) {
			return err
		}

		resetConnections(client)
		select {
		case <-ctx.Done():
			return err
		case <-time.After(wait * time.Duration(attempt)):
		}
	}
}

// sendEvent sends a message event. All attempts carry the same transaction
// id, so the server takes the message once even if only its answer was lost.
func (conn *MxConn) sendEvent(roomID id.RoomID, eventType event.Type, content any) (*mautrix.RespSendEvent, error) {
	parent := conn.ctx
	if parent == nil {
		parent = context.Background()
	}

	var resp *mautrix.RespSendEvent
	req := mautrix.ReqSendEvent{TransactionID: conn.client.TxnID()}
	err := retrySend(parent, conn.client, time.Second, func(ctx context.Context) error {
		var err error
		resp, err = conn.client.SendMessageEvent(ctx, roomID, eventType, content, req)
		if err != nil {
			LOG_DEBUG(fmt.Sprintf("send attempt failed: %v", err))
		}
		return err
	})
	return resp, err
}

// minorContext is requestContext for requests that may be lost.
func (conn *MxConn) minorContext() (context.Context, context.CancelFunc) {
	parent := conn.ctx
	if parent == nil {
		parent = context.Background()
	}

	return context.WithTimeout(parent, minorRequestTimeout)
}
