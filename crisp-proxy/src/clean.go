package main

import (
	"bytes"
	"compress/gzip"
	"context"
	"io"
	"net/http"
	"net/url"
	"strings"
	"unicode"

	readability "codeberg.org/readeck/go-readability/v2"
	"golang.org/x/net/html"
)

const (
	defaultUserAgent = "Mozilla/5.0 (X11; Linux x86_64) AppleWebKit/537.36 (KHTML, like Gecko) Chrome/124.0.0.0 Safari/537.36"
	crispUserAgent   = "CrispProxy/1.0 (https://github.com/the-crisp-os; personal-retro-mac-browser)"
)

func userAgentForURL(u *url.URL) string {
	if u == nil {
		return defaultUserAgent
	}
	h := strings.ToLower(u.Hostname())
	if strings.HasSuffix(h, ".wikipedia.org") || h == "wikipedia.org" ||
		strings.HasSuffix(h, ".wikimedia.org") || h == "wikimedia.org" ||
		strings.HasSuffix(h, ".wiktionary.org") || strings.HasSuffix(h, ".wikibooks.org") ||
		strings.HasSuffix(h, ".wikisource.org") || strings.HasSuffix(h, ".wikiquote.org") {
		return crispUserAgent
	}
	return defaultUserAgent
}

type ProcessResult struct {
	Body        []byte
	ContentType string
	StatusCode  int
	FinalURL    string
	RawBytes    int
	UsedMode    string
}

func (s *ProxyServer) fetchAndProcess(
	ctx context.Context,
	targetURL string,
	method string,
	reqBody []byte,
	reqContentType string,
	pref ClientPref,
) (*ProcessResult, error) {
	if method != http.MethodGet && method != http.MethodPost {
		method = http.MethodGet
	}

	var bodyReader io.Reader
	if method == http.MethodPost && len(reqBody) > 0 {
		bodyReader = bytes.NewReader(reqBody)
	}

	req, err := http.NewRequestWithContext(ctx, method, targetURL, bodyReader)
	if err != nil {
		return nil, err
	}
	req.Header.Set("User-Agent", userAgentForURL(req.URL))
	req.Header.Set("Accept", "text/html,application/xhtml+xml,text/plain;q=0.9,image/*;q=0.5,*/*;q=0.2")
	req.Header.Set("Accept-Encoding", "gzip")
	req.Header.Set("Accept-Language", "en-US,en;q=0.9")
	if method == http.MethodPost && reqContentType != "" {
		req.Header.Set("Content-Type", reqContentType)
	}

	resp, err := s.httpClient.Do(req)
	if err != nil {
		return nil, err
	}
	defer resp.Body.Close()

	var reader io.Reader = resp.Body
	if strings.EqualFold(resp.Header.Get("Content-Encoding"), "gzip") {
		gz, err := gzip.NewReader(resp.Body)
		if err == nil {
			defer gz.Close()
			reader = gz
		}
	}

	maxBytes := int64(s.cfg.MaxUpstreamMB) * 1024 * 1024
	raw, err := io.ReadAll(io.LimitReader(reader, maxBytes))
	if err != nil {
		return nil, err
	}

	finalURL := targetURL
	if resp.Request != nil && resp.Request.URL != nil {
		finalURL = resp.Request.URL.String()
	}

	ct := strings.ToLower(resp.Header.Get("Content-Type"))
	if semi := strings.IndexByte(ct, ';'); semi >= 0 {
		ct = strings.TrimSpace(ct[:semi])
	}

	// Handle images directly
	if strings.HasPrefix(ct, "image/") {
		out, outCT, err := transcodeImage(raw, ct, s.cfg.MaxImgWidth)
		if err != nil {
			return nil, err
		}
		return &ProcessResult{
			Body:        out,
			ContentType: outCT,
			StatusCode:  resp.StatusCode,
			FinalURL:    finalURL,
			RawBytes:    len(raw),
			UsedMode:    "image",
		}, nil
	}

	// Handle plain text directly
	if ct == "text/plain" {
		out := []byte(toCrispASCII(string(raw)))
		if len(out) > s.cfg.MaxHTMLBytes {
			out = append(out[:s.cfg.MaxHTMLBytes], []byte("\n\n[... truncated by Crisp Proxy ...]\n")...)
		}
		return &ProcessResult{
			Body:        out,
			ContentType: "text/plain; charset=ascii",
			StatusCode:  resp.StatusCode,
			FinalURL:    finalURL,
			RawBytes:    len(raw),
			UsedMode:    "text",
		}, nil
	}

	// Pass through other non-HTML downloads (capped at BODY_MAX)
	if ct != "" && ct != "text/html" && ct != "application/xhtml+xml" {
		return &ProcessResult{
			Body:        raw,
			ContentType: ct,
			StatusCode:  resp.StatusCode,
			FinalURL:    finalURL,
			RawBytes:    len(raw),
			UsedMode:    "raw",
		}, nil
	}

	cleaned, usedMode := cleanHTMLDocument(raw, finalURL, pref, s.cfg.MaxHTMLBytes)
	return &ProcessResult{
		Body:        cleaned,
		ContentType: "text/html; charset=ascii",
		StatusCode:  resp.StatusCode,
		FinalURL:    finalURL,
		RawBytes:    len(raw),
		UsedMode:    usedMode,
	}, nil
}

