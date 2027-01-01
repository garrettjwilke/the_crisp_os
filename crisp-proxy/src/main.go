package main

import (
	"context"
	"crypto/subtle"
	"errors"
	"flag"
	"fmt"
	"io"
	"log"
	"net"
	"net/http"
	"net/url"
	"os"
	"strings"
	"sync"
	"time"
)

type Config struct {
	Listen         string
	DefaultMode    string // "auto", "reader", "lite"
	DefaultImages  string // "link", "off", "inline"
	MaxImgWidth    int
	MaxHTMLBytes   int
	MaxUpstreamMB  int
	Timeout        time.Duration
	AllowCIDRs     []*net.IPNet
	APIKey           string
	BraveAPIKey      string
	GoogleAPIKey     string
	GoogleCX         string
	GoogleDailyLimit int
	InsecureNoAuth   bool
	AllowPrivate     bool
	Discover         bool
}

type ClientPref struct {
	Mode   string // "auto", "reader", "lite"
	Images string // "link", "off", "inline"
}

type ProxyServer struct {
	cfg        Config
	httpClient *http.Client

	prefMu sync.RWMutex
	prefs  map[string]ClientPref

	googleMu    sync.Mutex
	googleDay   string
	googleCount int
}

func NewProxyServer(cfg Config) *ProxyServer {
	dialer := &net.Dialer{
		Timeout:   10 * time.Second,
		KeepAlive: 30 * time.Second,
	}
	transport := &http.Transport{
		Proxy:                 http.ProxyFromEnvironment,
		MaxIdleConns:          32,
		IdleConnTimeout:       60 * time.Second,
		TLSHandshakeTimeout:   10 * time.Second,
		ExpectContinueTimeout: 1 * time.Second,
		DialContext: func(ctx context.Context, network, addr string) (net.Conn, error) {
			if cfg.AllowPrivate {
				return dialer.DialContext(ctx, network, addr)
			}
			return safeDialContext(ctx, dialer, network, addr)
		},
	}

	client := &http.Client{
		Transport: transport,
		Timeout:   cfg.Timeout,
		CheckRedirect: func(req *http.Request, via []*http.Request) error {
			if len(via) >= 6 {
				return errors.New("too many redirects")
			}
			return nil
		},
	}

	return &ProxyServer{
		cfg:        cfg,
		httpClient: client,
		prefs:      make(map[string]ClientPref),
	}
}

func safeDialContext(ctx context.Context, dialer *net.Dialer, network, addr string) (net.Conn, error) {
	host, port, err := net.SplitHostPort(addr)
	if err != nil {
		return nil, err
	}
	ips, err := net.DefaultResolver.LookupIPAddr(ctx, host)
	if err != nil {
		return nil, err
	}
	for _, ipAddr := range ips {
		if isBlockedIP(ipAddr.IP) {
			return nil, fmt.Errorf("blocked upstream address: %s", ipAddr.IP.String())
		}
	}
	var lastErr error
	for _, ipAddr := range ips {
		conn, err := dialer.DialContext(ctx, network, net.JoinHostPort(ipAddr.IP.String(), port))
		if err == nil {
			return conn, nil
		}
		lastErr = err
	}
	if lastErr != nil {
		return nil, lastErr
	}
	return nil, errors.New("could not resolve upstream host")
}

func isBlockedIP(ip net.IP) bool {
	if ip == nil {
		return true
	}
	if ip.IsLoopback() || ip.IsPrivate() || ip.IsLinkLocalUnicast() ||
		ip.IsLinkLocalMulticast() || ip.IsMulticast() || ip.IsUnspecified() {
		return true
	}
	// Block CGNAT 100.64.0.0/10 as well
	if ip4 := ip.To4(); ip4 != nil {
		if ip4[0] == 100 && ip4[1] >= 64 && ip4[1] <= 127 {
			return true
		}
	}
	return false
}

func parseAllowIPs(raw string) ([]*net.IPNet, error) {
	var nets []*net.IPNet
	for _, part := range strings.Split(raw, ",") {
		part = strings.TrimSpace(part)
		if part == "" {
			continue
		}
		if strings.Contains(part, "/") {
			_, ipnet, err := net.ParseCIDR(part)
			if err != nil {
				return nil, fmt.Errorf("invalid CIDR %q: %w", part, err)
			}
			nets = append(nets, ipnet)
		} else {
			ip := net.ParseIP(part)
			if ip == nil {
				return nil, fmt.Errorf("invalid IP %q", part)
			}
			bits := 128
			if ip4 := ip.To4(); ip4 != nil {
				ip = ip4
				bits = 32
			}
			nets = append(nets, &net.IPNet{IP: ip, Mask: net.CIDRMask(bits, bits)})
		}
	}
	return nets, nil
}

