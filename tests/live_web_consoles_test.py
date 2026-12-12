# Live test of the Web Consoles plugin in the running program (see live_harness.py). No keys are typed: each part
# starts Termi-nous with saved tabs, and the test's own web servers say which requests got through.
#   1. Moving over from Home Assistant: with only the old "homeAssistantDashboards" in settings.json and a tab saved
#      under the old plugin's name, the dashboard becomes a web console (written to "webConsoles", address built from
#      base + path), the "Web Consoles" section shows, and the saved tab opens the page.
#   2. A page on an https server whose certificate Windows doesn't trust (self-signed, made by this test) is refused
#      when the page doesn't allow it: the server never gets the request.
#   3. With "acceptUntrustedCertificate", the page loads and the toolbar says the certificate was accepted, but an
#      image the page loads from another host name on the same server is still refused.
#
#   python tests\live_web_consoles_test.py
import datetime
import http.server
import json
import os
import shutil
import socketserver
import ssl
import tempfile
import threading
import time

from cryptography import x509
from cryptography.hazmat.primitives import hashes, serialization
from cryptography.hazmat.primitives.asymmetric import ec
from cryptography.x509.oid import NameOID

from live_harness import Live, pane

PAGE = ('<!doctype html><title>Web console test</title><body style="background:#123;color:#eee;font:20px Segoe UI">'
        '<h1>Web console test page</h1><p>%s</p><img src="https://127.0.0.1:%d/other.png" alt="other host"></body>')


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
                body = (PAGE % (self.path, owner.port)).encode() if not self.path.endswith('.png') else b''
                self.send_response(200 if body else 404)
                self.send_header('Content-Type', 'text/html; charset=utf-8')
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


def settings_now(t):
    with open(t.settings_path, encoding='utf-8') as f:
        return json.load(f)


def main():
    folder = tempfile.mkdtemp(prefix='tn-webconsoles-')
    http_server = Server()
    https_server = Server(make_certificate(folder))
    failures = 0
    try:
        # 1. Moving over from Home Assistant.
        old = [{'name': 'Old dashboard', 'url': 'http://127.0.0.1:%d/' % http_server.port,
                'dashboardPath': '/lovelace/0', 'kioskMode': True}]
        settings = {'homeAssistantDashboards': old, 'webConsoles': None}
        with Live(tabs=[pane('plugin:homeassistant:dashboard:Old dashboard')], settings=settings, start_wait=4) as t:
            got = http_server.wait_for('/lovelace/0?kiosk', 15)
            t.check(got, 'the tab saved under the Home Assistant plugin opened the dashboard as a web console',
                    'requests: %s' % http_server.paths())
            pages = settings_now(t).get('webConsoles')
            t.check(pages == [{'name': 'Old dashboard', 'url': 'http://127.0.0.1:%d/lovelace/0?kiosk' %
                               http_server.port}],
                    'settings.json has the dashboard under "webConsoles", with path and kiosk in its address',
                    json.dumps(pages))
            t.shot('webconsoles-migrated')
            failures += t.failures

        page = 'https://localhost:%d/index.html' % https_server.port

        # 2. An untrusted certificate, not allowed: refused.
        settings = {'webConsoles': [{'name': 'Strict', 'url': page + '?strict'}]}
        with Live(tabs=[pane('plugin:webconsoles:page:Strict')], settings=settings, start_wait=4) as t:
            got = https_server.wait_for('/index.html?strict', 12)
            t.check(not got, 'a page whose certificate Windows does not trust is refused (no request reached it)',
                    'requests: %s' % https_server.paths())
            t.shot('webconsoles-strict')
            failures += t.failures

        # 3. Allowed: the page loads, the toolbar says so, another host name is still refused.
        settings = {'webConsoles': [{'name': 'Trusting', 'url': page + '?trusting',
                                     'acceptUntrustedCertificate': True}]}
        with Live(tabs=[pane('plugin:webconsoles:page:Trusting')], settings=settings, start_wait=4) as t:
            got = https_server.wait_for('/index.html?trusting', 15)
            t.check(got, "with acceptUntrustedCertificate, the page's own server's certificate is accepted",
                    'requests: %s' % https_server.paths())
            time.sleep(3)  # time for the page's image from 127.0.0.1
            t.check('/other.png' not in https_server.paths(),
                    'an image from another host name (127.0.0.1) on the same server is still refused',
                    'requests: %s' % https_server.requests)
            t.shot('webconsoles-trusting')
            failures += t.failures
        return failures
    finally:
        http_server.close()
        https_server.close()
        shutil.rmtree(folder, ignore_errors=True)


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