func cleanHTMLDocument(raw []byte, finalURL string, pref ClientPref, maxBytes int) ([]byte, string) {
	baseURL, _ := url.Parse(finalURL)
	doc, err := html.Parse(bytes.NewReader(raw))
	if err != nil {
		var buf bytes.Buffer
		buf.WriteString("<html><head><title>Page</title></head><body><pre>")
		buf.WriteString(escapeHTML(toCrispASCII(string(raw))))
		buf.WriteString("</pre></body></html>")
		return buf.Bytes(), "fallback"
	}

	pageTitle := extractTitle(doc)
	usedMode := "lite"
	var contentRoot *html.Node
	var byline string

	if pref.Mode == "auto" || pref.Mode == "reader" {
		if art, err := readability.FromReader(bytes.NewReader(raw), baseURL); err == nil && art.Node != nil {
			var txtBuf bytes.Buffer
			_ = art.RenderText(&txtBuf)
			plainLen := len(strings.TrimSpace(txtBuf.String()))
			if pref.Mode == "reader" || plainLen >= 300 {
				contentRoot = art.Node
				usedMode = "reader"
				if t := strings.TrimSpace(art.Title()); t != "" {
					pageTitle = t
				}
				byline = strings.TrimSpace(art.Byline())
			}
		}
	}

	if contentRoot == nil {
		contentRoot = findBody(doc)
		if contentRoot == nil {
			contentRoot = doc
		}
		usedMode = "lite"
	}

	if pageTitle == "" {
		pageTitle = finalURL
	}

	var bodyBuf bytes.Buffer
	ser := &crispSerializer{
		baseURL:  baseURL,
		imgMode:  pref.Images,
		maxBytes: maxBytes - 1024,
	}
	ser.walk(contentRoot, &bodyBuf)

	var out bytes.Buffer
	out.WriteString("<html><head><title>")
	out.WriteString(escapeHTML(toCrispASCII(pageTitle)))
	out.WriteString("</title></head><body>")
	if usedMode == "reader" {
		out.WriteString("<h1>")
		out.WriteString(escapeHTML(toCrispASCII(pageTitle)))
		out.WriteString("</h1>")
		if byline != "" {
			out.WriteString("<p><i>")
			out.WriteString(escapeHTML(toCrispASCII(byline)))
			out.WriteString("</i></p>")
		}
	}
	out.Write(bodyBuf.Bytes())
	if ser.truncated {
		out.WriteString("<hr><p><i>[Page truncated by Crisp Proxy to save memory on 68k Mac]</i></p>")
	}
	out.WriteString("</body></html>\n")
	return out.Bytes(), usedMode
}

type crispSerializer struct {
	baseURL   *url.URL
	imgMode   string
	maxBytes  int
	truncated bool
	inPre     bool
}

