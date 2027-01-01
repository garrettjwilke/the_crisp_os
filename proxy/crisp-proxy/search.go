package main

import (
	"bytes"
	"compress/gzip"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"strings"

	"golang.org/x/net/html"
)

func renderHomePage(pref ClientPref) string {
	return fmt.Sprintf(
		"<html><head><title>Crisp Proxy</title></head><body>"+
			"<h1>Crisp Proxy</h1>"+
			"<p>Lightweight HTTPS &amp; Reader-Mode Proxy for <b>the crisp browser</b>.</p>"+
			"<form action=\"http://crisp.proxy/search\" method=\"GET\">"+
			"<p><b>Web Search:</b> <input type=\"text\" name=\"q\" value=\"\"> "+
			"<input type=\"submit\" value=\"Search\"></p>"+
			"</form>"+
			"<form action=\"http://crisp.proxy/go\" method=\"GET\">"+
			"<p><b>Open URL:</b> <input type=\"text\" name=\"u\" value=\"https://\"> "+
			"<input type=\"submit\" value=\"Go\"></p>"+
			"</form>"+
			"<hr>"+
			"<p><b>Mode:</b> %s | "+
			"<a href=\"http://crisp.proxy/mode?m=auto\">Auto</a> | "+
			"<a href=\"http://crisp.proxy/mode?m=reader\">Reader</a> | "+
			"<a href=\"http://crisp.proxy/mode?m=lite\">Lite</a></p>"+
			"<p><b>Images:</b> %s | "+
			"<a href=\"http://crisp.proxy/mode?img=link\">Links</a> | "+
			"<a href=\"http://crisp.proxy/mode?img=off\">Off</a> | "+
			"<a href=\"http://crisp.proxy/mode?img=inline\">Inline</a></p>"+
			"<hr>"+
			"<p><b>Quick Links:</b> "+
			"<a href=\"https://lite.cnn.com/\">CNN Lite</a> | "+
			"<a href=\"https://text.npr.org/\">NPR Text</a> | "+
			"<a href=\"https://news.ycombinator.com/\">Hacker News</a> | "+
			"<a href=\"https://en.wikipedia.org/wiki/Macintosh_SE\">Wikipedia</a></p>"+
			"</body></html>\n",
		escapeHTML(pref.Mode), escapeHTML(pref.Images))
}

type searchResult struct {
	Title   string
	URL     string
	Snippet string
}

