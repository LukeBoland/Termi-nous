# Live test of untrusted certificates in Web Consoles, in the running program (see live_harness.py). No keys are
# typed: each part starts Termi-nous with a saved tab, and the test's own https server, whose certificate Windows
# doesn't trust (self-signed for "localhost", made by this test), says which requests got through. For a host off the
# local network that still reaches it, the test uses console.localtest.me and other.localtest.me: public DNS names that
# resolve to 127.0.0.1 (so this test needs DNS to work).
#   1. A page on a server off the local network, not allowing its certificate: refused (no request reaches it).
#   2. A page on the local network (localhost): accepted without a warning in the toolbar; its image from 127.0.0.1
#      too, but not one from other.localtest.me.
#   3. A page off the local network that allows its own certificate: accepted, with "Untrusted certificate accepted"
#      in the toolbar; other.localtest.me still refused.
#   4. With "webConsolesAcceptLocalNetworkCertificates": false, the local network page is refused.
#   The pages have a favicon (solid magenta): part 2's is saved in %LOCALAPPDATA%\Termi-nous\WebConsoles\Favicons
#   (those the test makes are deleted afterwards) and shown beside the page in the Web Consoles menu, opened by a click posted to the tab bar.
#
#   python tests\live_web_consoles_test.py
import ctypes
import datetime
import http.server
import os
import shutil
import socket
import socketserver
import ssl
import sys
import tempfile
import threading
import time
from ctypes import wintypes

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.x509.oid import NameOID

from live_harness import Live, pane, user32

sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), '..', 'tools'))
from make_icon import encode_png  # noqa: E402

MAGENTA = (255, 0, 255)
FAVICON = encode_png(32, 32, [MAGENTA + (255,)] * (32 * 32))

PAGE = ('<!doctype html><head><title>Web console test</title><link rel="icon" type="image/png" href="/favicon.png">'
        '</head><body style="background:#123;color:#eee;font:20px Segoe UI"><h1>Web console test page</h1><p>%s</p><img src="https://127.0.0.1:{port}/lan.png" alt="local network">'
        '<img src="https://other.localtest.me:{port}/other.png" alt="other host"></body>')
AMBER = (251, 191, 36)  # the toolbar's warning colour


def make_certificate(folder):
    """A self-signed certificate for "localhost" only (not 127.0.0.1), and its key, as PEM files."""
    key = ec.generate_private_key(ec.SECP256R1())
    name = x509.Name([x509.NameAttribute(NameOID.COMMON_NAME, 'localhost')])
    now = datetime.datetime.now(datetime.timezone.utc)
    cert = (x509.CertificateBuilder().subject_name(name).issuer_name(name).public_key(key.public_key())
            .serial_number(x509.random_serial_number()).not_valid_before(now - datetime.timedelta(minutes=5))
            .not_valid_after(now + datetime.timedelta(days=1))
            .add_extension(x509.SubjectAlternativeName([x509.DNSName('localhost')]), critical=False)
            .sign(key, hashes.SHA256()))
    cert_path, key_path = os.path.join(folder, 'cert.pem'), os.path.join(folder, 'key.pem')
    with open(cert_path, 'wb') as f:
        f.write(cert.public_bytes(serialization.Encoding.PEM))
    with open(key_path, 'wb') as f:
        f.write(key.private_bytes(serialization.Encoding.PEM, serialization.PrivateFormat.PKCS8,
                                  serialization.NoEncryption()))
    return cert_path, key_path