func clientIP(r *http.Request) net.IP {
	host, _, err := net.SplitHostPort(r.RemoteAddr)
	if err != nil {
		host = r.RemoteAddr
	}
	return net.ParseIP(strings.Trim(host, "[]"))
}

func (s *ProxyServer) checkAccess(r *http.Request) bool {
	if s.cfg.InsecureNoAuth {
		return true
	}
	if len(s.cfg.AllowCIDRs) > 0 {
		ip := clientIP(r)
		if ip == nil {
			return false
		}
		ok := false
		for _, cidr := range s.cfg.AllowCIDRs {
			if cidr.Contains(ip) {
				ok = true
				break
			}
		}
		if !ok {
			return false
		}
	}
	if s.cfg.APIKey != "" {
		got := r.Header.Get("X-Crisp-Key")
		if len(got) != len(s.cfg.APIKey) ||
			subtle.ConstantTimeCompare([]byte(got), []byte(s.cfg.APIKey)) != 1 {
			return false
		}
	}
	return true
}

func (s *ProxyServer) getPref(r *http.Request) ClientPref {
	key := "default"
	if ip := clientIP(r); ip != nil {
		key = ip.String()
	}
	s.prefMu.RLock()
	p, ok := s.prefs[key]
	s.prefMu.RUnlock()
	if !ok {
		return ClientPref{Mode: s.cfg.DefaultMode, Images: s.cfg.DefaultImages}
	}
	if p.Mode == "" {
		p.Mode = s.cfg.DefaultMode
	}
	if p.Images == "" {
		p.Images = s.cfg.DefaultImages
	}
	return p
}

func (s *ProxyServer) setPref(r *http.Request, p ClientPref) {
	key := "default"
	if ip := clientIP(r); ip != nil {
		key = ip.String()
	}
	s.prefMu.Lock()
	s.prefs[key] = p
	s.prefMu.Unlock()
}

func (s *ProxyServer) ServeHTTP(w http.ResponseWriter, r *http.Request) {
	if !s.checkAccess(r) {
		writeHTMLError(w, http.StatusForbidden, "Access Denied",
			"Crisp Proxy requires a valid X-Crisp-Key header or an allowlisted IP address. "+
				"Configure your key in crisp-browser Settings -> Proxy -> Set Crisp Proxy Key.")
		return
	}

	if r.Method == http.MethodConnect {
		writeHTMLError(w, http.StatusMethodNotAllowed, "CONNECT Not Supported",
			"Crisp Proxy is an HTTP-to-Simple-HTML proxy; send plain GET https://... requests directly.")
		return
	}

	// Determine whether this is a virtual host (crisp.proxy) or direct non-proxy request.
	reqHost := strings.ToLower(stripPort(r.Host))
	isVirtual := reqHost == "crisp.proxy" || !r.URL.IsAbs()
	if isVirtual {
		s.handleVirtual(w, r)
		return
	}

	// Clean Google Search bridge: modern google.com requires JS for search results,
	// so serve a crisp retro Google search page and route /search?q=... through Crisp Proxy.
	if reqHost == "google.com" || reqHost == "www.google.com" {
		if r.URL.Path == "" || r.URL.Path == "/" {
			w.Header().Set("Content-Type", "text/html; charset=ascii")
			w.Header().Set("Connection", "close")
			io.WriteString(w, renderGoogleHomePage())
			return
		}
		if r.URL.Path == "/search" {
			if q := strings.TrimSpace(r.URL.Query().Get("q")); q != "" {
				s.handleSearch(w, r, q, s.getPref(r))
				return
			}
		}
	}

	targetURL := r.URL.String()
	if r.URL.Host == "" && r.Host != "" {
		scheme := "http"
		if r.URL.Scheme != "" {
			scheme = r.URL.Scheme
		}
		targetURL = scheme + "://" + r.Host + r.URL.RequestURI()
	}

	pref := s.getPref(r)
	s.proxyTarget(w, r, targetURL, pref)
}

