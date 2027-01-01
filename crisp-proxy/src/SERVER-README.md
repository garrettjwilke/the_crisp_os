the crisp proxy - guide

FIREWALL
  Allow incoming TCP port 8088 on your server/firewall.

SYSTEMCTL
  sudo systemctl status crisp-proxy       Status & RAM
  sudo systemctl restart crisp-proxy      Restart (after editing crisp-proxy.env)
  sudo systemctl stop crisp-proxy         Stop
  sudo journalctl -u crisp-proxy -f       Live logs

GOOGLE SEARCH (optional)
  1. programmablesearchengine.google.com -> Add -> Search entire web -> copy cx
  2. console.cloud.google.com -> Enable "Custom Search API" -> Create API Key
  3. Add to crisp-proxy.env:
       GOOGLE_SEARCH_KEY=<api-key>
       GOOGLE_SEARCH_CX=<cx>
  4. sudo systemctl restart crisp-proxy