var skipTags = map[string]bool{
	"script":   true,
	"style":    true,
	"noscript": true,
	"svg":      true,
	"iframe":   true,
	"canvas":   true,
	"video":    true,
	"audio":    true,
	"object":   true,
	"embed":    true,
	"template": true,
	"head":     true,
	"meta":     true,
	"link":     true,
	"picture":  false, // descend into <img> inside <picture>
	"source":   true,
}

func (c *crispSerializer) walk(n *html.Node, w *bytes.Buffer) {
	if c.truncated || n == nil {
		return
	}
	if w.Len() >= c.maxBytes {
		c.truncated = true
		return
	}

	switch n.Type {
	case html.TextNode:
		txt := toCrispASCII(n.Data)
		if !c.inPre {
			txt = collapseSpaces(txt)
		}
		if txt != "" {
			w.WriteString(escapeHTML(txt))
		}
		return

	case html.ElementNode:
		tag := strings.ToLower(n.Data)
		if skipTags[tag] || isHiddenElement(n) {
			return
		}

		switch tag {
		case "h1", "h2", "h3", "h4", "h5", "h6", "p", "blockquote", "ul", "ol", "li":
			w.WriteString("<" + tag + ">")
			c.walkChildren(n, w)
			w.WriteString("</" + tag + ">")
		case "b", "strong":
			w.WriteString("<b>")
			c.walkChildren(n, w)
			w.WriteString("</b>")
		case "i", "em":
			w.WriteString("<i>")
			c.walkChildren(n, w)
			w.WriteString("</i>")
		case "u", "s", "del", "code":
			w.WriteString("<" + tag + ">")
			c.walkChildren(n, w)
			w.WriteString("</" + tag + ">")
		case "pre":
			w.WriteString("<pre>")
			prev := c.inPre
			c.inPre = true
			c.walkChildren(n, w)
			c.inPre = prev
			w.WriteString("</pre>")
		case "br":
			w.WriteString("<br>")
		case "hr":
			w.WriteString("<hr>")
		case "a":
			href := getAttr(n, "href")
			resolved := c.resolveURL(href)
			if resolved == "" || strings.HasPrefix(strings.ToLower(resolved), "javascript:") {
				c.walkChildren(n, w)
				return
			}
			w.WriteString(`<a href="` + escapeAttr(resolved) + `">`)
			c.walkChildren(n, w)
			w.WriteString("</a>")
		case "img":
			c.emitImage(n, w)
		case "form":
			action := c.resolveURL(getAttr(n, "action"))
			if action == "" && c.baseURL != nil {
				action = c.baseURL.String()
			}
			method := strings.ToUpper(getAttr(n, "method"))
			if method != "POST" {
				method = "GET"
			}
			w.WriteString(`<form action="` + escapeAttr(action) + `" method="` + method + `">`)
			c.walkChildren(n, w)
			w.WriteString("</form>")
		case "input":
			c.emitInput(n, w)
		case "textarea":
			c.emitTextarea(n, w)
		case "button":
			c.emitButton(n, w)
		case "select":
			name := getAttr(n, "name")
			w.WriteString(`<select name="` + escapeAttr(name) + `">`)
			c.walkChildren(n, w)
			w.WriteString("</select>")
		case "option":
			val := getAttr(n, "value")
			w.WriteString(`<option value="` + escapeAttr(val) + `">`)
			c.walkChildren(n, w)
			w.WriteString("</option>")
		case "tr":
			c.walkChildren(n, w)
			w.WriteString("<br>")
		case "td", "th":
			if tag == "th" {
				w.WriteString("<b>")
				c.walkChildren(n, w)
				w.WriteString("</b> | ")
			} else {
				c.walkChildren(n, w)
				w.WriteString(" | ")
			}
		case "div", "section", "article", "main", "header", "figure", "figcaption", "dl", "dt", "dd":
			c.walkChildren(n, w)
			w.WriteString("<br>")
		default:
			c.walkChildren(n, w)
		}

	default:
		c.walkChildren(n, w)
	}
}

