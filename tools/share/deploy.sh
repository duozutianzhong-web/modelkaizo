#!/bin/bash
# Puts worker.js on Cloudflare and prints its address. The keys are made on the first run and kept in $SHARE_KEYS, never in the repository.
# deploy.sh new-key: also makes a new key for the page. Old links and every browser that is still let in stop working.
# Needs CLOUDFLARE_API_TOKEN, unless something else signs the requests to api.cloudflare.com.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); name=${SHARE_NAME:-modelkaizo}; keys=${SHARE_KEYS:-$HOME/.modelkaizo-share}; api=https://api.cloudflare.com/client/v4
umask 077; mkdir -p "$keys"; make_key() { [ -s "$keys/$1" ] || head -c 24 /dev/urandom | base64 | tr '+/' '-_' > "$keys/$1"; }
cf() { curl -sS -m 60 -K <([ -z "${CLOUDFLARE_API_TOKEN:-}" ] || printf 'header = "Authorization: Bearer %s"\n' "$CLOUDFLARE_API_TOKEN") "$@"; }  # not where other programs see it
ok() { python3 -c 'import json,sys; d=json.load(sys.stdin); d["success"] or sys.exit(str(d["errors"])); print(eval(sys.argv[1], {"r": d["result"]}))' "$1"; }
account=${CLOUDFLARE_ACCOUNT_ID:-$(cf "$api/accounts" | ok 'r[0]["id"]')}
known=$(cf "$api/accounts/$account/workers/scripts" | ok "'$name' in [x['id'] for x in r]")
[ "${1:-}" != new-key ] || { rm -f "$keys/access"; make_key access; }
make_key agent; [ "$known" = True ] || make_key access  # from another machine, the key that opens the page stays as it is
meta=$(mktemp); trap 'rm -f "$meta"' EXIT
python3 - "$keys" "$known" "$(sha256sum < "$here/worker.js" | cut -c1-16)" > "$meta" <<'P'
import json, os, sys
def secret(name, k):
    f = f"{sys.argv[1]}/{k}"
    return {"type": "secret_text", "name": name, "text": open(f).read().strip()} if os.path.exists(f) else {"type": "inherit", "name": name}
m = {"main_module": "worker.js", "compatibility_date": "2026-12-01", "bindings": [{"type": "durable_object_namespace", "name": "RELAY", "class_name": "Relay"},
     secret("ACCESS_KEY", "access"), secret("AGENT_KEY", "agent"), {"type": "plain_text", "name": "BUILD", "text": sys.argv[3]}], "observability": {"enabled": False}, "logpush": False}  # logs would hold addresses with ?key=
if sys.argv[2] != "True": m["migrations"] = {"new_tag": "v1", "new_sqlite_classes": ["Relay"]}
print(json.dumps(m))
P
cf -X PUT "$api/accounts/$account/workers/scripts/$name" -F "metadata=<$meta;type=application/json" -F "worker.js=@$here/worker.js;type=application/javascript+module" | ok '"uploaded"' >&2
cf -X POST "$api/accounts/$account/workers/scripts/$name/subdomain" -H 'Content-Type: application/json' -d '{"enabled":true,"previews_enabled":false}' | ok '"on"' >&2
echo "https://$name.$(cf "$api/accounts/$account/workers/subdomain" | ok 'r["subdomain"]').workers.dev" | tee "$keys/url"