func (s *ProxyServer) handleSearch(w http.ResponseWriter, r *http.Request, query string, pref ClientPref) {
	ddgURL := "https://html.duckduckgo.com/html/?q=" + url.QueryEscape(query)
	req, err := http.NewRequestWithContext(r.Context(), http.MethodGet, ddgURL, nil)
	if err != nil {
		writeHTMLError(w, http.StatusInternalServerError, "Search Error", err.Error())
		return
	}
	req.Header.Set("User-Agent", defaultUserAgent)
	req.Header.Set("Accept", "text/html")
	req.Header.Set("Accept-Encoding", "gzip")
	req.Header.Set("Accept-Language", "en-US,en;q=0.9")

	resp, err := s.httpClient.Do(req)
	if err != nil {
		writeHTMLError(w, http.StatusBadGateway, "Search Failed", err.Error())
		return
	}
	defer resp.Body.Close()

	var reader io.Reader = resp.Body
	if strings.EqualFold(resp.Header.Get("Content-Encoding"), "gzip") {
		if gz, err := gzip.NewReader(resp.Body); err == nil {
			defer gz.Close()
			reader = gz
		}
	}
	raw, err := io.ReadAll(io.LimitReader(reader, 1024*1024))
	if err != nil {
		writeHTMLError(w, http.StatusBadGateway, "Search Read Failed", err.Error())
		return
	}

	results := parseDDGResults(raw)

	var b strings.Builder
	b.WriteString("<html><head><title>Search: ")
	b.WriteString(escapeHTML(toCrispASCII(query)))
	b.WriteString("</title></head><body>")
	b.WriteString(`<p><b>Crisp Proxy</b> | <a href="http://crisp.proxy/">Home</a></p><hr>`)
	b.WriteString(`<form action="http://crisp.proxy/search" method="GET"><p>`)
	b.WriteString(`<input type="text" name="q" value="` + escapeAttr(toCrispASCII(query)) + `"> `)
	b.WriteString(`<input type="submit" value="Search"></p></form>`)

	if len(results) == 0 {
		b.WriteString("<p>No results returned from DuckDuckGo (it may be rate-limiting or empty).</p>")
		b.WriteString(`<p>Try: <a href="https://en.wikipedia.org/w/index.php?search=` +
			url.QueryEscape(query) + `">Search Wikipedia for ` + escapeHTML(toCrispASCII(query)) + `</a></p>`)
	} else {
		b.WriteString("<h2>Results</h2><ol>")
		for _, res := range results {
			b.WriteString("<li>")
			b.WriteString(`<a href="` + escapeAttr(res.URL) + `"><b>` + escapeHTML(toCrispASCII(res.Title)) + `</b></a><br>`)
			if res.Snippet != "" {
				b.WriteString(escapeHTML(toCrispASCII(res.Snippet)) + "<br>")
			}
			b.WriteString("<i>" + escapeHTML(toCrispASCII(res.URL)) + "</i>")
			b.WriteString("</li>")
		}
		b.WriteString("</ol>")
	}
	b.WriteString("</body></html>\n")

	w.Header().Set("Content-Type", "text/html; charset=ascii")
	w.Header().Set("Connection", "close")
	w.WriteHeader(http.StatusOK)
	io.WriteString(w, b.String())
}

func parseDDGResults(raw []byte) []searchResult {
	doc, err := html.Parse(bytes.NewReader(raw))
	if err != nil {
		return nil
	}
	var results []searchResult
	var walk func(*html.Node)
	walk = func(n *html.Node) {
		if n.Type == html.ElementNode && hasClass(n, "result") && !hasClass(n, "result--ad") {
			var res searchResult
			var scan func(*html.Node)
			scan = func(c *html.Node) {
				if c.Type == html.ElementNode {
					if c.Data == "a" && hasClass(c, "result__a") {
						res.Title = strings.TrimSpace(nodeText(c))
						res.URL = unwrapDDGURL(getAttr(c, "href"))
					} else if hasClass(c, "result__snippet") {
						res.Snippet = strings.TrimSpace(nodeText(c))
					}
				}
				for ch := c.FirstChild; ch != nil; ch = ch.NextSibling {
					scan(ch)
				}
			}
			scan(n)
			if res.Title != "" && (strings.HasPrefix(res.URL, "http://") || strings.HasPrefix(res.URL, "https://")) {
				results = append(results, res)
			}
			return
		}
		for ch := n.FirstChild; ch != nil; ch = ch.NextSibling {
			walk(ch)
		}
	}
	walk(doc)
	if len(results) > 15 {
		results = results[:15]
	}
	return results
}

func unwrapDDGURL(href string) string {
	href = strings.TrimSpace(href)
	if strings.HasPrefix(href, "//") {
		href = "https:" + href
	}
	u, err := url.Parse(href)
	if err != nil {
		return href
	}
	if uddg := u.Query().Get("uddg"); uddg != "" {
		return uddg
	}
	return href
}

func hasClass(n *html.Node, cls string) bool {
	for _, part := range strings.Fields(getAttr(n, "class")) {
		if part == cls {
			return true
		}
	}
	return false
}

func nodeText(n *html.Node) string {
	var b strings.Builder
	var walk func(*html.Node)
	walk = func(c *html.Node) {
		if c.Type == html.TextNode {
			b.WriteString(c.Data)
		}
		for ch := c.FirstChild; ch != nil; ch = ch.NextSibling {
			walk(ch)
		}
	}
	walk(n)
	return collapseSpaces(b.String())
}