func (s *ProxyServer) handleVirtual(w http.ResponseWriter, r *http.Request) {
	pref := s.getPref(r)
	path := r.URL.Path

	switch path {
	case "", "/":
		w.Header().Set("Content-Type", "text/html; charset=ascii")
		w.Header().Set("Connection", "close")
		io.WriteString(w, renderHomePage(pref))
	case "/search":
		q := strings.TrimSpace(r.URL.Query().Get("q"))
		if q == "" {
			w.Header().Set("Content-Type", "text/html; charset=ascii")
			w.Header().Set("Connection", "close")
			io.WriteString(w, renderHomePage(pref))
			return
		}
		s.handleSearch(w, r, q, pref)
	case "/go":
		raw := strings.TrimSpace(r.URL.Query().Get("u"))
		if raw == "" {
			http.Redirect(w, r, "http://crisp.proxy/", http.StatusFound)
			return
		}
		if !strings.HasPrefix(raw, "http://") && !strings.HasPrefix(raw, "https://") {
			raw = "https://" + raw
		}
		s.proxyTarget(w, r, raw, pref)
	case "/mode":
		q := r.URL.Query()
		if m := q.Get("m"); m == "auto" || m == "reader" || m == "lite" {
			pref.Mode = m
		}
		if img := q.Get("img"); img == "off" || img == "link" || img == "inline" {
			pref.Images = img
		}
		s.setPref(r, pref)
		if u := strings.TrimSpace(q.Get("u")); u != "" {
			s.proxyTarget(w, r, u, pref)
			return
		}
		w.Header().Set("Content-Type", "text/html; charset=ascii")
		w.Header().Set("Connection", "close")
		io.WriteString(w, renderHomePage(pref))
	case "/img":
		u := strings.TrimSpace(r.URL.Query().Get("u"))
		if u == "" {
			writeHTMLError(w, http.StatusBadRequest, "Missing Image URL", "No image URL provided.")
			return
		}
		s.handleImageProxy(w, r, u)
	case "/health":
		w.Header().Set("Content-Type", "text/plain")
		io.WriteString(w, "ok\n")
	default:
		writeHTMLError(w, http.StatusNotFound, "Not Found", "Unknown crisp.proxy endpoint: "+path)
	}
}

func (s *ProxyServer) proxyTarget(w http.ResponseWriter, r *http.Request, targetURL string, pref ClientPref) {
	start := time.Now()
	var reqBody []byte
	if r.Method == http.MethodPost && r.Body != nil {
		var err error
		reqBody, err = io.ReadAll(io.LimitReader(r.Body, 512*1024))
		if err != nil {
			writeHTMLError(w, http.StatusBadRequest, "Bad Request", "Failed reading POST body.")
			return
		}
	}

	res, err := s.fetchAndProcess(r.Context(), targetURL, r.Method, reqBody, r.Header.Get("Content-Type"), pref)
	if err != nil {
		log.Printf("ERR  %s %s -> %v (%s)", r.Method, targetURL, err, time.Since(start).Round(time.Millisecond))
		writeHTMLError(w, http.StatusBadGateway, "Fetch Failed", err.Error())
		return
	}

	log.Printf("OK   %s %s -> %s (%d KB -> %d KB, %s) in %s",
		r.Method, targetURL, res.FinalURL,
		(res.RawBytes+1023)/1024, (len(res.Body)+1023)/1024, res.UsedMode,
		time.Since(start).Round(time.Millisecond))

	w.Header().Set("Content-Type", res.ContentType)
	w.Header().Set("Connection", "close")
	if res.StatusCode >= 400 && res.StatusCode < 600 {
		w.WriteHeader(res.StatusCode)
	} else {
		w.WriteHeader(http.StatusOK)
	}
	w.Write(res.Body)
}

