package main

import (
	"bytes"
	"image"
	"image/color"
	"image/png"
	"net"
	"net/http"
	"net/http/httptest"
	"strings"
	"testing"
	"time"
)

func TestAccessControl(t *testing.T) {
	nets, err := parseAllowIPs("127.0.0.1/32,192.168.1.0/24")
	if err != nil {
		t.Fatalf("parseAllowIPs failed: %v", err)
	}

	srv := NewProxyServer(Config{
		DefaultMode:   "auto",
		DefaultImages: "link",
		MaxHTMLBytes:  128 * 1024,
		MaxUpstreamMB: 4,
		Timeout:       5 * time.Second,
		AllowCIDRs:    nets,
		APIKey:        "secret123",
	})

	// Missing key -> 403
	req := httptest.NewRequest("GET", "http://crisp.proxy/", nil)
	req.RemoteAddr = "127.0.0.1:54321"
	w := httptest.NewRecorder()
	srv.ServeHTTP(w, req)
	if w.Code != http.StatusForbidden {
		t.Fatalf("expected 403 without key, got %d", w.Code)
	}

	// Wrong IP even with right key -> 403
	req = httptest.NewRequest("GET", "http://crisp.proxy/", nil)
	req.RemoteAddr = "8.8.8.8:54321"
	req.Header.Set("X-Crisp-Key", "secret123")
	w = httptest.NewRecorder()
	srv.ServeHTTP(w, req)
	if w.Code != http.StatusForbidden {
		t.Fatalf("expected 403 for disallowed IP, got %d", w.Code)
	}

	// Right IP + right key -> 200
	req = httptest.NewRequest("GET", "http://crisp.proxy/", nil)
	req.RemoteAddr = "192.168.1.42:54321"
	req.Header.Set("X-Crisp-Key", "secret123")
	w = httptest.NewRecorder()
	srv.ServeHTTP(w, req)
	if w.Code != http.StatusOK {
		t.Fatalf("expected 200 with valid IP and key, got %d", w.Code)
	}
	if !strings.Contains(w.Body.String(), "Crisp Proxy") {
		t.Fatalf("expected Crisp Proxy home page, got %q", w.Body.String())
	}
}

func TestSSRFBlockedIPs(t *testing.T) {
	blocked := []string{
		"127.0.0.1",
		"10.0.0.1",
		"172.16.5.4",
		"192.168.1.1",
		"169.254.169.254", // GCE metadata
		"100.64.0.1",
		"::1",
	}
	for _, s := range blocked {
		if !isBlockedIP(net.ParseIP(s)) {
			t.Errorf("expected %s to be blocked", s)
		}
	}
	allowed := []string{"93.184.216.34", "1.1.1.1", "8.8.8.8"}
	for _, s := range allowed {
		if isBlockedIP(net.ParseIP(s)) {
			t.Errorf("expected %s to be allowed", s)
		}
	}
}

func TestCleanHTMLDocument_StripsJSAndCreatesImageLinks(t *testing.T) {
	raw := `<html><head><title>Test — “Quotes”</title>
	<style>body{color:red;}</style>
	<script>alert('xss');</script>
	</head><body>
	<p>Hello “world” — this is a test…</p>
	<img src="/photo.webp" alt="A vintage Mac">
	<img src="/pixel.gif" width="1" height="1" alt="tracker">
	<iframe src="https://ads.example.com"></iframe>
	<a href="/next">Next Page</a>
	</body></html>`

	out, mode := cleanHTMLDocument([]byte(raw), "https://example.com/post", ClientPref{Mode: "lite", Images: "link"}, 64*1024)
	s := string(out)

	if mode != "lite" {
		t.Fatalf("expected lite mode, got %s", mode)
	}
	if strings.Contains(s, "alert(") || strings.Contains(s, "color:red") || strings.Contains(s, "<iframe") {
		t.Fatalf("expected script/style/iframe to be stripped, got: %s", s)
	}
	if !strings.Contains(s, `[Image: A vintage Mac]`) {
		t.Fatalf("expected clickable image link, got: %s", s)
	}
	if strings.Contains(s, "pixel.gif") {
		t.Fatalf("expected 1x1 tracking pixel to be stripped, got: %s", s)
	}
	if !strings.Contains(s, `href="https://example.com/next"`) {
		t.Fatalf("expected relative link to resolve, got: %s", s)
	}
	if !strings.Contains(s, `Hello "world" -- this is a test...`) {
		t.Fatalf("expected UTF-8 ASCII transliteration, got: %s", s)
	}
}

func TestTranscodeImage(t *testing.T) {
	src := image.NewRGBA(image.Rect(0, 0, 800, 400))
	for y := 0; y < 400; y++ {
		for x := 0; x < 800; x++ {
			src.Set(x, y, color.RGBA{R: 120, G: 180, B: 200, A: 255})
		}
	}
	var pngBuf bytes.Buffer
	if err := png.Encode(&pngBuf, src); err != nil {
		t.Fatalf("png encode failed: %v", err)
	}

	out, ct, err := transcodeImage(pngBuf.Bytes(), "image/png", 400)
	if err != nil {
		t.Fatalf("transcodeImage failed: %v", err)
	}
	if ct != "image/jpeg" {
		t.Fatalf("expected image/jpeg, got %s", ct)
	}
	dec, _, err := image.Decode(bytes.NewReader(out))
	if err != nil {
		t.Fatalf("decoded output failed: %v", err)
	}
	if dec.Bounds().Dx() != 400 || dec.Bounds().Dy() != 200 {
		t.Fatalf("expected 400x200 resized image, got %dx%d", dec.Bounds().Dx(), dec.Bounds().Dy())
	}
}

func TestGoogleAndTextareaForms(t *testing.T) {
	srv := NewProxyServer(Config{
		DefaultMode:    "auto",
		DefaultImages:  "link",
		MaxHTMLBytes:   128 * 1024,
		MaxUpstreamMB:  4,
		Timeout:        5 * time.Second,
		InsecureNoAuth: true,
	})

	req := httptest.NewRequest("GET", "https://www.google.com/", nil)
	req.Host = "www.google.com"
	w := httptest.NewRecorder()
	srv.ServeHTTP(w, req)
	if w.Code != http.StatusOK {
		t.Fatalf("expected 200 for google.com, got %d", w.Code)
	}
	if !strings.Contains(w.Body.String(), `<input type="text" name="q"`) {
		t.Fatalf("expected search input on google.com, got: %s", w.Body.String())
	}

	raw := `<html><body><form action="/find"><textarea name="q">hello</textarea><button type="submit">Go</button></form></body></html>`
	out, _ := cleanHTMLDocument([]byte(raw), "https://example.com/", ClientPref{Mode: "lite", Images: "link"}, 64*1024)
	s := string(out)
	if !strings.Contains(s, `<input type="text" name="q" value="hello">`) {
		t.Fatalf("expected textarea converted to input, got: %s", s)
	}
	if !strings.Contains(s, `<input type="submit" value="Go">`) {
		t.Fatalf("expected button converted to submit, got: %s", s)
	}
}