func (c *crispSerializer) walkChildren(n *html.Node, w *bytes.Buffer) {
	for ch := n.FirstChild; ch != nil; ch = ch.NextSibling {
		c.walk(ch, w)
		if c.truncated {
			return
		}
	}
}

func (c *crispSerializer) emitImage(n *html.Node, w *bytes.Buffer) {
	if c.imgMode == "off" {
		return
	}
	src := getAttr(n, "src")
	if src == "" {
		src = getAttr(n, "data-src")
	}
	if src == "" || strings.HasPrefix(strings.ToLower(src), "data:") {
		return
	}
	// Skip 1x1 tracking pixels
	if getAttr(n, "width") == "1" || getAttr(n, "height") == "1" {
		return
	}
	resolved := c.resolveURL(src)
	if resolved == "" {
		return
	}
	proxyImgURL := "http://crisp.proxy/img?u=" + url.QueryEscape(resolved)
	alt := strings.TrimSpace(toCrispASCII(getAttr(n, "alt")))
	if len(alt) > 48 {
		alt = alt[:45] + "..."
	}

	if c.imgMode == "inline" {
		w.WriteString(`<img src="` + escapeAttr(proxyImgURL) + `" alt="` + escapeAttr(alt) + `">`)
		return
	}
	// Default "link" mode: compact clickable link
	label := "[Image]"
	if alt != "" {
		label = "[Image: " + alt + "]"
	}
	w.WriteString(` <a href="` + escapeAttr(proxyImgURL) + `">` + escapeHTML(label) + `</a> `)
}

func (c *crispSerializer) emitInput(n *html.Node, w *bytes.Buffer) {
	typ := strings.ToLower(getAttr(n, "type"))
	if typ == "" || typ == "search" {
		typ = "text"
	}
	switch typ {
	case "text", "password", "submit", "reset", "checkbox", "radio", "hidden":
	default:
		typ = "text"
	}
	w.WriteString(`<input type="` + typ + `"`)
	if name := getAttr(n, "name"); name != "" {
		w.WriteString(` name="` + escapeAttr(name) + `"`)
	}
	if val := getAttr(n, "value"); val != "" {
		w.WriteString(` value="` + escapeAttr(toCrispASCII(val)) + `"`)
	}
	if hasAttr(n, "checked") {
		w.WriteString(` checked`)
	}
	w.WriteString(">")
}

func (c *crispSerializer) emitTextarea(n *html.Node, w *bytes.Buffer) {
	name := getAttr(n, "name")
	if name == "" {
		return
	}
	val := strings.TrimSpace(toCrispASCII(nodeText(n)))
	w.WriteString(`<input type="text" name="` + escapeAttr(name) + `"`)
	if val != "" {
		w.WriteString(` value="` + escapeAttr(val) + `"`)
	}
	w.WriteString(">")
}

func (c *crispSerializer) emitButton(n *html.Node, w *bytes.Buffer) {
	typ := strings.ToLower(getAttr(n, "type"))
	if typ == "button" {
		return
	}
	label := strings.TrimSpace(toCrispASCII(nodeText(n)))
	if label == "" {
		label = strings.TrimSpace(toCrispASCII(getAttr(n, "aria-label")))
	}
	if label == "" {
		if typ == "reset" {
			label = "Reset"
		} else {
			label = "Submit"
		}
	}
	if typ == "reset" {
		w.WriteString(`<input type="reset" value="` + escapeAttr(label) + `">`)
		return
	}
	w.WriteString(`<input type="submit" value="` + escapeAttr(label) + `">`)
}

func (c *crispSerializer) resolveURL(raw string) string {
	raw = strings.TrimSpace(raw)
	if raw == "" || strings.HasPrefix(raw, "#") {
		return ""
	}
	u, err := url.Parse(raw)
	if err != nil {
		return ""
	}
	if c.baseURL != nil {
		u = c.baseURL.ResolveReference(u)
	}
	if u.Scheme != "http" && u.Scheme != "https" {
		return ""
	}
	return u.String()
}