func (s *ProxyServer) handleImageProxy(w http.ResponseWriter, r *http.Request, targetURL string) {
	parsed, err := url.Parse(targetURL)
	if err != nil || (parsed.Scheme != "http" && parsed.Scheme != "https") {
		writeHTMLError(w, http.StatusBadRequest, "Invalid Image URL", "Only http/https image URLs are supported.")
		return
	}
	req, err := http.NewRequestWithContext(r.Context(), http.MethodGet, targetURL, nil)
	if err != nil {
		writeHTMLError(w, http.StatusBadRequest, "Invalid Image URL", err.Error())
		return
	}
	req.Header.Set("User-Agent", userAgentForURL(req.URL))
	req.Header.Set("Accept", "image/jpeg,image/png,image/gif,image/webp,*/*;q=0.8")

	resp, err := s.httpClient.Do(req)
	if err != nil {
		writeHTMLError(w, http.StatusBadGateway, "Image Fetch Failed", err.Error())
		return
	}
	defer resp.Body.Close()

	maxBytes := int64(s.cfg.MaxUpstreamMB) * 1024 * 1024
	data, err := io.ReadAll(io.LimitReader(resp.Body, maxBytes))
	if err != nil {
		writeHTMLError(w, http.StatusBadGateway, "Image Read Failed", err.Error())
		return
	}

	out, ct, err := transcodeImage(data, resp.Header.Get("Content-Type"), s.cfg.MaxImgWidth)
	if err != nil {
		writeHTMLError(w, http.StatusBadGateway, "Image Decode Failed", err.Error())
		return
	}
	w.Header().Set("Content-Type", ct)
	w.Header().Set("Connection", "close")
	w.WriteHeader(http.StatusOK)
	w.Write(out)
}

func stripPort(hostport string) string {
	if h, _, err := net.SplitHostPort(hostport); err == nil {
		return h
	}
	return hostport
}

func writeHTMLError(w http.ResponseWriter, status int, title, msg string) {
	w.Header().Set("Content-Type", "text/html; charset=ascii")
	w.Header().Set("Connection", "close")
	w.WriteHeader(status)
	fmt.Fprintf(w,
		"<html><head><title>%s</title></head><body>"+
			"<p><b>Crisp Proxy</b> | <a href=\"http://crisp.proxy/\">Home</a></p><hr>"+
			"<h1>%s</h1><p>%s</p>"+
			"</body></html>\n",
		escapeHTML(title), escapeHTML(title), escapeHTML(msg))
}

func runUDPDiscovery(listenAddr string) {
	_, port, err := net.SplitHostPort(listenAddr)
	if err != nil || port == "" {
		port = "8088"
	}
	pc, err := net.ListenPacket("udp4", ":"+port)
	if err != nil {
		log.Printf("UDP discovery disabled (bind :%s failed: %v)", port, err)
		return
	}
	defer pc.Close()
	log.Printf("  LAN Discovery:    UDP :%s active (for Crisp Proxy Local mode)", port)
	buf := make([]byte, 128)
	reply := []byte("CRISP_PROXY! " + port)
	for {
		n, addr, err := pc.ReadFrom(buf)
		if err != nil {
			return
		}
		if strings.HasPrefix(strings.TrimSpace(string(buf[:n])), "CRISP_PROXY?") {
			_, _ = pc.WriteTo(reply, addr)
		}
	}
}

func printStartupBanner(cfg Config) {
	_, port, err := net.SplitHostPort(cfg.Listen)
	if err != nil {
		port = "8088"
	}
	log.Printf("Crisp Proxy listening on %s (mode=%s, images=%s, max_img=%dpx)",
		cfg.Listen, cfg.DefaultMode, cfg.DefaultImages, cfg.MaxImgWidth)
	log.Printf("  Emulator / Local: 127.0.0.1:%s", port)
	if addrs, err := net.InterfaceAddrs(); err == nil {
		for _, a := range addrs {
			if ipnet, ok := a.(*net.IPNet); ok && !ipnet.IP.IsLoopback() {
				if ip4 := ipnet.IP.To4(); ip4 != nil {
					log.Printf("  Real Mac / LAN:   %s:%s", ip4.String(), port)
				}
			}
		}
	}
	if cfg.InsecureNoAuth {
		log.Printf("  WARNING: --insecure-no-auth enabled (DO NOT expose to the public internet!)")
	} else {
		log.Printf("  Access control:   allow-ip=%d rule(s), key=%v",
			len(cfg.AllowCIDRs), cfg.APIKey != "")
	}
}

