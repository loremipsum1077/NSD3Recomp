#!/bin/bash
# Sets up a self-hosted GitHub Actions runner for the Release workflow's macOS job
# (docs/SELF-HOSTED-RUNNER.md). Run it once, in Terminal, from an admin account:
#
#   sudo bash tools/ci/setup-mac-runner.sh <user> <registration token>
#
# <user> is a standard macOS user made for the runner (for example ghrunner); nobody needs to
# sign in to it. The token comes from the repository's Settings > Actions > Runners > New
# self-hosted runner page and lasts one hour. The runner starts with the Mac (a LaunchDaemon
# that runs as <user>), signed in or not; the Mac must not sleep for jobs to run.
set -euo pipefail
user="${1:?usage: sudo bash $0 <user> <token>}"
token="${2:?usage: sudo bash $0 <user> <token>}"
repo="https://github.com/loremipsum1077/NSD3Recomp"
label="nsd3-mac"
[ "$(id -u)" = 0 ] || { echo "Run it with sudo."; exit 1; }
id "$user" >/dev/null 2>&1 || { echo "No macOS user named $user: make it in System Settings > Users & Groups first."; exit 1; }
command -v ccache >/dev/null || [ -x /opt/homebrew/bin/ccache ] || { echo "Install ccache first (brew install ccache) from your own account."; exit 1; }

home=$(dscl . -read "/Users/$user" NFSHomeDirectory | awk '{print $2}')
dir="$home/actions-runner"
mkdir -p "$dir"

version=$(curl -fsSL https://api.github.com/repos/actions/runner/releases/latest | sed -n 's/.*"tag_name": *"v\([^"]*\)".*/\1/p')
archive="actions-runner-osx-arm64-$version.tar.gz"
echo "Runner $version into $dir"
curl -fsSL -o "$dir/$archive" "https://github.com/actions/runner/releases/download/v$version/$archive"
tar -xzf "$dir/$archive" -C "$dir"
rm "$dir/$archive"
chown -R "$user" "$dir"

sudo -u "$user" -H bash -c "cd '$dir' && ./config.sh --unattended --replace --url '$repo' --token '$token' \
  --name '$(scutil --get LocalHostName)-$user' --labels '$label' --work _work"

plist=/Library/LaunchDaemons/com.nsd3recomp.actions-runner.plist
cat > "$plist" <<PLIST
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
  <key>Label</key><string>com.nsd3recomp.actions-runner</string>
  <key>UserName</key><string>$user</string>
  <key>WorkingDirectory</key><string>$dir</string>
  <key>ProgramArguments</key><array><string>$dir/run.sh</string></array>
  <key>EnvironmentVariables</key><dict>
    <key>PATH</key><string>/opt/homebrew/bin:/usr/local/bin:/usr/bin:/bin:/usr/sbin:/sbin</string>
    <key>HOME</key><string>$home</string>
  </dict>
  <key>RunAtLoad</key><true/>
  <key>KeepAlive</key><true/>
  <key>StandardOutPath</key><string>$dir/runner.log</string>
  <key>StandardErrorPath</key><string>$dir/runner.log</string>
</dict>
</plist>
PLIST
chmod 644 "$plist"
launchctl bootout system "$plist" 2>/dev/null || true
launchctl bootstrap system "$plist"
echo
echo "Done. The runner shows as Idle in Settings > Actions > Runners within a minute."
echo "Then add the repository variable MACOS_RUNNER = $label to send the macOS job to it."