class Server:
    """A web server on 127.0.0.1 (https with the given certificate, else http) that records each request it gets."""

    def __init__(self, certificate=None):
        self.requests = []
        owner = self

        class Handler(http.server.BaseHTTPRequestHandler):
            def do_GET(self):
                owner.requests.append((self.headers.get('Host', ''), self.path))
                if self.path in ('/favicon.png', '/favicon.ico'):
                    body, kind = FAVICON, 'image/png'
                elif self.path.endswith('.png'):
                    body, kind = b'', 'text/plain'
                else:
                    body, kind = (PAGE.format(port=owner.port) % self.path).encode(), 'text/html; charset=utf-8'
                self.send_response(200 if body else 404)
                self.send_header('Content-Type', kind)
                self.send_header('Content-Length', str(len(body)))
                self.end_headers()
                self.wfile.write(body)

            def log_message(self, *args):
                pass

        class Threaded(socketserver.ThreadingMixIn, http.server.HTTPServer):
            daemon_threads = True

            def handle_error(self, request, client_address):
                pass  # refused handshakes are expected

        self.server = Threaded(('127.0.0.1', 0), Handler)
        self.port = self.server.server_address[1]
        if certificate:
            context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
            context.load_cert_chain(*certificate)
            self.server.socket = context.wrap_socket(self.server.socket, server_side=True)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def paths(self):
        return [p for _, p in self.requests]

    def wait_for(self, path, seconds):
        end = time.time() + seconds
        while time.time() < end:
            if path in self.paths():
                return True
            time.sleep(0.25)
        return False

    def close(self):
        self.server.shutdown()
        self.server.server_close()


def favicon_path(url):
    """Where Termi-nous caches a page's favicon: FNV-1a of its address (as WcCore's FaviconFileName)."""
    h = 14695981039346656037
    for c in url.strip().encode():
        h = ((h ^ c) * 1099511628211) & 0xFFFFFFFFFFFFFFFF
    return os.path.join(os.environ['LOCALAPPDATA'], 'Termi-nous', 'WebConsoles', 'Favicons', '%016x.png' % h)


def tab_bar():
    found = []

    def each(h, _):
        buf = ctypes.create_unicode_buffer(64)
        user32.GetClassNameW(h, buf, 64)
        if buf.value == 'TermiNousTabBar' and user32.IsWindowVisible(h):
            found.append(h)
        return True

    user32.EnumWindows(ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.HWND, wintypes.LPARAM)(each), 0)
    return found[0] if found else None


def has_colour(data, w, h, colour, top=0, bottom=None):
    for y in range(top, bottom if bottom is not None else h):
        row = y * w * 4
        for x in range(w):
            i = row + x * 4
            if abs(data[i + 2] - colour[0]) < 12 and abs(data[i + 1] - colour[1]) < 12 and abs(data[i] - colour[2]) < 12:
                return True
    return False


def toolbar_has_warning(t):
    """Whether the toolbar (the top of the panel) has text in the warning colour."""
    w, h, data = t.screenshot()
    for y in range(min(h, 90)):
        for x in range(w):
            i = (y * w + x) * 4
            b, g, r = data[i], data[i + 1], data[i + 2]
            if abs(r - AMBER[0]) < 30 and abs(g - AMBER[1]) < 30 and abs(b - AMBER[2]) < 40:
                return True
    return False


