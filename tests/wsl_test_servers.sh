#!/bin/bash
# SSH and telnet servers in WSL for live_wsl_test.py, run as the user (not root), on 127.0.0.1 only, for the test's
# length: sshd on port 2222 taking only the test's throwaway key (no passwords), and fake_telnetd.py on port 2323
# going straight to a shell (no login). Needs openssh-server and python3; Ubuntu's own ssh service stays off.
#
#   wsl_test_servers.sh start <public key file>   start both (stopping any left from before)
#   wsl_test_servers.sh stop                       stop both and remove their files
set -u
dir="$HOME/.cache/tn-live-servers"
here="$(cd "$(dirname "$0")" && pwd)"

stop() {
  for f in "$dir/sshd.pid" "$dir/telnetd.pid"; do
    [ -f "$f" ] && kill "$(cat "$f")" 2>/dev/null
  done
  pkill -u "$USER" -f "$dir/sshd_config" 2>/dev/null
  pkill -u "$USER" -f "fake_telnetd.py 2323" 2>/dev/null
  rm -rf "$dir"
}

case "${1:-}" in
  start)
    [ -f "${2:-}" ] || { echo "usage: $0 start <public key file>"; exit 2; }
    stop
    mkdir -p "$dir" && chmod 700 "$dir"
    ssh-keygen -q -t ed25519 -N '' -f "$dir/host_key" || exit 1
    cp "$2" "$dir/authorized_keys" && chmod 600 "$dir/authorized_keys"
    cat > "$dir/sshd_config" <<EOF
Port 2222
ListenAddress 127.0.0.1
HostKey $dir/host_key
PidFile $dir/sshd.pid
AuthorizedKeysFile $dir/authorized_keys
PubkeyAuthentication yes
PasswordAuthentication no
KbdInteractiveAuthentication no
UsePAM no
AllowUsers $USER
Subsystem sftp internal-sftp
AcceptEnv TN_LIVE_*
EOF
    /usr/sbin/sshd -f "$dir/sshd_config" -E "$dir/sshd.log" || { cat "$dir/sshd.log"; exit 1; }
    setsid python3 "$here/fake_telnetd.py" 2323 > "$dir/telnetd.log" 2>&1 < /dev/null &
    echo $! > "$dir/telnetd.pid"
    sleep 0.5
    ss -ltn | grep -E '127.0.0.1:(2222|2323)'
    ;;
  stop) stop; echo stopped ;;
  *) echo "usage: $0 start <public key file> | stop"; exit 2 ;;
esac
