#!/bin/sh
# Fetches the public list of registered DMR radios from RadioID.net and writes it compactly:
# "id<TAB>callsign<TAB>first name<TAB>town", one radio a line. The app turns the radio numbers
# in DMR calls into callsigns with it. Without network the build carries on without the list.
#   tools/dmr_ids.sh out/share/dmrids.txt
set -u
out="$1"
url="https://radioid.net/static/user.csv"
tmp="$out.csv"
if command -v curl >/dev/null 2>&1; then
    curl -fsSL --max-time 120 -o "$tmp" "$url" || rm -f "$tmp"
elif command -v wget >/dev/null 2>&1; then
    wget -q -T 120 -O "$tmp" "$url" || rm -f "$tmp"
fi
if [ ! -s "$tmp" ]; then
    echo "dmr_ids: could not fetch $url; building without callsigns. DMR callers will show as numbers only." >&2
    rm -f "$tmp"
    exit 0
fi
awk -F, 'NR > 1 && $1 ~ /^[0-9]+$/ && $2 != "" { gsub(/"/, ""); printf "%s\t%s\t%s\t%s\n", $1, $2, $3, $5 }' "$tmp" > "$out"
rm -f "$tmp"
echo "dmr_ids: $(wc -l < "$out") radios" >&2