def main():
    folder = tempfile.mkdtemp(prefix='tn-webconsoles-')
    server = Server(make_certificate(folder))
    port = server.port
    for name in ('console.localtest.me', 'other.localtest.me'):
        if socket.gethostbyname(name) != '127.0.0.1':
            print('%s must resolve to 127.0.0.1 for this test.' % name)
            return 1
    icons = os.path.dirname(favicon_path(''))
    icons_before = set(os.listdir(icons)) if os.path.isdir(icons) else set()
    failures = 0
    try:
        # 1. Off the local network, not allowed: refused.
        settings = {'webConsoles': [{'name': 'Strict', 'url': 'https://console.localtest.me:%d/index.html?strict' % port}]}
        with Live(tabs=[pane('plugin:webconsoles:page:Strict')], settings=settings, start_wait=4) as t:
            got = server.wait_for('/index.html?strict', 12)
            t.check(not got, 'a page off the local network whose certificate Windows does not trust is refused',
                    'requests: %s' % server.requests)
            t.shot('webconsoles-strict')
            failures += t.failures

        # 2. On the local network: accepted, no warning; its favicon saved and shown in the menu.
        lan_url = 'https://localhost:%d/index.html?lan' % port
        icon = favicon_path(lan_url)
        settings = {'webConsoles': [{'name': 'NAS', 'url': lan_url}],
                    'sectionOrder': ['Web Consoles', 'PowerShell', 'Command Prompt']}
        with Live(tabs=[pane('plugin:webconsoles:page:NAS')], settings=settings, start_wait=4) as t:
            got = server.wait_for('/index.html?lan', 15)
            t.check(got, "a page on the local network (localhost) loads despite its untrusted certificate",
                    'requests: %s' % server.requests)
            t.check(server.wait_for('/lan.png', 5), 'its image from 127.0.0.1 (local network) loads too',
                    'requests: %s' % server.requests)
            t.check('/other.png' not in server.paths(), 'its image from other.localtest.me is refused',
                    'requests: %s' % server.requests)
            t.check(not toolbar_has_warning(t), 'no certificate warning in the toolbar for the local network')
            t.shot('webconsoles-lan')
            end = time.time() + 10
            while time.time() < end and not os.path.exists(icon):
                time.sleep(0.25)
            saved = open(icon, 'rb').read() if os.path.exists(icon) else b''
            t.check(saved.startswith(b'\x89PNG'), "the page's favicon is saved as a PNG",
                    '%s; favicon asked for: %s' % (icon, '/favicon.png' in server.paths()))
            bar = tab_bar()
            t.check(bool(bar), 'the tab bar is there')
            if bar:
                scale = (user32.GetDpiForWindow(bar) or 96) / 96.0
                xy = (int(18 * scale) << 16) | int(110 * scale)  # within the first tab, past its shortcut badge
                user32.PostMessageW(bar, 0x0201, 1, xy)  # WM_LBUTTONDOWN on the first tab, Web Consoles
                user32.PostMessageW(bar, 0x0202, 0, xy)
                time.sleep(1.5)
                w, h, data = t.screenshot(whole_monitor=True)
                t.check(has_colour(data, w, h, MAGENTA), 'the favicon is shown in the Web Consoles menu')
                t.shot('webconsoles-menu', whole_monitor=True)
                user32.PostMessageW(t.hwnd, 0x0100, 0x1B, 0)  # Escape closes the menu
            failures += t.failures

        # 3. Off the local network, allowed by the page: accepted with a warning; other hosts still refused.
        before = len(server.requests)
        settings = {'webConsoles': [{'name': 'Trusting', 'url': 'https://console.localtest.me:%d/index.html?trusting'
                                     % port, 'acceptUntrustedCertificate': True}]}
        with Live(tabs=[pane('plugin:webconsoles:page:Trusting')], settings=settings, start_wait=4) as t:
            got = server.wait_for('/index.html?trusting', 15)
            t.check(got, "with acceptUntrustedCertificate, the page's own server's certificate is accepted",
                    'requests: %s' % server.requests)
            time.sleep(3)  # time for the page's images
            later = [p for _, p in server.requests[before:]]
            t.check('/other.png' not in later, 'an image from another host off the local network is still refused',
                    'requests: %s' % server.requests[before:])
            t.check(toolbar_has_warning(t), 'the toolbar says the untrusted certificate was accepted')
            t.shot('webconsoles-trusting')
            failures += t.failures
        # 4. Local network acceptance turned off: refused.
        settings = {'webConsoles': [{'name': 'Off', 'url': 'https://localhost:%d/index.html?off' % port}],
                    'webConsolesAcceptLocalNetworkCertificates': False}
        with Live(tabs=[pane('plugin:webconsoles:page:Off')], settings=settings, start_wait=4) as t:
            got = server.wait_for('/index.html?off', 12)
            t.check(not got, 'with local network acceptance turned off, the local page is refused',
                    'requests: %s' % server.requests)
            t.shot('webconsoles-off')
            failures += t.failures
        return failures
    finally:
        for name in (set(os.listdir(icons)) if os.path.isdir(icons) else set()) - icons_before:
            os.remove(os.path.join(icons, name))
        server.close()
        shutil.rmtree(folder, ignore_errors=True)


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
