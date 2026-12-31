#!/bin/sh
# Puts Tape Deck on your iPhone: sh ios/build.sh. The first time it has to be plugged in; later the same Wi-Fi will do.
# With a free Apple account it runs for 7 days; the same command again gives it 7 more and keeps the music on it. Needs Xcode
# with your Apple account in its settings, and tools/libs/fetch.py run once. sh ios/build.sh sim [ID]: in the simulator that is running.
# sh ios/build.sh store, or store sim: as for the App Store, with only the library, and internet radio in it: no deck, recording or
# music servers, and no looking for lyrics or covers. It takes the place of the other one on the iPhone, with the same music.
# BUNDLE_ID=com.you.tapedeck sh ios/build.sh store upload: makes the app as the App Store wants it, signed to give away, and sends it to
# App Store Connect. That needs the paid Apple Developer Program, and an app there with that bundle ID, which is yours to choose and then
# stays. With "upload check" it is only built that way, unsigned, and nothing is sent. KEEP=1: the .ipa is kept and not sent.
# TAPS=1 before it: an app that can be tapped from this Mac, for pictures of it (ios/main.m, taps). Not one to give away.
# sh ios/build.sh check, or store check: only builds it, unsigned. For that no Apple account is needed.
set -eu
STORE=; [ "${1:-}" != store ] || { STORE=1; shift; }
# what iOS says when it asks for the microphone and the network: the store's app doesn't record and knows no music servers
WHY_MIC="To record with the deck's microphones, which are the phone's here."
WHY_NET="To find your other Tape Decks and the music servers in the house."
[ -z "$STORE" ] || { WHY_MIC="To hear which song of your library is on in the room, after you tap the ear. Nothing is recorded."
  WHY_NET="To find the other devices of your Tape Deck group, and to share with them what is known about your songs."; }
IOS=$(cd "$(dirname "$0")" && pwd)
CACHE=$HOME/Library/Caches/tapedeck-ios
stop() { echo "$1" >&2; exit 1; }
mkdir -p "$CACHE"
build() {
  xcodebuild -project "$IOS/Tape Deck.xcodeproj" -scheme "Tape Deck" -derivedDataPath "$CACHE/xcode" CURRENT_PROJECT_VERSION="$(date +%Y%m%d%H%M)" TD_STORE="$STORE" TD_TAPS="${TAPS:-}" TD_SLICES="${SLICES:-}" TD_WHY_MIC="$WHY_MIC" TD_WHY_NET="$WHY_NET" ${STORE:+SWIFT_ACTIVE_COMPILATION_CONDITIONS='$(inherited) TD_STORE'} "$@" ${ACTION:-build} > "$CACHE/build.log" 2>&1 && return
  grep -E "error:|errSec" "$CACHE/build.log" | sort -u | head -20 >&2
  stop "It didn't build. All of it is in $CACHE/build.log"
}
if [ "${1:-}" = check ]; then build -destination 'generic/platform=iOS' CODE_SIGNING_ALLOWED=NO; exit; fi
if [ "${1:-}" = upload ] && [ "${2:-}" = check ]; then
  rm -rf "$CACHE/Tape Deck.xcarchive"
  ACTION=archive build -configuration Release -destination 'generic/platform=iOS' -archivePath "$CACHE/Tape Deck.xcarchive" CODE_SIGNING_ALLOWED=NO TD_BUNDLE="${BUNDLE_ID:-com.example.tapedeck}"
  echo "Built as for the App Store, unsigned: $CACHE/Tape Deck.xcarchive"; exit
fi
if [ "${1:-}" = sim ]; then
  SIM=${2:-$(xcrun simctl list devices booted | sed -nE 's/.*\(([0-9A-F-]{36})\) \(Booted\).*/\1/p')}
  [ "$(echo "$SIM" | wc -w)" -eq 1 ] || stop "Not one simulator is running but none or several: sh ios/build.sh sim ID, from xcrun simctl list devices booted"
  build -destination 'generic/platform=iOS Simulator'
  APP="$CACHE/xcode/Build/Products/Debug-iphonesimulator/Tape Deck.app"
  xcrun simctl install "$SIM" "$APP"
  exec xcrun simctl launch "$SIM" local.tapedeck.ios
fi

