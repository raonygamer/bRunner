#!/usr/bin/env bash
# Only the release environment supplies the public browser key and the Android identity.
set -euo pipefail
[[ "$MODIO_READ_KEY" =~ ^[A-Za-z0-9]{32}$ ]]
config=assets/bundled/bfoundry/libbFoundry.so/assets/modio.json
mkdir -p "$(dirname "$config")"
sources=${MODIO_SOURCES:-}
if [[ -z "$sources" ]]; then sources='{}'; fi
jq -n --arg key "$MODIO_READ_KEY" --argjson sources "$sources" \
    '{game_id:15104,api_key:$key,sources:$sources}' > "$config"
for platform in linux windows android; do
    assets=(native-"$platform"/mods/bundled/bfoundry@*/assets)
    [[ ${#assets[@]} == 1 && -d "${assets[0]}" ]]
    cp "$config" "${assets[0]}/modio.json"
done
if [[ "$PROJECT" == bRunner ]]; then
    tools="$ANDROID_HOME/build-tools/37.0.0"
    apk=native-android/bRunner.apk
    zip -q "$apk" "$config"
    "$tools/zipalign" -f -P 16 4 "$apk" aligned.apk
    umask 077
    key=$(mktemp)
    trap 'rm -f "$key"' EXIT
    printf '%s' "$ANDROID_KEYSTORE" | base64 -d > "$key"
    "$tools/apksigner" sign --ks "$key" --ks-pass pass:android --key-pass pass:android \
        --ks-key-alias androiddebugkey --out "$apk" aligned.apk
    "$tools/zipalign" -c -P 16 4 "$apk"
    "$tools/apksigner" verify --print-certs "$apk" > certificate.txt
    grep -F 'certificate SHA-256 digest: 146443f2da335296b43a693377f5a01162c6ed51d96175f7f13c11824c7aa94a' certificate.txt
fi