func main() {
	var cfg Config
	var allowIPRaw string
	var maxHTMLKB int

	flag.StringVar(&cfg.Listen, "listen", ":8088", "Address to listen on (e.g. :8088)")
	flag.StringVar(&cfg.DefaultMode, "mode", "auto", "Default HTML mode: auto, reader, lite")
	flag.StringVar(&cfg.DefaultImages, "images", "link", "Default image handling: link, off, inline")
	flag.IntVar(&cfg.MaxImgWidth, "max-img-width", 480, "Max width in px for transcoded images")
	flag.IntVar(&maxHTMLKB, "max-html-kb", 128, "Max HTML response size in KB")
	flag.IntVar(&cfg.MaxUpstreamMB, "max-upstream-mb", 4, "Max upstream download size in MB")
	flag.DurationVar(&cfg.Timeout, "timeout", 15*time.Second, "Upstream HTTP timeout")
	flag.StringVar(&allowIPRaw, "allow-ip", "", "Comma-separated allowed client IPs/CIDRs (e.g. 127.0.0.1/32,192.168.0.0/16)")
	flag.StringVar(&cfg.APIKey, "key", "", "Shared secret required in X-Crisp-Key header (or CRISP_PROXY_KEY env)")
	flag.StringVar(&cfg.BraveAPIKey, "brave-api-key", "", "Optional Brave Search API key (or BRAVE_API_KEY env) for full modern web search")
	flag.StringVar(&cfg.GoogleAPIKey, "google-api-key", "", "Optional Google Custom Search API key (or GOOGLE_SEARCH_KEY env)")
	flag.StringVar(&cfg.GoogleCX, "google-cx", "", "Optional Google Programmable Search Engine ID (or GOOGLE_SEARCH_CX env)")
	flag.IntVar(&cfg.GoogleDailyLimit, "google-daily-limit", 95, "Max Google Custom Search API calls per UTC day (0 = unlimited)")
	flag.BoolVar(&cfg.InsecureNoAuth, "insecure-no-auth", false, "Disable access control (local testing only)")
	flag.BoolVar(&cfg.AllowPrivate, "allow-private", false, "Allow proxying private/LAN upstream URLs")
	flag.BoolVar(&cfg.Discover, "discover", false, "Respond to LAN UDP discovery pings (used by run-local.sh)")
	flag.Parse()

	if cfg.APIKey == "" {
		cfg.APIKey = strings.TrimSpace(os.Getenv("CRISP_PROXY_KEY"))
	}
	if cfg.BraveAPIKey == "" {
		cfg.BraveAPIKey = strings.TrimSpace(os.Getenv("BRAVE_API_KEY"))
	}
	if cfg.GoogleAPIKey == "" {
		cfg.GoogleAPIKey = strings.TrimSpace(os.Getenv("GOOGLE_SEARCH_KEY"))
	}
	if cfg.GoogleCX == "" {
		cfg.GoogleCX = strings.TrimSpace(os.Getenv("GOOGLE_SEARCH_CX"))
	}
	if allowIPRaw == "" {
		allowIPRaw = strings.TrimSpace(os.Getenv("CRISP_PROXY_ALLOW_IP"))
	}
	if allowIPRaw != "" {
		nets, err := parseAllowIPs(allowIPRaw)
		if err != nil {
			log.Fatalf("Invalid --allow-ip: %v", err)
		}
		cfg.AllowCIDRs = nets
	}

	// Fail-closed security: require --key or --allow-ip unless --insecure-no-auth is explicitly set.
	if !cfg.InsecureNoAuth && cfg.APIKey == "" && len(cfg.AllowCIDRs) == 0 {
		fmt.Fprintln(os.Stderr, "ERROR: Access control is enabled by default (fail-closed).")
		fmt.Fprintln(os.Stderr, "Provide --key <secret> (or CRISP_PROXY_KEY) and/or --allow-ip <cidrs>.")
		fmt.Fprintln(os.Stderr, "For local testing only, use ./run-local.sh or pass --insecure-no-auth.")
		os.Exit(2)
	}

	if cfg.DefaultMode != "auto" && cfg.DefaultMode != "reader" && cfg.DefaultMode != "lite" {
		log.Fatalf("Invalid --mode %q (expected auto, reader, or lite)", cfg.DefaultMode)
	}
	if cfg.DefaultImages != "link" && cfg.DefaultImages != "off" && cfg.DefaultImages != "inline" {
		log.Fatalf("Invalid --images %q (expected link, off, or inline)", cfg.DefaultImages)
	}
	if maxHTMLKB < 16 {
		maxHTMLKB = 16
	}
	if maxHTMLKB > 350 {
		maxHTMLKB = 350
	}
	cfg.MaxHTMLBytes = maxHTMLKB * 1024

	srv := NewProxyServer(cfg)
	printStartupBanner(cfg)
	if cfg.Discover {
		go runUDPDiscovery(cfg.Listen)
	}

	httpSrv := &http.Server{
		Addr:              cfg.Listen,
		Handler:           srv,
		ReadHeaderTimeout: 10 * time.Second,
	}
	log.Fatal(httpSrv.ListenAndServe())
}
