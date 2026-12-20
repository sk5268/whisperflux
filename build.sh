#!/bin/bash
# Builds FlowLite.app (headless menu-less agent) next to this script.
set -euo pipefail
cd "$(dirname "$0")"
# Always sign with the same certificate: macOS ties the microphone, Input Monitoring and
# Accessibility permissions to it, so a different signature means granting them all again.
# Override with SIGN_ID=<hash> (list: security find-identity -v -p codesigning), or SIGN_ID=- for none.
SIGN_ID="${SIGN_ID:-99FC7B926D53116F6913671A6AA3C366EFB45B75}"
if [ "$SIGN_ID" != "-" ] && ! security find-identity -v -p codesigning | grep -qF "$SIGN_ID"; then
  echo "Signing certificate $SIGN_ID not found; the existing app was left alone." >&2
  exit 1
fi
APP=FlowLite.app
rm -rf "$APP"
mkdir -p "$APP/Contents/MacOS"
clang -Oz -Wall listener.c -framework ApplicationServices -o "$APP/Contents/MacOS/flowlite"
swiftc -Osize flowlite.swift -o "$APP/Contents/MacOS/flowlite-worker"
strip "$APP/Contents/MacOS/flowlite" "$APP/Contents/MacOS/flowlite-worker"
cat > "$APP/Contents/Info.plist" <<'EOF'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
<key>CFBundleIdentifier</key><string>local.flowlite</string>
<key>CFBundleName</key><string>FlowLite</string>
<key>CFBundleExecutable</key><string>flowlite</string>
<key>CFBundlePackageType</key><string>APPL</string>
<key>LSUIElement</key><true/>
<key>NSMicrophoneUsageDescription</key><string>FlowLite records your voice for dictation.</string>
</dict></plist>
EOF
codesign --force --sign "$SIGN_ID" --identifier local.flowlite.worker "$APP/Contents/MacOS/flowlite-worker"
codesign --force --sign "$SIGN_ID" --identifier local.flowlite "$APP"
ls -l "$APP/Contents/MacOS"