# the team Xcode has made of your Apple account: from its settings, or else from the certificate it signs with
xcode() { defaults export com.apple.dt.Xcode - 2>/dev/null | python3 -I -c '
import plistlib, sys
try: d = plistlib.loads(sys.stdin.buffer.read())
except Exception: d = {}
if sys.argv[1] == "team": print(next((x["teamID"] for v in d.get("IDEProvisioningTeamByIdentifier", {}).values() for x in v if x.get("teamID")), ""))
else: print("yes" if any(d.get("DVTDeveloperAccountManagerAppleIDLists", {}).values()) else "")' "$1"; }
team_of() { openssl x509 -noout -subject -nameopt RFC2253 2>/dev/null | sed -nE 's/.*[,=]OU=([A-Z0-9]{10}).*/\1/p'; }
TEAM=${TEAM:-$(xcode team)}
[ -n "$TEAM" ] || TEAM=$(security find-certificate -c "Apple Development" -p 2>/dev/null | team_of)
if [ -z "$TEAM" ]; then
  [ -n "$(xcode account)" ] || stop "Xcode doesn't know your Apple account yet. Open Xcode, then Settings, Accounts, and add it. A free one will do."
  stop "Your Apple account is in Xcode, but it has no certificate to sign with yet. In Xcode: Settings, Accounts, pick the account,
Manage Certificates, the + at the bottom left, Apple Development, Done. Then run this again."
fi
xcrun devicectl list devices --json-output "$CACHE/devices.json" > /dev/null 2>&1 || stop "Xcode can't look for iPhones. Open Xcode once and let it finish installing."
FOUND=$(python3 -I - "$CACHE/devices.json" <<'P'
import json, sys
found = []
for d in json.load(open(sys.argv[1]))["result"]["devices"]:
    h, c = d.get("hardwareProperties", {}), d.get("connectionProperties", {})
    if h.get("deviceType") == "iPhone" and h.get("reality") != "simulated" and c.get("pairingState") == "paired":
        how = "cable" if c.get("transportType") == "wired" else "away" if c.get("tunnelState") == "unavailable" else "Wi-Fi"
        found.append((["cable", "Wi-Fi", "away"].index(how), how, h["udid"]))
print(*min(found)[1:] if found else "")
P
)
HOW=${FOUND% *} PHONE=${FOUND#* }
[ -n "$FOUND" ] || stop "No iPhone found. Plug it in, unlock it, and tap Trust if it asks. After that it also works over Wi-Fi."
[ "$HOW" != away ] || stop "The iPhone is known, but can't be reached. Unlock it, and have it on the same Wi-Fi as this Mac; or plug it in."

if [ "${1:-}" = upload ]; then
  [ -n "$STORE" ] || stop "Only the app for the App Store is sent there: sh ios/build.sh store upload"
  [ -z "${TAPS:-}" ] || stop "Not with TAPS: that app can be tapped from outside"
  [ -n "${BUNDLE_ID:-}" ] || stop "Say what the app is called for Apple, as in App Store Connect: BUNDLE_ID=com.you.tapedeck sh ios/build.sh store upload"
  ARCHIVE="$CACHE/Tape Deck.xcarchive"
  TO=upload; [ -z "${KEEP:-}" ] || TO=export
  rm -rf "$ARCHIVE" "$CACHE/export"
  echo "Building it for the App Store"
  ACTION=archive build -configuration Release -destination 'generic/platform=iOS' -archivePath "$ARCHIVE" -allowProvisioningUpdates DEVELOPMENT_TEAM="$TEAM" TD_BUNDLE="$BUNDLE_ID"
  cat > "$CACHE/export.plist" <<P
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
  <key>method</key><string>app-store-connect</string>
  <key>destination</key><string>$TO</string>
  <key>teamID</key><string>$TEAM</string>
  <key>signingStyle</key><string>automatic</string>
</dict></plist>
P
  if [ "$TO" = export ]; then echo "Signing it"; else echo "Sending it to App Store Connect"; fi
  xcodebuild -exportArchive -archivePath "$ARCHIVE" -exportOptionsPlist "$CACHE/export.plist" -exportPath "$CACHE/export" -allowProvisioningUpdates > "$CACHE/export.log" 2>&1 || {
    grep -E "error:|Error" "$CACHE/export.log" | sort -u | head -10 >&2; stop "That didn't work. All of it is in $CACHE/export.log"; }
  if [ "$TO" = export ]; then echo "It is in $CACHE/export"; else echo "It is at App Store Connect. It shows up under the app's TestFlight builds after Apple has processed it, which takes a while."; fi
  exit
fi
echo "iPhone found, by $HOW"
echo "Building, a few minutes the first time"
build -destination "id=$PHONE" -destination-timeout 90 -allowProvisioningUpdates -allowProvisioningDeviceRegistration DEVELOPMENT_TEAM="$TEAM"
echo "Installing"
xcrun devicectl device install app --device "$PHONE" "$CACHE/xcode/Build/Products/Debug-iphoneos/Tape Deck.app" > "$CACHE/install.log" 2>&1 || { tail -5 "$CACHE/install.log" >&2; exit 1; }
echo "Tape Deck is on the iPhone. If it doesn't open the first time: Settings, General, VPN & Device Management, and trust yourself there."
