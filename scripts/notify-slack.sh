#!/bin/sh
# Post a short message to Slack #claude through the incoming webhook (notifies Andre's phone).
# Usage: scripts/notify-slack.sh "message"   (Slack formatting: *bold*, `code`, • bullets)
# The webhook URL is a secret: SLACK_WEBHOOK_URL, or the first line of .claude/slack-webhook (gitignored).
set -e
[ $# -eq 1 ] || { echo "usage: $0 <message>" >&2; exit 2; }
root=$(cd "$(dirname "$0")/.." && pwd)
url=${SLACK_WEBHOOK_URL:-}
[ -n "$url" ] || { [ -f "$root/.claude/slack-webhook" ] && url=$(head -n1 "$root/.claude/slack-webhook"); }
[ -n "$url" ] || { echo "notify-slack: no webhook URL (set SLACK_WEBHOOK_URL or fill .claude/slack-webhook)" >&2; exit 1; }
python3 -c 'import json,sys,urllib.request
r=urllib.request.urlopen(urllib.request.Request(sys.argv[1],json.dumps({"text":sys.argv[2]}).encode(),{"Content-Type":"application/json"}),timeout=15).read()
sys.exit(0 if r==b"ok" else "notify-slack: unexpected reply %r" % r)' "$url" "$1"