func isHiddenElement(n *html.Node) bool {
	if hasAttr(n, "hidden") {
		return true
	}
	if strings.EqualFold(getAttr(n, "aria-hidden"), "true") {
		return true
	}
	style := strings.ToLower(strings.ReplaceAll(getAttr(n, "style"), " ", ""))
	return strings.Contains(style, "display:none") || strings.Contains(style, "visibility:hidden")
}

func extractTitle(doc *html.Node) string {
	var find func(*html.Node) string
	find = func(n *html.Node) string {
		if n.Type == html.ElementNode && strings.EqualFold(n.Data, "title") && n.FirstChild != nil {
			return strings.TrimSpace(n.FirstChild.Data)
		}
		for ch := n.FirstChild; ch != nil; ch = ch.NextSibling {
			if t := find(ch); t != "" {
				return t
			}
		}
		return ""
	}
	return find(doc)
}

func findBody(doc *html.Node) *html.Node {
	var find func(*html.Node) *html.Node
	find = func(n *html.Node) *html.Node {
		if n.Type == html.ElementNode && strings.EqualFold(n.Data, "body") {
			return n
		}
		for ch := n.FirstChild; ch != nil; ch = ch.NextSibling {
			if b := find(ch); b != nil {
				return b
			}
		}
		return nil
	}
	return find(doc)
}

func getAttr(n *html.Node, key string) string {
	for _, a := range n.Attr {
		if strings.EqualFold(a.Key, key) {
			return a.Val
		}
	}
	return ""
}

func hasAttr(n *html.Node, key string) bool {
	for _, a := range n.Attr {
		if strings.EqualFold(a.Key, key) {
			return true
		}
	}
	return false
}

func collapseSpaces(s string) string {
	var b strings.Builder
	b.Grow(len(s))
	inSpace := false
	for i := 0; i < len(s); i++ {
		ch := s[i]
		if ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r' {
			if !inSpace {
				b.WriteByte(' ')
				inSpace = true
			}
		} else {
			b.WriteByte(ch)
			inSpace = false
		}
	}
	return b.String()
}

// toCrispASCII transliterates common UTF-8 typography to clean 7-bit ASCII
// so 68k Mac rendering has zero mojibake.
func toCrispASCII(s string) string {
	var b strings.Builder
	b.Grow(len(s))
	for _, r := range s {
		if r < 128 {
			if r == '\n' || r == '\r' || r == '\t' || r >= 32 {
				b.WriteRune(r)
			}
			continue
		}
		switch r {
		case '\u00a0', '\u2002', '\u2003', '\u2009', '\u202f':
			b.WriteByte(' ')
		case '\u2018', '\u2019', '\u201a', '\u2032':
			b.WriteByte('\'')
		case '\u201c', '\u201d', '\u201e', '\u2033':
			b.WriteByte('"')
		case '\u2013', '\u2014', '\u2212':
			b.WriteString("--")
		case '\u2026':
			b.WriteString("...")
		case '\u2022', '\u00b7', '\u25cf', '\u25e6':
			b.WriteString("*")
		case '\u00a9':
			b.WriteString("(c)")
		case '\u00ae':
			b.WriteString("(R)")
		case '\u2122':
			b.WriteString("(TM)")
		case '\u00d7':
			b.WriteByte('x')
		case '\u2190':
			b.WriteString("<-")
		case '\u2192':
			b.WriteString("->")
		case '\u200b', '\u200c', '\u200d', '\ufeff':
			// zero-width chars: drop
		default:
			if unicode.IsSpace(r) {
				b.WriteByte(' ')
			}
		}
	}
	return b.String()
}

func escapeHTML(s string) string {
	r := strings.NewReplacer(
		"&", "&amp;",
		"<", "&lt;",
		">", "&gt;",
	)
	return r.Replace(s)
}

func escapeAttr(s string) string {
	r := strings.NewReplacer(
		"&", "&amp;",
		"\"", "&quot;",
		"<", "&lt;",
		">", "&gt;",
	)
	return r.Replace(s)
}
