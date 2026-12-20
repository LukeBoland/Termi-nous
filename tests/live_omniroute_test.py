# Live test of OmniRoute in the AI Agents tab (see live_harness.py). Needs the real OmniRoute installed in Windows
# (npm install -g omniroute) and port 20128 free.
#   1. Its entry, opened from the tab, starts its server: with the flags "serve --no-open" (so no browser opens), the
#      server answers on http://127.0.0.1:20128.
#   2. The AI Agents page in Settings lists it.
#   3. Closing Termi-nous, and with it the session, stops the server.
# Nothing is typed for real.
#
#   python tests\live_omniroute_test.py
import socket
import subprocess
import time
import urllib.error
import urllib.request

from live_harness import Live, pane
from live_local_models_test import agents_rows, wait_until

PORT = 20128


def answers():
    try:
        with urllib.request.urlopen('http://127.0.0.1:%d/' % PORT, timeout=3) as r:
            return r.status
    except urllib.error.HTTPError as e:
        return e.code  # any HTTP answer means the server is up
    except Exception:
        return 0


def port_open():
    with socket.socket() as s:
        s.settimeout(1)
        return s.connect_ex(('127.0.0.1', PORT)) == 0


def main():
    if port_open():
        raise SystemExit('Port %d is in use: stop the OmniRoute already running first.' % PORT)
    settings = {'aiAgents': {'flags': {'omniroute': 'serve --no-open'}}}
    with Live(tabs=[pane('plugin:agents:native:omniroute')], start_wait=6, settings=settings) as t:
        status = wait_until(answers, 90.0, 1.0)
        t.check(bool(status), 'opening OmniRoute starts its server, answering on port %d' % PORT, 'status %r' % status)
        t.shot('omniroute-session')
        rows = agents_rows(t)
        t.check(any('OmniRoute' in k for k in rows), 'the AI Agents page lists OmniRoute', repr(sorted(rows)))
    stopped = wait_until(lambda: not port_open(), 30.0, 1.0)
    t.check(stopped, 'closing Termi-nous stops the server')
    if not stopped:  # don't leave it running
        subprocess.run(['cmd', '/c', 'omniroute', 'stop'], capture_output=True, timeout=60)
    print('FAILED %d' % t.failures if t.failures else 'All passed')
    return 1 if t.failures else 0


if __name__ == '__main__':
    raise SystemExit(main())
