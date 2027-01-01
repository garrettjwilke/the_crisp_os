package main

import (
	"compress/gzip"
	"context"
	"encoding/json"
	"fmt"
	"io"
	"net/http"
	"net/url"
	"regexp"
	"strings"
	"sync"

	"golang.org/x/net/html"
)

func renderGoogleHomePage() string {
	return "<html><head><title>Search (via Crisp Proxy)</title></head><body>" +
		"<h1>Crisp Search</h1>" +
		"<form action=\"http://crisp.proxy/search\" method=\"GET\">" +
		"<p><input type=\"text\" name=\"q\" value=\"\"> " +
		"<input type=\"submit\" value=\"Search\"></p>" +
		"</form>" +
		"<p><i>Fast no-JS search powered by Crisp Proxy.</i></p>" +
		"</body></html>\n"
}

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
	Source  string
}

var htmlTagRe = regexp.MustCompile(`<[^>]+>`)

func stripHTMLTags(s string) string {
	return strings.TrimSpace(collapseSpaces(html.UnescapeString(htmlTagRe.ReplaceAllString(s, " "))))
}

func (s *ProxyServer) fetchJSON(ctx context.Context, targetURL string, headers map[string]string, dst any) error {
	req, err := http.NewRequestWithContext(ctx, http.MethodGet, targetURL, nil)
	if err != nil {
		return err
	}
	req.Header.Set("User-Agent", "crisp-proxy/1.0 (https://github.com/the-crisp-os)")
	req.Header.Set("Accept", "application/json")
	req.Header.Set("Accept-Encoding", "gzip")
	for k, v := range headers {
		req.Header.Set(k, v)
	}
	resp, err := s.httpClient.Do(req)
	if err != nil {
		return err
	}
	defer resp.Body.Close()
	if resp.StatusCode != http.StatusOK {
		return fmt.Errorf("HTTP %d", resp.StatusCode)
	}
	var reader io.Reader = resp.Body
	if strings.EqualFold(resp.Header.Get("Content-Encoding"), "gzip") {
		if gz, err := gzip.NewReader(resp.Body); err == nil {
			defer gz.Close()
			reader = gz
		}
	}
	return json.NewDecoder(io.LimitReader(reader, 1024*1024)).Decode(dst)
}

func (s *ProxyServer) searchBrave(ctx context.Context, query string) ([]searchResult, error) {
	endpoint := "https://api.search.brave.com/res/v1/web/search?count=12&q=" + url.QueryEscape(query)
	var payload struct {
		Web struct {
			Results []struct {
				Title       string `json:"title"`
				URL         string `json:"url"`
				Description string `json:"description"`
			} `json:"results"`
		} `json:"web"`
	}
	err := s.fetchJSON(ctx, endpoint, map[string]string{
		"X-Subscription-Token": s.cfg.BraveAPIKey,
	}, &payload)
	if err != nil {
		return nil, err
	}
	var out []searchResult
	for _, item := range payload.Web.Results {
		if item.Title == "" || item.URL == "" {
			continue
		}
		out = append(out, searchResult{
			Title:   item.Title,
			URL:     item.URL,
			Snippet: stripHTMLTags(item.Description),
			Source:  "Brave",
		})
	}
	return out, nil
}

func (s *ProxyServer) searchWikipedia(ctx context.Context, query string) ([]searchResult, error) {
	endpoint := "https://en.wikipedia.org/w/api.php?action=query&list=search&srlimit=8&format=json&srsearch=" + url.QueryEscape(query)
	var payload struct {
		Query struct {
			Search []struct {
				Title   string `json:"title"`
				Snippet string `json:"snippet"`
			} `json:"search"`
		} `json:"query"`
	}
	if err := s.fetchJSON(ctx, endpoint, nil, &payload); err != nil {
		return nil, err
	}
	var out []searchResult
	for _, item := range payload.Query.Search {
		if item.Title == "" {
			continue
		}
		slug := strings.ReplaceAll(item.Title, " ", "_")
		out = append(out, searchResult{
			Title:   item.Title + " - Wikipedia",
			URL:     "https://en.wikipedia.org/wiki/" + url.PathEscape(slug),
			Snippet: stripHTMLTags(item.Snippet),
			Source:  "Wikipedia",
		})
	}
	return out, nil
}

func (s *ProxyServer) searchWiby(ctx context.Context, query string) ([]searchResult, error) {
	endpoint := "https://wiby.me/json/?q=" + url.QueryEscape(query)
	var items []struct {
		URL         string `json:"URL"`
		Title       string `json:"Title"`
		Snippet     string `json:"Snippet"`
		Description string `json:"Description"`
	}
	if err := s.fetchJSON(ctx, endpoint, nil, &items); err != nil {
		return nil, err
	}
	var out []searchResult
	for _, item := range items {
		u := strings.TrimSpace(item.URL)
		t := strings.TrimSpace(item.Title)
		if u == "" || t == "" {
			continue
		}
		snip := strings.TrimSpace(item.Snippet)
		if snip == "" {
			snip = strings.TrimSpace(item.Description)
		}
		out = append(out, searchResult{
			Title:   t,
			URL:     u,
			Snippet: stripHTMLTags(snip),
			Source:  "Wiby",
		})
		if len(out) >= 8 {
			break
		}
	}
	return out, nil
}

func (s *ProxyServer) handleSearch(w http.ResponseWriter, r *http.Request, query string, pref ClientPref) {
	var results []searchResult
	engineLabel := "Wikipedia + Wiby"

	if s.cfg.BraveAPIKey != "" {
		if br, err := s.searchBrave(r.Context(), query); err == nil && len(br) > 0 {
			results = br
			engineLabel = "Brave Web Search"
		}
	}

	if len(results) == 0 {
		var wg sync.WaitGroup
		var wikiRes, wibyRes []searchResult
		wg.Add(2)
		go func() {
			defer wg.Done()
			wikiRes, _ = s.searchWikipedia(r.Context(), query)
		}()
		go func() {
			defer wg.Done()
			wibyRes, _ = s.searchWiby(r.Context(), query)
		}()
		wg.Wait()
		results = append(results, wikiRes...)
		results = append(results, wibyRes...)
	}

	var b strings.Builder
	b.WriteString("<html><head><title>Search: ")
	b.WriteString(escapeHTML(toCrispASCII(query)))
	b.WriteString("</title></head><body>")
	b.WriteString(`<form action="http://crisp.proxy/search" method="GET"><p>`)
	b.WriteString(`<input type="text" name="q" value="` + escapeAttr(toCrispASCII(query)) + `"> `)
	b.WriteString(`<input type="submit" value="Search"></p></form>`)

	if len(results) == 0 {
		b.WriteString("<p>No results found for <b>" + escapeHTML(toCrispASCII(query)) + "</b>.</p>")
	} else {
		b.WriteString("<p><i>Results via " + escapeHTML(engineLabel) + ":</i></p><ol>")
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
