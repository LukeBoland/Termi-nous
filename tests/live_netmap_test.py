# Live test of the Network Map in the running program (see live_harness.py), against stand-ins of its own on loopback:
# an SNMP agent (versions 2c and 3, written here apart from the plugin's own code), a UniFi Network controller and an
# Omada controller (https, with certificates that Windows doesn't trust).
#
#   by_hand     a device's kind set, one dragged, one dropped on another to connect them, all in settings.json; its open
#               ports in its menu, opened in Telnet and Web Consoles; the map the same after a restart
#   same_address  hosts of the lookup list at one address are one device, also in a map saved with a device for each; its
#               menu has all their ports, and opens each; one added by hand at that address is that device too
#   refreshing  the certificates are asked about, with nothing sent before that; what the switch and the controllers say
#               is on the map, and what was set by hand is still as it was; a controller whose certificate has changed gets
#               nothing; no secret is in settings.json or the error log
#   windows     devices added, edited, removed, hidden and arranged; a controller and an SNMP sign-in typed in; asking all
#               hosts; a port opened in FTP's window
#   copy_ip     Copy IP in the menu of a host known by address, by name, by a name that isn't found, and of a device without
#               an address; the clipboard is put back
#   names       a host known by name becomes one with the device at its address, also after a restart
#   version_2c  the same agent by community, one that has its VLANs in TP-Link's own tables, one it doesn't know, and nobody there
#
# Mouse and keys are posted to the map, not typed. The saved passwords it needs are made-up entries of Credential
# Manager, for this sign-in only and deleted afterwards.
#
#   python tests\live_netmap_test.py [by_hand|copy_ip|names|same_address|refreshing|windows|version_2c]
import ctypes
import hashlib
import hmac
import http.server
import json
import os
import random
import socket
import socketserver
import ssl
import struct
import sys
import tempfile
import threading
import time
from ctypes import wintypes

from cryptography.hazmat.primitives.ciphers import Cipher, algorithms
try:
    from cryptography.hazmat.decrepit.ciphers.modes import CFB
except ImportError:
    from cryptography.hazmat.primitives.ciphers.modes import CFB

from live_dialogs import children, class_of, click_button, dismiss_box, message_boxes, shot_window, text_of, wait_until
from live_editors_test import CREDENTIAL, advapi32, click, closed, fill, palette, refused, saved, window
from live_harness import CTRL, ERROR_LOG, SHIFT, Live, get_clipboard, hosts_of, pane, set_clipboard, user32
from live_help_test import helped
from live_inspector_more_test import menu_window
from live_scanner_test import HOSTS as FOUND, RANGE, STATUS as SCAN_STATUS, Plain, listview_rows, say_no
from live_web_consoles_test import Server, make_certificate

WM_KEYDOWN, WM_CONTEXTMENU, WM_MOUSEMOVE, WM_LBUTTONDOWN, WM_LBUTTONUP = 0x100, 0x7B, 0x200, 0x201, 0x202
VK_RETURN, VK_ESCAPE, VK_LEFT, VK_UP, VK_RIGHT, VK_DOWN, VK_HOME, VK_0, VK_P, VK_TAB = 0x0D, 0x1B, 0x25, 0x26, 0x27, 0x28, 0x24, 0x30, 0x50, 0x09
MN_GETHMENU, MF_BYPOSITION = 0x01E1, 0x400
REFRESH, ADD, ARRANGE, CONTROLLERS, SNMP, STATUS = 200, 201, 202, 204, 205, 206
TYPE, SPEED, PORT_HERE, PORT_THERE, VLAN = 304, 326, 327, 328, 329
NAME, ADDRESS, SECRET, VERSION, PORT, COMMUNITY, KIND, MAC = 305, 306, 309, 313, 314, 315, 324, 325
CB_SETCURSEL, CBN_SELCHANGE = 0x014E, 1
TAG = '%06x' % random.randrange(1 << 24)
SECRETS = {'unifi': 'unifi-key-' + TAG, 'omada': 'omada-secret-' + TAG, 'auth': 'auth-pass-' + TAG,
           'privacy': 'privacy-pass-' + TAG, 'community': 'community-' + TAG, 'wrong': 'other-' + TAG}
cred = lambda name: 'cred:tn-live-netmap-%s-%s' % (name, TAG)

user32.GetSubMenu.restype = wintypes.HMENU
user32.GetSubMenu.argtypes = [wintypes.HMENU, ctypes.c_int]
user32.GetMenuItemCount.argtypes = [wintypes.HMENU]
user32.GetMenuState.argtypes = [wintypes.HMENU, wintypes.UINT, wintypes.UINT]
user32.GetMenuStringW.argtypes = [wintypes.HMENU, wintypes.UINT, wintypes.LPWSTR, ctypes.c_int, wintypes.UINT]
user32.GetDpiForWindow.argtypes = [wintypes.HWND]
user32.IsIconic.argtypes = [wintypes.HWND]
user32.ShowWindow.argtypes = [wintypes.HWND, ctypes.c_int]
advapi32.CredDeleteW.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.DWORD]


# --- An SNMP agent

def tlv(tag, body):
    size = bytes([len(body)]) if len(body) < 128 else b'\x82' + struct.pack('>H', len(body))
    return bytes([tag]) + size + body


def number(n, tag=2):
    return tlv(tag, n.to_bytes(n.bit_length() // 8 + 1, 'big', signed=True))


def oid(numbers):
    out = bytes([numbers[0] * 40 + numbers[1]])
    for n in numbers[2:]:
        part = [n & 0x7F]
        while n > 0x7F:
            n >>= 7
            part.append(0x80 | n & 0x7F)
        out += bytes(reversed(part))
    return tlv(6, out)


def take(data):
    """The first element: its tag, what is in it, and what is after it."""
    size, at = data[1], 2
    if size & 0x80:
        at += size & 0x7F
        size = int.from_bytes(data[2:at], 'big')
    if at + size > len(data):
        raise ValueError('cut short')
    return data[0], data[at:at + size], data[at + size:]


def parts(data):
    out = []
    while data:
        tag, body, data = take(data)
        out.append((tag, body))
    return out


def read_oid(body):
    out, n = [body[0] // 40, body[0] % 40], 0
    for b in body[1:]:
        n = n << 7 | b & 0x7F
        if not b & 0x80:
            out.append(n)
            n = 0
    return tuple(out)


class Agent:
    """Answers get-next and get-bulk from `tree` (OID -> an element), by community or as an SNMPv3 user signing in with
    SHA-256 and AES-128. `heard`: the messages that came; `refused`: those with a wrong community or signature."""
    ENGINE = b'\x80\x00\x1f\x88\x04tn-live'

    def __init__(self, tree, address='127.0.0.1', port=0):
        self.tree = sorted(tree.items())
        self.socket = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)
        self.socket.bind((address, port))
        self.port = self.socket.getsockname()[1]
        self.heard, self.refused, self.boots, self.began = [], [], 7, time.time() - 5000
        self.auth, self.privacy = self.key(SECRETS['auth']), self.key(SECRETS['privacy'])[:16]
        threading.Thread(target=self.serve, daemon=True).start()

    def key(self, password):  # RFC 3414, A.2, with SHA-256
        text = password.encode()
        long = hashlib.sha256((text * (1048576 // len(text) + 1))[:1048576]).digest()
        return hashlib.sha256(long + self.ENGINE + long).digest()

    def serve(self):
        while True:
            try:
                data, who = self.socket.recvfrom(65535)
            except ConnectionResetError:
                continue
            except OSError:
                return
            self.heard.append(data)
            try:
                version = parts(take(data)[1])[0][1]
                answer = self.version3(data) if version == b'\x03' else self.version2(data)
            except (ValueError, IndexError) as e:
                print('the agent could not read a message: %r' % e, flush=True)
                continue
            if answer:
                self.socket.sendto(answer, who)

    def answer(self, tag, pdu):
        request, first, second, asked = parts(pdu)
        many = int.from_bytes(second[1], 'big') if tag == 0xA5 else 1
        out = b''
        for _, bind in parts(asked[1]):
            after = read_oid(parts(bind)[0][1])
            more = [(o, v) for o, v in self.tree if o > after][:min(many, 12)]
            for o, v in more:
                out += tlv(0x30, oid(o) + v)
            if len(more) < min(many, 12):
                out += tlv(0x30, oid(more[-1][0] if more else after) + b'\x82\0')  # the end
        return tlv(0xA2, tlv(2, request[1]) + number(0) + number(0) + tlv(0x30, out))

    def version2(self, data):
        _, community, pdu = parts(take(data)[1])
        if community[1] != SECRETS['community'].encode():
            self.refused.append(data)
            return None  # silently, as agents do
        return tlv(0x30, number(1) + tlv(4, community[1]) + self.answer(*pdu))

    def message3(self, message_id, flags, user, scoped, salt=b''):
        clock = int(time.time() - self.began)
        signature = bytes(24) if flags & 1 else b''
        build = lambda s: tlv(0x30, number(3) + tlv(0x30, tlv(2, message_id) + number(65507) + tlv(4, bytes([flags])) + number(3)) +
                              tlv(4, tlv(0x30, tlv(4, self.ENGINE) + number(self.boots) + number(clock) + tlv(4, user) + tlv(4, s) +
                                         tlv(4, salt))) + scoped(clock))
        whole = build(signature)
        return build(hmac.new(self.auth, whole, hashlib.sha256).digest()[:24]) if flags & 1 else whole

    def crypt(self, clock, boots, salt, data, back):
        cipher = Cipher(algorithms.AES(self.privacy), CFB(struct.pack('>II', boots, clock) + salt))
        c = cipher.decryptor() if back else cipher.encryptor()
        return c.update(data) + c.finalize()

    def version3(self, data):
        _, header, security, scoped = parts(take(data)[1])
        message_id, _, flags, _ = [b for _, b in parts(header[1])]
        engine, boots, clock, user, signature, salt = [b for _, b in parts(take(security[1])[1])]
        flags = flags[0]

        def report(which):  # one of the usmStats counters
            count = tlv(0x30, tlv(0x30, oid((1, 3, 6, 1, 6, 3, 15, 1, 1, which, 0)) + number(1, 0x41)))
            pdu = tlv(0xA8, number(0) + number(0) + number(0) + count)
            return self.message3(message_id, 0, user, lambda _: tlv(0x30, tlv(4, self.ENGINE) + tlv(4, b'') + pdu))
        if engine != self.ENGINE:
            return report(4)
        if user != b'reader':
            return report(3)
        unsigned = data.replace(signature, bytes(24), 1) if len(signature) == 24 else b''
        if not unsigned or not hmac.compare_digest(hmac.new(self.auth, unsigned, hashlib.sha256).digest()[:24], signature):
            self.refused.append(data)
            return report(5)
        plain = self.crypt(int.from_bytes(clock, 'big'), int.from_bytes(boots, 'big'), salt, scoped[1], True)
        try:
            pdu = parts(take(plain)[1])[2]
        except (ValueError, IndexError):
            return report(6)
        answer = tlv(0x30, tlv(4, self.ENGINE) + tlv(4, b'') + self.answer(*pdu))
        salt = os.urandom(8)
        return self.message3(message_id, 3, user, lambda now: tlv(4, self.crypt(now, self.boots, salt, answer, False)), salt)

    def close(self):
        self.socket.close()


def switch_tree():
    """A switch with an access point named by LLDP on its first port, and the computer "nas" alone on its second."""
    text = lambda s: tlv(4, s if isinstance(s, bytes) else s.encode())
    mac = lambda n: bytes([2, 0, 0, 0, 0, n])
    lldp = (1, 0, 8802, 1, 1, 2, 1, 4, 1, 1)
    vlans = (1, 3, 6, 1, 2, 1, 17, 7, 1, 4)
    return {
        # Its first port sends VLANs 20 and 30 on with their tags; its second is in VLAN 20 alone.
        vlans + (5, 1, 1, 1): number(1, 0x42), vlans + (5, 1, 1, 2): number(20, 0x42),
        vlans + (2, 1, 4, 0, 1): text(b'\x80'), vlans + (2, 1, 4, 0, 20): text(b'\xC0'), vlans + (2, 1, 4, 0, 30): text(b'\x80'),
        vlans + (2, 1, 5, 0, 1): text(b'\x80'), vlans + (2, 1, 5, 0, 20): text(b'\x40'), vlans + (2, 1, 5, 0, 30): text(b'\x00'),
        (1, 3, 6, 1, 2, 1, 1, 1, 0): text('JetStream 8-Port Gigabit Switch'), (1, 3, 6, 1, 2, 1, 1, 5, 0): text('sw-rack'),
        (1, 3, 6, 1, 2, 1, 31, 1, 1, 1, 1, 101): text('gi1'), (1, 3, 6, 1, 2, 1, 31, 1, 1, 1, 1, 102): text('gi2'),
        (1, 3, 6, 1, 2, 1, 17, 1, 4, 1, 2, 1): number(101), (1, 3, 6, 1, 2, 1, 17, 1, 4, 1, 2, 2): number(102),
        (1, 3, 6, 1, 2, 1, 17, 4, 3, 1, 2) + tuple(mac(0x10)): number(2),
        (1, 3, 6, 1, 2, 1, 4, 22, 1, 2, 1, 127, 0, 0, 1): text(mac(0x10)),
        (1, 0, 8802, 1, 1, 2, 1, 3, 2, 0): text(mac(2)),
        (1, 0, 8802, 1, 1, 2, 1, 3, 7, 1, 4, 1): text('gi1'),
        # Its first port: 10 Gbps (ifHighSpeed) over 10GBASE-SR (LLDP's MAU type 36), to port "eth0" of the access point.
        (1, 3, 6, 1, 2, 1, 2, 2, 1, 3, 101): number(6), (1, 3, 6, 1, 2, 1, 2, 2, 1, 3, 102): number(6),
        (1, 3, 6, 1, 2, 1, 31, 1, 1, 1, 15, 101): number(10000, 0x42), (1, 3, 6, 1, 2, 1, 2, 2, 1, 5, 102): number(100000000, 0x42),
        (1, 0, 8802, 1, 1, 2, 1, 5, 4623, 1, 2, 1, 1, 4, 1): number(36),
        lldp + (6, 0, 1, 1): number(5), lldp + (7, 0, 1, 1): text('eth0'),
        lldp + (5, 0, 1, 1): text(mac(3)), lldp + (9, 0, 1, 1): text('ap-hall'), lldp + (12, 0, 1, 1): text(b'\x30'),
    }


# --- The controllers

class Controller:
    """An https server that answers from `pages` (path with its query -> an object) to those with `key` in a header.
    `requests`: every one that came, with its headers and body."""

    def __init__(self, certificate, pages, allowed, port=0):
        self.requests = []
        owner = self

        class Handler(http.server.BaseHTTPRequestHandler):
            protocol_version = 'HTTP/1.1'

            def do_GET(self):
                body = self.rfile.read(int(self.headers.get('Content-Length') or 0))
                owner.requests.append((self.command, self.path, dict(self.headers), body))
                status, answer = 200, pages.get(self.path)
                if answer is None:
                    status, answer = 404, {}
                elif not allowed(self.path, self.headers, body):
                    status, answer = 401, {}
                data = json.dumps(answer).encode()
                self.send_response(status)
                self.send_header('Content-Type', 'application/json')
                self.send_header('Content-Length', str(len(data)))
                self.end_headers()
                self.wfile.write(data)
            do_POST = do_GET

            def log_message(self, *args):
                pass

        class Threaded(socketserver.ThreadingMixIn, http.server.HTTPServer):
            daemon_threads = True

            def handle_error(self, request, client_address):
                pass  # refused handshakes are expected

        self.server = Threaded(('127.0.0.1', port), Handler)
        self.port = self.server.server_address[1]
        context = ssl.SSLContext(ssl.PROTOCOL_TLS_SERVER)
        context.load_cert_chain(*certificate)
        self.server.socket = context.wrap_socket(self.server.socket, server_side=True, do_handshake_on_connect=False)
        threading.Thread(target=self.server.serve_forever, daemon=True).start()

    def close(self):
        self.server.shutdown()
        self.server.server_close()


def unifi(certificate, port=0):
    base = '/proxy/network/integration/v1/sites'
    listed = lambda *data: {'offset': 0, 'limit': 200, 'count': len(data), 'totalCount': len(data), 'data': list(data)}
    pages = {
        base + '?offset=0&limit=200': listed({'id': 'site-1', 'name': 'Default'}),
        base + '/site-1/devices?offset=0&limit=200': listed(
            {'id': 'gw', 'macAddress': '02:00:00:00:00:01', 'ipAddress': '192.0.2.1', 'name': 'Gateway', 'model': 'UDM Pro', 'features': ['switching']},
            {'id': 'sw', 'macAddress': '02:00:00:00:00:02', 'ipAddress': '127.0.0.2', 'name': 'Rack switch', 'model': 'USW', 'features': ['switching']}),
        base + '/site-1/devices/gw': {'id': 'gw'},
        base + '/site-1/devices/sw': {'id': 'sw', 'uplink': {'deviceId': 'gw'}, 'interfaces': {'ports': [
            {'idx': 7, 'state': 'DOWN', 'connector': 'RJ45'}, {'idx': 8, 'state': 'UP', 'connector': 'RJ45', 'speedMbps': 2500}]}},
        base + '/site-1/clients?offset=0&limit=200': listed(
            {'id': 'c1', 'type': 'WIRELESS', 'name': 'iPhone', 'ipAddress': '192.0.2.50', 'macAddress': '02:00:00:00:00:50', 'uplinkDeviceId': 'gw'}),
    }
    return Controller(certificate, pages, lambda path, headers, body: headers.get('X-API-KEY') == SECRETS['unifi'], port)


def omada(certificate):
    base = '/openapi/v1/abc123/sites'
    listed = lambda *data: {'errorCode': 0, 'msg': '', 'result': {'totalRows': len(data), 'currentPage': 1, 'currentSize': len(data), 'data': list(data)}}
    token = '/openapi/authorize/token?grant_type=client_credentials'
    pages = {
        token: {'errorCode': 0, 'result': {'accessToken': 'AT-' + TAG, 'expiresIn': 7200}},
        base + '?page=1&pageSize=100': listed({'siteId': 's1', 'name': 'Shop'}),
        base + '/s1/devices?page=1&pageSize=100': listed(
            {'mac': '02-00-00-00-00-20', 'name': 'Shop switch', 'type': 'switch', 'model': 'SG2008', 'ip': '192.0.2.20'},
            {'mac': '02-00-00-00-00-21', 'name': 'Shop EAP', 'type': 'ap', 'model': 'EAP650', 'ip': '192.0.2.21',
             'uplinkDeviceMac': '02-00-00-00-00-20', 'uplinkDevicePort': '3'},
            {'mac': '02-00-00-00-00-23', 'name': 'Shop attic', 'type': 'ap', 'model': 'EAP610', 'ip': '192.0.2.23'}),
        # What neither the list nor uplink-info has is asked of the access point itself.
        base + '/s1/aps/02-00-00-00-00-23/wired-uplink': {'errorCode': 0, 'result': {'wiredUplink': {
            'uplinkMac': '02-00-00-00-00-20', 'uplinkPort': '4', 'rate': '1000', 'portType': 0}}},
        base + '/s1/devices/uplink-info': {'errorCode': 0, 'result': [{'deviceMac': '02-00-00-00-00-21', 'uplinkDeviceMac': '02-00-00-00-00-20',
                                                                       'uplinkDevicePort': 3, 'linkSpeed': 3}]},
        base + '/s1/clients?page=1&pageSize=100': listed(
            {'mac': '02-00-00-00-00-24', 'name': 'scale', 'ip': '192.0.2.24', 'connectDevType': 'switch', 'switchMac': '02-00-00-00-00-20', 'port': 8, 'networkName': 'Tills'},
            {'mac': '02-00-00-00-00-22', 'name': 'till', 'ip': '192.0.2.22', 'connectDevType': 'switch', 'switchMac': '02-00-00-00-00-20', 'port': 7, 'vid': 30}),
    }

    # VLANs that the lists don't say: from the networks and what the ports carry.
    pages[base + '/s1/lan-networks?page=1&pageSize=100'] = listed({'id': 'n1', 'name': 'LAN', 'vlan': 1}, {'id': 'n2', 'name': 'Tills', 'vlan': 30})
    pages[base + '/s1/switches/ports/overview?page=1&pageSize=100'] = listed(
        {'switchMac': '02-00-00-00-00-20', 'port': 3, 'nativeNetworkId': 'n1', 'networkMode': 0, 'networkTagsSetting': 0},
        {'switchMac': '02-00-00-00-00-20', 'port': 4, 'nativeNetworkId': 'n1', 'networkMode': 1})

    def allowed(path, headers, body):
        if path == token:
            return json.loads(body) == {'omadacId': 'abc123', 'client_id': 'client-1', 'client_secret': SECRETS['omada']}
        return headers.get('Authorization') == 'AccessToken=AT-' + TAG
    return Controller(certificate, pages, allowed)


# --- Driving the map

def canvas_of(t, seconds=15.0):
    if user32.IsIconic(t.hwnd):  # as Show desktop does, when the PC is used during the test
        print('the panel was minimized, and is restored', flush=True)
        user32.ShowWindow(t.hwnd, 4)  # SW_SHOWNOACTIVATE
    canvas = wait_until(lambda: next((h for h in children(t.hwnd) if class_of(h) == 'TermiNousNetworkMapCanvas'
                                      and user32.IsWindowVisible(h)), None), seconds)
    if not canvas:
        print('no map: window %s, minimized %s, exit code %s' % (t.hwnd, user32.IsIconic(t.hwnd), t.proc.poll()), flush=True)
        t.shot('netmap-missing')
    return canvas


def open_map(t):
    palette(t, 'Network Map')
    canvas = canvas_of(t, 5.0)
    if not canvas:  # the real keyboard, used at that moment, takes the chord's modifiers away
        print('the palette is opened again', flush=True)
        t.press(VK_ESCAPE)
        palette(t, 'Network Map')
        canvas = canvas_of(t)
    if not t.check(bool(canvas), 'Network Map opens in a tab'):
        raise RuntimeError('there is no map to test')
    return canvas


def button(canvas, id_):
    click(user32.GetParent(canvas), id_)


def status(canvas):
    return text_of(user32.GetDlgItem(user32.GetParent(canvas), STATUS))


def key(canvas, vk, wait=0.15):
    user32.PostMessageW(canvas, WM_KEYDOWN, vk, 0)
    time.sleep(wait)


def the_map(t):
    return saved(t, 'networkMap') or {}


def device(t, name):
    return next((d for d in the_map(t).get('devices', []) if name in (d.get('lookup'), d.get('name'))), {})


def links(t):
    """What is connected, by names, each pair in the order of the alphabet, with the port and whether it is wireless."""
    m = the_map(t)
    names = {d['id']: d.get('lookup') or d.get('name') for d in m.get('devices', [])}
    return {tuple(sorted((names[l['from']], names[l['to']]))): (l.get('port', ''), l.get('type') == 'wireless') for l in m.get('links', [])}


def select(canvas, name):
    """Goes through the devices with the arrow keys until `name` is the one selected."""
    key(canvas, VK_HOME)
    for vk in [None] + [VK_RIGHT] * 6 + [VK_DOWN] + [VK_LEFT] * 6 + [VK_DOWN] + [VK_RIGHT] * 6 + [VK_UP] * 3:
        if vk:
            key(canvas, vk, 0.05)
        if wait_until(lambda: text_of(canvas).startswith(name + ','), 0.1, 0.02):
            return True
    return False


def point(t, canvas, name):
    """Where a device is on the canvas, in its pixels, when all of the map is shown."""
    key(canvas, VK_0, 0.4)
    shown = [d for d in the_map(t)['devices'] if not d.get('hidden')]
    r = wintypes.RECT()
    user32.GetClientRect(canvas, ctypes.byref(r))
    scale = user32.GetDpiForWindow(canvas) / 96
    w, h = r.right / scale, r.bottom / scale
    wider = lambda d: 39 if d.get('kind') == 'switch' else 0  # one with 8 ports
    xs, ys = [d['x'] + side * wider(d) for d in shown for side in (-1, 1)], [d['y'] for d in shown]
    zoom = min(1, w / (max(xs) - min(xs) + 150), h / (max(ys) - min(ys) + 120))
    d = device(t, name)
    return (int(((d['x'] - (min(xs) + max(xs)) / 2) * zoom + w / 2) * scale), int(((d['y'] - (min(ys) + max(ys)) / 2) * zoom + h / 2) * scale)), zoom * scale


def drag(canvas, start, end, shot=None):
    at = lambda p: (p[1] & 0xFFFF) << 16 | p[0] & 0xFFFF
    user32.PostMessageW(canvas, WM_LBUTTONDOWN, 1, at(start))
    for i in range(1, 11):
        user32.PostMessageW(canvas, WM_MOUSEMOVE, 1, at((start[0] + (end[0] - start[0]) * i // 10, start[1] + (end[1] - start[1]) * i // 10)))
        time.sleep(0.02)
    if shot:
        shot()
    user32.PostMessageW(canvas, WM_MOUSEMOVE, 0, at((5, 5)))  # the real mouse passing over: no button down, so no part of it
    user32.PostMessageW(canvas, WM_LBUTTONUP, 0, at(end))
    time.sleep(0.8)  # and saved


def labels(menu):
    out = []
    for i in range(user32.GetMenuItemCount(menu)):
        buf = ctypes.create_unicode_buffer(256)
        user32.GetMenuStringW(menu, i, buf, 256, MF_BYPOSITION)
        out.append(buf.value)
    return out


def menu(canvas, path, shot=None, at=None):
    """Opens the menu of what is selected (or at a point of the canvas) and chooses `path` ('Kind', 'Router') with the
    keyboard. Gives its labels, with the submenus' under theirs."""
    if at:
        p = wintypes.POINT(*at)
        user32.ClientToScreen(canvas, ctypes.byref(p))
        user32.PostMessageW(canvas, WM_CONTEXTMENU, canvas, (p.y & 0xFFFF) << 16 | p.x & 0xFFFF)
    else:
        user32.PostMessageW(canvas, WM_CONTEXTMENU, canvas, -1)
    popup = wait_until(menu_window, 12.0, 0.05)
    if not popup:
        return {}
    time.sleep(0.3)
    if shot:
        shot(popup)
    handle = user32.SendMessageW(popup, MN_GETHMENU, 0, 0)
    found = {}
    for i, label in enumerate(labels(handle)):
        sub = user32.GetSubMenu(handle, i)
        found[label] = labels(sub) if sub else None
    now = handle
    for step, wanted in enumerate(path):
        items = labels(now)
        match = next((i for i, l in enumerate(items) if l.startswith(wanted)), None)
        if match is None:
            for _ in range(step + 1):
                user32.PostMessageW(popup, WM_KEYDOWN, VK_ESCAPE, 0)
            wait_until(lambda: not menu_window(), 3.0)
            return found
        # Lines are passed over by the keys. A submenu opens on its first item.
        downs = sum(1 for l in items[:match + 1] if l) - (1 if step else 0)
        for _ in range(downs):
            user32.PostMessageW(popup, WM_KEYDOWN, VK_DOWN, 0)
            time.sleep(0.03)
        sub = user32.GetSubMenu(now, match)
        user32.PostMessageW(popup, WM_KEYDOWN, VK_RIGHT if sub else VK_RETURN, 0)
        time.sleep(0.4)
        now = sub
    if not path:
        user32.PostMessageW(popup, WM_KEYDOWN, VK_ESCAPE, 0)
    wait_until(lambda: not menu_window(), 3.0)
    time.sleep(0.2)
    return found


def refresh(t, canvas, seconds=25.0):
    button(canvas, REFRESH)
    wait_until(lambda: status(canvas).startswith('Asking'), 2.0, 0.02)
    return wait_until(lambda: not status(canvas).startswith('Asking') or message_boxes(t.proc.pid, 'Network Map: Certificate Not Trusted'), seconds)


# --- The tests

HOSTS = [{'name': 'nas', 'host': '127.0.0.1'}, {'name': 'rack', 'host': '127.0.0.2'}, {'name': 'printer', 'host': '127.0.0.3'}]


GW_HWNDPREV = 3
user32.GetWindow.restype = wintypes.HWND
user32.GetWindow.argtypes = [wintypes.HWND, wintypes.UINT]


def in_front(one, other):
    h = user32.GetWindow(other, GW_HWNDPREV)
    while h and h != one:
        h = user32.GetWindow(h, GW_HWNDPREV)
    return bool(h)


def by_hand():
    telnet, page = Plain(), Server()
    services = [{'port': telnet.port, 'name': 'Console', 'plugin': 'telnet'}, {'port': page.port, 'name': 'Its page', 'plugin': 'webconsoles'}]
    base = {'hostLookup': HOSTS, 'telnetHosts': [], 'webConsoles': [], 'portServices': services, 'disabledPlugins': [], 'networkMap': None}
    with Live(tabs=[pane('Command Prompt')], start_wait=5, settings=base) as t:
        canvas = open_map(t)
        t.check(wait_until(lambda: text_of(canvas) == 'Network map, 3 devices', 4.0), 'the hosts of the lookup list are on it', text_of(canvas))
        t.check(wait_until(lambda: len((saved(t, 'networkMap') or {}).get('devices', [])) == 3, 4.0), 'and saved, without a change by hand')
        t.check(select(canvas, 'nas'), 'the arrow keys go to a device', text_of(canvas))
        shown = menu(canvas, ['Kind', 'Storage'], shot=lambda _: t.shot('netmap-menu'))
        t.check('Kind' in shown and 'Printer' in (shown['Kind'] or []), 'its menu has the kinds', repr(list(shown)))
        t.check(wait_until(lambda: device(t, 'nas').get('kind') == 'storage', 4.0), 'the kind chosen is saved', repr(device(t, 'nas')))
        t.check('Storage' in text_of(canvas), 'and said', text_of(canvas))

        # A device dragged is where it was let go.
        was = device(t, 'printer')
        start, zoom = point(t, canvas, 'printer')
        drag(canvas, start, (start[0] + int(60 * zoom), start[1] + int(150 * zoom)))
        now = device(t, 'printer')
        t.check(abs(now['x'] - was['x'] - 60) <= 3 and abs(now['y'] - was['y'] - 150) <= 3 and now.get('placed'), 'a device is dragged', repr((was, now)))
        # One dropped on another is connected to it, and goes back.
        was = device(t, 'nas')
        drag(canvas, point(t, canvas, 'nas')[0], point(t, canvas, 'rack')[0], shot=lambda: t.shot('netmap-connecting'))
        now = device(t, 'nas')
        t.check(links(t) == {('nas', 'rack'): ('', False)}, 'one dropped on another is connected to it', repr(links(t)))
        t.check((now['x'], now['y'], now.get('placed')) == (was['x'], was['y'], was.get('placed')), 'and is where it was', repr((was, now)))
        # Connect to..., with the keyboard.
        t.check(select(canvas, 'printer'), 'the printer is selected', text_of(canvas))
        menu(canvas, ['Connect to...'])
        t.check('Choose what printer is connected to' in status(canvas), 'the status line says what to do', status(canvas))
        user32.PostMessageW(canvas, WM_LBUTTONDOWN, 1, (lambda p: p[1] << 16 | p[0])(point(t, canvas, 'rack')[0]))
        t.check(wait_until(lambda: ('printer', 'rack') in links(t), 4.0), 'and it is connected', repr(links(t)))
        menu(canvas, ['Disconnect from', 'printer'])
        t.check(wait_until(lambda: ('printer', 'rack') not in links(t), 4.0), 'and taken away again', repr(links(t)))

        # Its open ports, each in its plugin's tab.
        t.check(select(canvas, 'nas'), 'the nas is selected', text_of(canvas))
        t.shot('netmap-by-hand')
        shown = menu(canvas, [], at=point(t, canvas, 'nas')[0])
        telnet_item, web_item = 'Open in Telnet: port %d Console' % telnet.port, 'Open in Web Consoles: port %d Its page' % page.port
        t.check(telnet_item in shown and web_item in shown, 'its open ports are in its menu', repr(list(shown)))
        t.check('Telnet, port %d' % telnet.port in (shown.get('Open with') or []), 'and Open with has the others', repr(shown.get('Open with')))
        before = len(telnet.greeted)
        menu(canvas, [telnet_item])
        t.check(wait_until(lambda: len(telnet.greeted) > before, 8.0), 'the port is opened in Telnet')
        kept = lambda: (saved(t, 'hostLookup') or [{}])[0].get('plugins', {})
        t.check('telnet' in kept(), 'and the host saved for it', repr(kept()))
        # Termi-nous's shortcuts work while the map, or one of its buttons, has the keyboard.
        t.give_back_foreground()
        canvas = open_map(t)
        for what, to in (('the map', canvas), ('a button of the map', user32.GetDlgItem(user32.GetParent(canvas), REFRESH))):
            t.give_back_foreground()
            t.press(VK_P, CTRL + SHIFT, 0.5, to=to)
            t.check(wait_until(lambda: not user32.IsWindowVisible(canvas), 3.0), 'Ctrl+Shift+P opens the palette from ' + what)
            t.give_back_foreground()
            t.press(VK_ESCAPE)
            t.check(wait_until(lambda: user32.IsWindowVisible(canvas), 3.0), 'and Esc closes it')
        # Also while the map is popped out, with another tab in view.
        outer = user32.GetParent(canvas)
        inside = lambda: user32.IsChild(t.hwnd, outer)
        t.give_back_foreground()
        palette(t, 'Pop Out or Put Back')
        if t.check(wait_until(lambda: not inside(), 5.0), 'the map is popped out'):
            t.give_back_foreground()
            shot_window('netmap-popped-out', outer)
            t.press(VK_TAB, CTRL, 0.8)
            for what, to in (('the map', canvas), ('a button of the map', user32.GetDlgItem(outer, REFRESH))):
                t.press(VK_P, CTRL + SHIFT, 0.8, to=to)
                t.shot('netmap-popped-out-palette', whole_monitor=True)
                t.check(in_front(t.hwnd, outer), 'the palette is in front of the popped-out map', 'owner %s' % user32.GetWindow(outer, 4))
                t.give_back_foreground()
                t.press(VK_ESCAPE)
                t.check(wait_until(lambda: in_front(outer, t.hwnd), 3.0) and not inside(), 'and Esc goes back to the map, still popped out')
                t.shot('netmap-popped-out-esc', whole_monitor=True)
                t.press(VK_P, CTRL + SHIFT, 0.8, to=to)
                t.give_back_foreground()
                t.send_text('Pop Out or Put Back')
                time.sleep(0.4)
                t.press(VK_RETURN, wait=1.0)
                t.check(wait_until(inside, 5.0), 'Ctrl+Shift+P opens the palette from %s popped out, and it acts on the map' % what)
                t.give_back_foreground()
                if to == canvas:
                    palette(t, 'Pop Out or Put Back')
                    t.check(wait_until(lambda: not inside(), 5.0), 'and it is popped out again')
                    t.give_back_foreground()
        t.check(wait_until(lambda: user32.IsWindowVisible(canvas), 3.0), 'the map is back in its pane')
        t.give_back_foreground()
        # Port Scan... scans that one computer in the Network Scanner.
        t.check(select(canvas, 'nas'), 'the nas is selected for a port scan', text_of(canvas))
        menu(canvas, ['Port Scan...'])
        # Not the box about new ports, which has the same title and may be up already.
        scanner = wait_until(lambda: next((b[0] for b in message_boxes(t.proc.pid, 'Network Scanner') if user32.GetDlgItem(b[0], FOUND)), None), 8.0)
        if t.check(bool(scanner), 'Port Scan... opens the Network Scanner'):
            said = lambda: text_of(user32.GetDlgItem(scanner, SCAN_STATUS))
            t.check(wait_until(lambda: said().startswith('Finished:'), 30.0), 'which scans', said())
            rows = listview_rows(user32.GetDlgItem(scanner, FOUND), t.proc.pid, 3)
            t.check(len(rows) == 1 and '127.0.0.1' in rows[0][0] and str(telnet.port) in rows[0][2], 'that one computer', repr(rows))
            t.shot('netmap-port-scan', whole_monitor=True)
            say_no(t, scanner)
            user32.PostMessageW(scanner, 0x0010, 0, 0)  # WM_CLOSE
            t.check(closed(scanner), 'and closes')
        # Opening a port brings Termi-nous to the front, which Windows allows once nobody used the PC for 200 s.
        t.give_back_foreground()
        again = open_map(t)
        t.give_back_foreground()
        t.check(again == canvas or bool(again), 'the map is there again')
        asked = len(page.requests)
        t.check(select(again, 'nas'), 'the nas is selected again', text_of(again))
        menu(again, [web_item])
        t.check(wait_until(lambda: any(p == '/' for p in page.paths()[asked:]), 25.0), 'the page is opened in Web Consoles', repr(page.requests))
        looked = device(t, 'nas')
        t.check({telnet.port, page.port} <= {p['port'] if isinstance(p, dict) else p for p in looked.get('ports', [])} and looked.get('portsAt'),
                'the ports found are saved', repr(looked))
        before_restart, before_links = the_map(t), links(t)
        base['hostLookup'] = saved(t, 'hostLookup')
        base['networkMap'] = before_restart
        base['disabledPlugins'] = ['scanner']
    failures = t.failures
    if failures:
        page.close()
        return failures
    with Live(tabs=[pane('Network Map')], start_wait=5, settings=base) as t:
        canvas = canvas_of(t)
        if t.check(bool(canvas), 'after a restart, the tab is there again'):
            t.check(select(canvas, 'nas') and text_of(canvas).startswith('nas, Storage (NAS), 127.0.0.1, ports ') and '; connected to rack' in text_of(canvas), 'with its kind and connection', text_of(canvas))
            drag(canvas, point(t, canvas, 'printer')[0], tuple(c + 40 for c in point(t, canvas, 'printer')[0]))
            for name in ('nas', 'rack'):
                old = next(d for d in before_restart['devices'] if d.get('lookup') == name)
                t.check((device(t, name)['x'], device(t, name)['y']) == (old['x'], old['y']), '%s is where it was' % name, repr((old, device(t, name))))
            t.check(links(t) == before_links, 'the connections too', repr(links(t)))
            shown = menu(canvas, [], at=point(t, canvas, 'nas')[0])
            t.check(telnet_item in shown and web_item in shown and any(s.startswith('Look for open ports again (last ') for s in shown),
                    'and the ports found, with when that was', repr(list(shown)))
            t.check('Port Scan...' not in shown, 'without Port Scan... while the Network Scanner is turned off', repr(list(shown)))
            t.check(device(t, 'nas').get('portsAt') == looked['portsAt'], 'without looking again', repr(device(t, 'nas')))
    page.close()
    return failures + t.failures


def copy_ip():
    before = get_clipboard()
    if before is None and user32.CountClipboardFormats():
        print('NOT CHECKED: the clipboard has something other than text, which could not be put back')
        return 0
    hosts = [{'name': 'nas', 'host': '127.0.0.4'}, {'name': 'by name', 'host': 'localhost'}, {'name': 'lost', 'host': 'nowhere.invalid'},
             {'name': 'six', 'host': '::1'}]
    network = {'devices': [{'id': 1, 'name': 'bare', 'x': 0, 'y': 0, 'byHand': True}]}
    try:
        with Live(tabs=[pane('Network Map')], start_wait=5, settings={'hostLookup': hosts, 'networkMap': network, 'disabledPlugins': []}) as t:
            canvas = canvas_of(t)
            if not t.check(bool(canvas), 'the map is there'):
                return t.failures
            for name, copied, says in (('nas', '127.0.0.4', 'Copied 127.0.0.4'), ('by name', '127.0.0.1', 'Copied 127.0.0.1'), ('six', '::1', 'Copied ::1'),
                                       ('lost', 'untouched', 'No IP address was found for nowhere.invalid')):
                set_clipboard('untouched')
                t.check(select(canvas, name), name + ' is selected', text_of(canvas))
                shown = menu(canvas, ['Copy IP'], shot=lambda _: t.shot('netmap-copy-ip') if name == 'nas' else None)
                t.check('Copy IP' in shown, 'its menu has Copy IP', repr(list(shown)))
                t.check(wait_until(lambda: status(canvas).startswith(says), 6.0), 'the status line says what was done', status(canvas))
                t.check(get_clipboard() == copied, 'the clipboard has ' + copied, repr(get_clipboard()))
            t.check(select(canvas, 'bare'), 'the device without an address is selected', text_of(canvas))
            shown = menu(canvas, [])
            t.check('Copy IP (not known)' in shown, 'its menu says that its address is not known', repr(list(shown)))
        return t.failures
    finally:
        print('clipboard put back: %s' % set_clipboard(before))


def names():
    """A host known by name is one device with what is at its address, with no refresh, and again after a restart."""
    network = {'devices': [{'id': 1, 'name': 'found', 'host': '127.0.0.1', 'mac': '02:00:00:00:00:09', 'x': 0, 'y': 0, 'byHand': True},
                           {'id': 2, 'name': 'core', 'host': '127.0.0.8', 'kind': 'switch', 'x': 0, 'y': -200, 'byHand': True}],
               'links': [{'from': 2, 'to': 1, 'port': 'port 5'}]}
    settings = {'hostLookup': [{'name': 'tower', 'host': 'localhost'}, {'name': 'lost', 'host': 'nowhere.invalid'}], 'networkMap': network, 'disabledPlugins': []}
    failures = 0
    for again in (False, True):
        with Live(tabs=[pane('Network Map')], start_wait=5, settings=settings) as t:
            canvas = canvas_of(t)
            t.check(wait_until(lambda: text_of(canvas).startswith('Network map, 3 devices'), 10.0), 'the host known by name and the device at its address are one' + (' after a restart' if again else ''), text_of(canvas))
            t.check(select(canvas, 'tower') and 'connected to core' in text_of(canvas), 'with its connection', text_of(canvas))
            t.check(wait_until(lambda: len(the_map(t).get('devices', [])) == 3 and ('core', 'tower') in links(t), 4.0), 'and saved so', repr(the_map(t)))
            t.check(device(t, 'tower').get('mac') == '02:00:00:00:00:09', 'and its MAC address', repr(device(t, 'tower')))
            settings = {**settings, 'networkMap': the_map(t), 'hostLookup': saved(t, 'hostLookup')}
            if again:
                button(canvas, ADD)
                d = window('Add Device')
                if t.check(bool(d), 'Add Device opens'):
                    fill(d, NAME, 'Mine')
                    fill(d, ADDRESS, 'LOCALHOST.')
                    click(d, 1)
                    closed(d)
                t.check(wait_until(lambda: len(the_map(t).get('devices', [])) == 4, 4.0) is not None and
                        wait_until(lambda: len(the_map(t).get('devices', [])) == 3, 10.0), 'one added by another name for it is that one too', repr(the_map(t).get('devices')))
        failures += t.failures
    return failures


def same_address():
    first, second, telnet = Server(), Server(), Plain()
    web = lambda name, port: {'name': name, 'host': '127.0.0.1', 'plugins': {'webconsoles': {'url': 'http://{host}:%d/' % port}}}
    hosts = [web('box', first.port), web('box (127.0.0.1:%d)' % second.port, second.port),
             {'name': 'shell', 'host': '127.0.0.1', 'plugins': {'telnet': {'port': telnet.port}}}, {'name': 'other', 'host': '127.0.0.2'}]
    # As versions before saved it: a device for each entry.
    network = {'devices': [{'id': i + 1, 'lookup': h['name'], 'host': h['host'], 'x': i * 150, 'y': 0} for i, h in enumerate(hosts)],
               'links': [{'from': 3, 'to': 4, 'vlan': 20}]}
    try:
        with Live(tabs=[pane('Network Map')], start_wait=5,
                  settings={'hostLookup': hosts, 'networkMap': network, 'disabledPlugins': [], 'telnetHosts': [], 'webConsoles': []}) as t:
            canvas = canvas_of(t)
            if not t.check(bool(canvas) and text_of(canvas) == 'Network map, 2 devices', 'hosts at one address are one device', canvas and text_of(canvas)):
                return t.failures
            every = sorted([first.port, second.port, telnet.port])
            t.check(select(canvas, 'box') and ', ports %d, %d, %d;' % tuple(every) in text_of(canvas), 'with all their ports', text_of(canvas))
            t.check('connected to other (VLAN 20)' in text_of(canvas), 'and what any of them was connected to', text_of(canvas))
            t.shot('netmap-same-address')
            shown = menu(canvas, [], shot=lambda _: t.shot('netmap-same-address-menu'))
            wanted = ['Open in Web Consoles: port %d' % first.port, 'Open in Web Consoles: port %d' % second.port, 'Open in Telnet: port %d' % telnet.port]
            t.check(all(any(s.startswith(w) for s in shown) for w in wanted), 'its menu has each port, for the plugin that has it', repr(list(shown)))
            t.check(any(s.startswith(wanted[2]) and s.endswith(', shell') for s in shown), 'and what that calls it', repr(list(shown)))
            # The second page's port gets a name of its own.
            menu(canvas, ['Name ports...'])
            d = window('Name Ports')
            if t.check(bool(d), 'Name ports... opens'):
                there = sorted(p['port'] if isinstance(p, dict) else p for p in device(t, 'box').get('ports', []))
                for _ in range(there.index(second.port)):
                    user32.SendMessageW(user32.GetDlgItem(d, 300), WM_KEYDOWN, VK_DOWN, 0)
                fill(d, NAME, 'Grafana')
                shot_window('netmap-name-ports', d)
                click(d, 1)
                closed(d)
            t.check(wait_until(lambda: [r['portNames'] for r in saved(t, 'hostLookup') if 'portNames' in r] == [[{'port': second.port, 'name': 'Grafana'}]], 4.0), 'the name is saved, in its record', repr(saved(t, 'hostLookup')))
            t.check('%d Grafana' % second.port in text_of(canvas), 'and said', text_of(canvas))
            shown = menu(canvas, [], shot=lambda _: t.shot('netmap-named-port'))
            t.check(wanted[1] + ' Grafana' in shown and any(s.endswith('port %d, Grafana' % second.port) for s in shown.get('Open with') or []), 'and in the menu', repr(shown))
            had = json.dumps([hosts_of(saved(t, None), p) for p in ('webconsoles', 'telnet')])
            menu(canvas, [wanted[2]])
            t.check(wait_until(lambda: telnet.greeted, 8.0), 'one is opened in Telnet')
            t.give_back_foreground()
            canvas = open_map(t)
            t.check(select(canvas, 'box'), 'the device is selected again', text_of(canvas))
            t.give_back_foreground()
            asked = len(first.paths()), len(second.paths())  # looking for ports asks both
            menu(canvas, [wanted[1]])
            t.check(wait_until(lambda: '/' in second.paths()[asked[1]:], 25.0) and len(first.paths()) == asked[0], 'and the second page, not the first', repr((first.paths(), second.paths())))
            t.check(json.dumps([hosts_of(saved(t, None), p) for p in ('webconsoles', 'telnet')]) == had, 'with nothing added to the lookup list', repr(saved(t, 'hostLookup')))
            t.give_back_foreground()
            canvas = open_map(t)
            button(canvas, ADD)
            d = window('Add Device')
            if t.check(bool(d), 'Add Device opens'):
                fill(d, NAME, 'Mine')
                fill(d, ADDRESS, '127.0.0.2')
                click(d, 1)
                closed(d)
            t.check(wait_until(lambda: 'was on the map already' in status(canvas), 4.0), 'one added at the address of another is that one', status(canvas))
            t.check(wait_until(lambda: len(the_map(t).get('devices', [])) == 2, 4.0), 'and there are still two', repr(the_map(t).get('devices')))
        return t.failures
    finally:
        first.close()
        second.close()


def certificate_box(t, canvas, name, controllers):
    boxes = wait_until(lambda: message_boxes(t.proc.pid, 'Network Map: Certificate Not Trusted'), 15.0) or []
    if not t.check(len(boxes) == 1 and boxes[0][1].startswith(name) and 'SHA-256' in boxes[0][1], "%s's certificate is asked about" % name, repr(boxes)):
        return
    t.check(not controllers[name].requests, 'nothing was sent to it before that', repr(controllers[name].requests))
    return boxes[0][0]


def refreshing():
    agent = Agent(switch_tree(), '127.0.0.2')
    with tempfile.TemporaryDirectory() as one, tempfile.TemporaryDirectory() as other:
        certificate, swapped = make_certificate(one), make_certificate(other)
        home, shop = unifi(certificate), omada(certificate)
        controllers = {'Home': home, 'Shop': shop}
        devices = [{'id': 1, 'lookup': 'nas', 'host': '127.0.0.1', 'kind': 'storage', 'kindByHand': True, 'x': 700, 'y': -90, 'placed': True},
                   {'id': 2, 'lookup': 'rack', 'host': '127.0.0.2', 'x': 0, 'y': 0, 'snmp': True},
                   {'id': 3, 'lookup': 'printer', 'host': '127.0.0.3', 'x': 150, 'y': 120, 'placed': True}]
        network = {'devices': devices, 'links': [{'from': 1, 'to': 3}],
                   'controllers': [{'type': 'unifi', 'name': 'Home', 'address': '127.0.0.1:%d' % home.port, 'secretFrom': cred('unifi')},
                                   {'type': 'omada', 'name': 'Shop', 'address': 'localhost:%d' % shop.port, 'omadacId': 'abc123', 'clientId': 'client-1',
                                    'secretFrom': cred('omada')}],
                   'snmp': {'version': 3, 'port': agent.port, 'user': 'reader', 'auth': 'sha256', 'authFrom': cred('auth'), 'privacy': 'aes',
                            'privacyFrom': cred('privacy')}}
        with Live(tabs=[pane('Network Map')], start_wait=5, settings={'hostLookup': HOSTS, 'networkMap': network, 'disabledPlugins': []}) as t:
            canvas = canvas_of(t)
            t.check(bool(canvas) and not agent.heard and not home.requests and not shop.requests, 'nothing is asked before Refresh')
            refresh(t, canvas)
            t.check(wait_until(lambda: device(t, 'ap-hall'), 5.0), 'the switch answered SNMP version 3', status(canvas))
            t.check(not agent.refused and SECRETS['auth'].encode() not in b''.join(agent.heard), 'signed in, with no password sent')
            first = next((n for n in controllers if (message_boxes(t.proc.pid, 'Network Map: Certificate Not Trusted') or [(0, '')])[0][1].startswith(n)), 'Home')
            for name in [first] + [n for n in controllers if n != first]:
                box = certificate_box(t, canvas, name, controllers)
                if not box:
                    break
                if name == first:
                    shot_window('netmap-certificate', box)
                    t.check(click_button(box, 'Help'), 'with a Help button')
                    helped(t, 'the question', 'Network Map', 'Certificates')
                click_button(box, 'Yes')
                closed(box)
            t.check(wait_until(lambda: device(t, 'till') and device(t, 'iPhone'), 15.0), 'both controllers are read', status(canvas))
            time.sleep(1.0)
            t.shot('netmap-refreshed')
            found = links(t)
            t.check(found.get(('Gateway', 'rack')) == ('', False) and found.get(('Gateway', 'iPhone')) == ('', True), "UniFi's connections are there", repr(found))
            t.check(found.get(('Shop EAP', 'Shop switch')) == ('port 3', False) and found.get(('Shop switch', 'till')) == ('port 7', False)
                    and found.get(('Shop attic', 'Shop switch')) == ('port 4', False), "Omada's too", repr(found))
            t.check(found.get(('ap-hall', 'rack')) == ('gi1', False) and found.get(('nas', 'rack')) == ('gi2', False), "and the switch's", repr(found))
            how = {(l.get('type'), l.get('speed'), l.get('port'), l.get('farPort')) for l in the_map(t)['links'] if l.get('by')}
            t.check({('fibre', 10000, 'gi1', 'eth0'), (None, 100, 'gi2', None), ('copper', 2500, None, 'port 8'), (None, 1000, 'port 3', None)} <= how,
                    'with their types, speeds and the ports at both ends', repr(how))
            vlans = {(l.get('port'), l.get('vlan')) for l in the_map(t)['links'] if l.get('by')}
            t.check({('gi1', 'trunk'), ('gi2', 20), ('port 7', 30), ('port 8', 30), ('port 3', 'trunk'), ('port 4', 1)} <= vlans, 'and the VLANs that the switch and Omada say', repr(vlans))
            kinds = {n: device(t, n).get('kind') for n in ('Gateway', 'rack', 'ap-hall', 'iPhone', 'Shop EAP')}
            t.check(kinds == {'Gateway': 'router', 'rack': 'switch', 'ap-hall': 'accessPoint', 'iPhone': 'phone', 'Shop EAP': 'accessPoint'}, 'with what they are', repr(kinds))
            nas = device(t, 'nas')
            t.check((nas['kind'], nas['x'], nas['y']) == ('storage', 700, -90) and ('nas', 'printer') in found, 'what was set by hand is as it was', repr(nas))
            t.check(len([d for d in the_map(t)['devices'] if d.get('mac') == '02:00:00:00:00:02']) == 1, 'the switch, known to both, is there once')

            # A connection taken away stays away.
            t.check(select(canvas, 'nas'), 'the nas is selected', text_of(canvas))
            menu(canvas, ['Disconnect from', 'rack'])
            time.sleep(0.8)
            refresh(t, canvas)
            t.check(wait_until(lambda: status(canvas).startswith('Asked 3'), 10.0), 'a second refresh asks no more about certificates', status(canvas))
            t.check('rack' not in text_of(canvas).split('connected to')[-1], 'a connection taken away stays away', text_of(canvas))

            # Another certificate at the same address: something could be in the middle.
            home.close()
            fake = unifi(swapped, home.port)
            refresh(t, canvas)
            t.check(wait_until(lambda: 'Nothing was sent to it' in status(canvas), 10.0), 'another certificate is refused', status(canvas))
            t.check(not fake.requests, 'and gets no key', repr(fake.requests))
            t.check(bool(device(t, 'Gateway')), 'what the controller said before is still there')
            fake.close()

            button(canvas, CONTROLLERS)
            d = window('Network Map: Controllers')
            t.check(bool(d), 'Controllers... opens')
            if d:
                time.sleep(0.4)
                shot_window('netmap-controllers', d)
                click(d, 2)
                closed(d)
            button(canvas, SNMP)
            d = window('Network Map: SNMP Sign-in')
            t.check(bool(d), 'SNMP... opens')
            if d:
                time.sleep(0.4)
                shot_window('netmap-snmp', d)
                click(d, 2)
                closed(d)
            text = open(t.settings_path, encoding='utf-8').read() + open(ERROR_LOG, encoding='utf-8', errors='replace').read()
            t.check(not [n for n, s in SECRETS.items() if s in text] and 'AT-' + TAG not in text, 'no secret is in settings.json or the error log')
            t.check('certificate' in text, 'the error log has the refusal')
            kept = the_map(t)
        # What was found is there after a restart, and nothing is asked for it.
        failures, heard, requests = t.failures, len(agent.heard), len(shop.requests)
        with Live(tabs=[pane('Network Map')], start_wait=5, settings={'hostLookup': HOSTS, 'networkMap': kept, 'disabledPlugins': []}) as t:
            canvas = canvas_of(t)
            count = sum(not d.get('hidden') for d in kept['devices'])
            t.check(bool(canvas) and text_of(canvas).startswith('Network map, %d devices' % count), 'after a restart, all that was found is there', canvas and text_of(canvas))
            t.check('Last refreshed ' in status(canvas), 'with when that was', status(canvas))
            t.shot('netmap-restarted')
            time.sleep(1.0)
            t.check(len(agent.heard) == heard and len(shop.requests) == requests, 'and nothing was asked again')
            t.check(select(canvas, 'nas'), 'the nas is selected', text_of(canvas))
            menu(canvas, ['Kind', 'Server'])
            t.check(wait_until(lambda: device(t, 'nas').get('kind') == 'server', 4.0), 'it is saved again', repr(device(t, 'nas')))
            now = the_map(t)
            same = lambda m: ([{k: v for k, v in d.items() if k != 'kind'} for d in m['devices']], m['links'], m['cut'], m.get('refreshedAt'))
            t.check(same(now) == same(kept), 'with nothing lost', repr((same(kept), same(now))))
        shop.close()
    agent.close()
    return failures + t.failures


class Ftp(Plain):
    """An FTP server as far as its greeting and the first command, which is refused."""

    def talk(self, s):
        try:
            s.sendall(b'220 ready\r\n')
            s.settimeout(3)
            got = s.recv(100)
            if got:
                self.asked.append(got)
                s.sendall(b'500 no\r\n')
        except OSError:
            pass
        s.close()


def pick(dialog, id_, index):
    combo = user32.GetDlgItem(dialog, id_)
    user32.SendMessageW(combo, CB_SETCURSEL, index, 0)
    user32.SendMessageW(dialog, 0x0111, CBN_SELCHANGE << 16 | id_, combo)


def answer(t, says, button_text):
    """The map's question with `says` in it, answered."""
    boxes = wait_until(lambda: message_boxes(t.proc.pid, 'Network Map'), 5.0) or []
    if t.check(bool(boxes) and says in boxes[0][1], 'asked: "%s"' % says, repr(boxes)):
        click_button(boxes[0][0], button_text)
        closed(boxes[0][0])


def typed_in(dialog, item):
    buf = ctypes.create_unicode_buffer(1024)  # GetWindowText doesn't read another program's edit box
    user32.SendMessageW(user32.GetDlgItem(dialog, item), 0x000D, 1024, ctypes.cast(buf, ctypes.c_void_p).value)  # WM_GETTEXT
    return buf.value


def windows():
    ftp = Ftp()
    silent = socket.socket(socket.AF_INET, socket.SOCK_DGRAM)  # an SNMP port that hears, and doesn't answer
    silent.bind(('127.0.0.1', 0))
    settings = {'hostLookup': HOSTS, 'networkMap': None, 'disabledPlugins': [], 'ftpSites': [],
                'portServices': [{'port': ftp.port, 'name': 'Files', 'plugin': 'ftp'}]}
    with Live(tabs=[pane('Network Map')], start_wait=5, settings=settings) as t:
        canvas = canvas_of(t)
        button(canvas, ADD)
        d = window('Add Device')
        refused(t, d, 'Termi-nous', 'a device with neither name nor address is refused', 'a name, or an address')
        fill(d, NAME, 'Hall switch')
        fill(d, MAC, '02:00:00')
        refused(t, d, 'Termi-nous', 'half a MAC address is refused', 'six pairs')
        fill(d, MAC, '02-00-00-00-00-77')
        pick(d, KIND, 2)
        click(d, 1)
        closed(d)
        got = wait_until(lambda: device(t, 'Hall switch'), 4.0) or {}
        t.check(got.get('kind') == 'switch' and got.get('mac') == '02:00:00:00:00:77' and got.get('byHand') and 'x' in got, 'a device is added', repr(got))

        t.check(select(canvas, 'Hall switch'), 'it can be selected', text_of(canvas))
        menu(canvas, ['Edit...'])
        d = window('Edit Device')
        t.check(bool(d) and typed_in(d, NAME) == 'Hall switch', 'Edit... shows it')
        fill(d, NAME, 'Hall box')
        click(d, 1)
        closed(d)
        t.check(bool(wait_until(lambda: device(t, 'Hall box'), 4.0)), 'and changes it', repr(the_map(t).get('devices')))
        menu(canvas, ['Remove from the map'])
        t.check(wait_until(lambda: not device(t, 'Hall box'), 4.0), 'one added by hand is removed', repr(the_map(t).get('devices')))

        t.check(select(canvas, 'printer'), 'the printer is selected', text_of(canvas))
        menu(canvas, ['Hide'])
        t.check(wait_until(lambda: device(t, 'printer').get('hidden'), 4.0) and 'printer is hidden' in status(canvas), 'a host of the lookup list is hidden', status(canvas))
        menu(canvas, ['Show hidden devices (1)'], at=(15, 15))
        t.check(wait_until(lambda: not device(t, 'printer').get('hidden'), 4.0), 'and shown again', repr(device(t, 'printer')))

        start, zoom = point(t, canvas, 'printer')
        drag(canvas, start, (start[0] + int(30 * zoom), start[1] + int(200 * zoom)))
        moved = device(t, 'printer')
        button(canvas, ARRANGE)
        answer(t, 'you placed yourself will be moved', 'No')
        t.check(device(t, 'printer') == moved, 'nothing is arranged after No', repr(device(t, 'printer')))
        button(canvas, ARRANGE)
        answer(t, 'you placed yourself will be moved', 'Yes')
        t.check(wait_until(lambda: device(t, 'printer')['y'] != moved['y'] and not device(t, 'printer').get('placed'), 4.0), 'and all is after Yes', repr(device(t, 'printer')))

        button(canvas, CONTROLLERS)
        d = window('Network Map: Controllers')
        click(d, 301)
        edit = window('Add Controller')
        fill(edit, NAME, 'Home')
        fill(edit, ADDRESS, 'http://127.0.0.1')
        fill(edit, SECRET, cred('unifi'))
        refused(t, edit, 'Termi-nous', 'an http:// address is refused', 'https://')
        fill(edit, ADDRESS, '127.0.0.1:1')
        fill(edit, SECRET, SECRETS['unifi'])
        refused(t, edit, 'Termi-nous', 'a key typed where the name of a saved password goes is refused', 'vault:')
        fill(edit, SECRET, cred('unifi'))
        shot_window('netmap-controller', edit)
        click(edit, 1)
        closed(edit)
        click(d, 1)
        closed(d)
        got = wait_until(lambda: the_map(t).get('controllers'), 4.0)
        t.check(got == [{'type': 'unifi', 'name': 'Home', 'address': '127.0.0.1:1', 'secretFrom': cred('unifi')}], 'a controller is added', repr(got))

        button(canvas, SNMP)
        d = window('Network Map: SNMP Sign-in')
        pick(d, VERSION, 0)
        fill(d, PORT, str(silent.getsockname()[1]))
        fill(d, COMMUNITY, cred('community'))
        click(d, 1)
        closed(d)
        got = wait_until(lambda: the_map(t).get('snmp'), 4.0) or {}
        t.check(got.get('version') == 2 and got.get('communityFrom') == cred('community'), 'the SNMP sign-in is saved', repr(got))
        menu(canvas, ['Ask all hosts with SNMP...'], at=(15, 15))
        answer(t, 'sent, unprotected, to every one of them', 'No')
        t.check(not any(x.get('snmp') for x in the_map(t)['devices']), 'no host is asked after No')
        menu(canvas, ['Ask all hosts with SNMP...'], at=(15, 15))
        answer(t, 'Ask all 3 hosts', 'Yes')
        t.check(wait_until(lambda: all(x.get('snmp') for x in the_map(t)['devices']), 4.0), 'and all are after Yes', repr(the_map(t)['devices']))
        t.check(wait_until(lambda: 'and 3 more: Open Error Log' in status(canvas), 25.0),
                'what went wrong is said', status(canvas))

        t.check(select(canvas, 'nas'), 'the nas is selected', text_of(canvas))
        item = 'Open in FTP: port %d Files' % ftp.port
        found = menu(canvas, [item])
        t.check(item in found and bool(wait_until(lambda: ftp.asked, 10.0)), 'a port is opened in FTP', repr((list(found), ftp.asked)))
        for _ in range(3):
            for box, _text in wait_until(lambda: message_boxes(t.proc.pid, 'FTP'), 2.0) or []:
                if user32.GetDlgItem(box, 100) is None:  # a message, not the window itself
                    dismiss_box(box)
        d = window('FTP', 2.0)
        t.check(bool(d), "FTP's window is shown")
        if d:
            user32.PostMessageW(d, 0x0010, 0, 0)  # WM_CLOSE
            closed(d)
    silent.close()
    return t.failures


STRIPES = {  # copper, fibre, wireless; the speeds from slow to fast; grey, for not known; five VLANs and the others
    'dark': [0xD9772B, 0x12A98A, 0x338CED, 0x8A4DFF, 0xF04FD8, 0xFFB0E0, 0xFFE23B, 0xFFFFFF, 0x6B7588,
             0x55DDDD, 0xDD9955, 0xDD77FF, 0x33FF00, 0x9900FF, 0xDD0000],
    'light': [0xC2620E, 0x00866A, 0x1D5FD6, 0xE0C000, 0xF27AD0, 0xB81FA8, 0x5A1FB5, 0x0A0818, 0x8791A0,
              0x003377, 0x55BB00, 0xFF55FF, 0x770000, 0x7700FF, 0x007700]}


def missing_colours(t, colours):
    """Those that few pixels of the panel have, or nearly."""
    _, _, data = t.screenshot()
    seen = {}
    for i in range(0, len(data), 4):
        pixel = bytes(data[i:i + 3])
        seen[pixel] = seen.get(pixel, 0) + 1
    near = lambda c: sum(n for (b, g, r), n in seen.items() if abs(r - (c >> 16)) + abs(g - (c >> 8 & 255)) + abs(b - (c & 255)) < 12)
    return ['%06X' % c for c in colours if near(c) < 20]


def stripes():
    """Connections of every type and speed around a switch: their colours, their ports, the legend, and changing them."""
    names = ['nas', 'printer', 'pc', 'laptop', 'phone', 'server', 'camera']
    hosts = [{'name': 'sw', 'host': '127.0.0.9'}] + [{'name': n, 'host': '127.0.0.%d' % (20 + i), 'plugins': {'telnet': {'port': 2300 + i}}} for i, n in enumerate(names)]
    how = [('fibre', 10000, 'port 9', 'eth0'), ('copper', 100, 'port 2', ''), ('copper', 1000, 'GigabitEthernet1/0/3', ''), ('wireless', 866, '', ''),
           ('wireless', 2500, '', ''), ('fibre', 25000, 'port 10', 'port 1'), (None, None, '', '')]
    at = [(-300, 200), (-150, 220), (0, 240), (150, 220), (300, 200), (-300, 0), (300, 0)]
    network = {'devices': [{'id': 1, 'lookup': 'sw', 'host': '127.0.0.9', 'kind': 'switch', 'kindByHand': True, 'x': 0, 'y': 0, 'placed': True}] +
                          [{'id': i + 2, 'lookup': n, 'host': hosts[i + 1]['host'], 'x': at[i][0], 'y': at[i][1], 'placed': True} for i, n in enumerate(names)],
               'links': [{k: v for k, v in {'from': 1, 'to': i + 2, 'type': h[0], 'speed': h[1], 'port': h[2], 'farPort': h[3], 'vlan': (i + 1) * 10 if h[0] else None}.items() if v} for i, h in enumerate(how)]}
    failures = 0
    for theme in ('dark', 'light'):
        with Live(tabs=[pane('Network Map')], start_wait=5, settings={'hostLookup': hosts, 'networkMap': network, 'disabledPlugins': [], 'theme': theme}) as t:
            canvas = canvas_of(t)
            time.sleep(0.5)
            t.shot('netmap-stripes-' + theme)
            t.check(missing_colours(t, STRIPES[theme]) == [], 'every colour is there (%s)' % theme, repr(missing_colours(t, STRIPES[theme])))
            if theme == 'light':
                failures += t.failures
                break
            t.check(select(canvas, 'nas') and 'sw (port 9 there, eth0 here, Fibre, 10 Gbps, VLAN 10)' in text_of(canvas).replace('eth0 here, port 9 there', 'port 9 there, eth0 here'),
                    'a connection is said in words', text_of(canvas))
            menu(canvas, ['Legend', 'Top left'], at=(15, 15))
            t.check(wait_until(lambda: the_map(t).get('legend') == 'topLeft', 4.0), 'the legend goes to another corner', repr(the_map(t).get('legend')))
            t.shot('netmap-legend')
            shown = menu(canvas, [], at=(30, 60))
            t.check('Legend' in shown, 'which has the menu for it too', repr(list(shown)))
            menu(canvas, ['Legend', 'Bottom right'], at=(30, 60))
            # The line to the camera, of which nothing is known: right-clicked halfway.
            a, b = point(t, canvas, 'sw')[0], point(t, canvas, 'camera')[0]
            middle = ((a[0] + b[0]) // 2, (a[1] + b[1]) // 2)
            menu(canvas, ['Edit connection...'], at=middle)
            d = window('Edit Connection')
            if t.check(bool(d), 'a line has a menu to change it'):
                pick(d, TYPE, 1)
                pick(d, SPEED, 3)
                fill(d, PORT_HERE, '12')
                fill(d, VLAN, '4095')
                refused(t, d, 'Termi-nous', 'a VLAN that there cannot be is refused', '1 to 4094')
                fill(d, VLAN, 'trunk')
                shot_window('netmap-connection', d)
                click(d, 1)
                closed(d)
            line = lambda: next((l for l in the_map(t)['links'] if 8 in (l['from'], l['to'])), {})
            t.check(wait_until(lambda: line() == {'from': 1, 'to': 8, 'type': 'copper', 'speed': 1000, 'vlan': 'trunk', 'port': 'port 12'}, 4.0), 'its type, speed, VLAN and port are set by hand', repr(line()))
            t.check(select(canvas, 'camera'), 'the camera is selected', text_of(canvas))
            menu(canvas, ['Edit connection to', 'sw'])
            d = window('Edit Connection')
            if t.check(bool(d) and typed_in(d, PORT_THERE) == 'port 12', "a device's menu does it too, from its own end", typed_in(d, PORT_THERE) if d else ''):
                pick(d, TYPE, 0)
                fill(d, PORT_THERE, '')
                fill(d, VLAN, '7')
                click(d, 1)
                closed(d)
            t.check(wait_until(lambda: line() == {'from': 8, 'to': 1, 'speed': 1000, 'vlan': 7}, 4.0), 'and takes it back', repr(line()))
            menu(canvas, ['Disconnect'], at=middle)
            t.check(wait_until(lambda: not line(), 4.0), 'and a line can be taken away', repr(line()))
            failures += t.failures
    return failures


def version_2c():
    agent = Agent(switch_tree(), '127.0.0.2')
    network = lambda community: {'devices': [{'id': 2, 'lookup': 'rack', 'host': '127.0.0.2', 'snmp': True}],
                                 'snmp': {'version': 2, 'port': agent.port, 'communityFrom': cred(community)}}
    with Live(tabs=[pane('Network Map')], start_wait=5, settings={'hostLookup': HOSTS, 'networkMap': network('community'), 'disabledPlugins': []}) as t:
        canvas = canvas_of(t)
        refresh(t, canvas)
        t.check(wait_until(lambda: ('ap-hall', 'rack') in links(t), 8.0) and status(canvas).startswith('Asked 1 device'), 'the switch answers version 2c', status(canvas))
    failures = t.failures
    # The same as a TP-Link switch without the standard VLAN tables.
    standard, own, text = agent.tree, (1, 3, 6, 1, 4, 1, 11863, 6, 14, 1), lambda s: tlv(4, s.encode())
    tree = {o: v for o, v in standard if o[:10] != (1, 3, 6, 1, 2, 1, 17, 7, 1, 4)}
    tree.update({(1, 3, 6, 1, 2, 1, 1, 2, 0): oid((1, 3, 6, 1, 4, 1, 11863, 5, 33)),
                 own + (1, 1, 1, 1, 101): text('1/0/1'), own + (1, 1, 1, 1, 102): text('1/0/2'), own + (1, 1, 1, 3, 101): number(1), own + (1, 1, 1, 3, 102): number(1),
                 own + (2, 1, 1, 3, 1): text(''), own + (2, 1, 1, 3, 40): text('1/0/1'), own + (2, 1, 1, 4, 1): text('1/0/1,LAG1'), own + (2, 1, 1, 4, 40): text('1/0/2')})
    agent.tree = sorted(tree.items())
    with Live(tabs=[pane('Network Map')], start_wait=5, settings={'hostLookup': HOSTS, 'networkMap': network('community'), 'disabledPlugins': []}) as t:
        canvas = canvas_of(t)
        refresh(t, canvas)
        vlans = lambda: {(l.get('port'), l.get('vlan')) for l in the_map(t).get('links', []) if l.get('by')}
        t.check(wait_until(lambda: {('gi1', 'trunk'), ('gi2', 40)} <= vlans(), 8.0), "VLANs in TP-Link's own tables", repr((vlans(), status(canvas))))
    failures += t.failures
    agent.tree = standard
    with Live(tabs=[pane('Network Map')], start_wait=5, settings={'hostLookup': HOSTS, 'networkMap': network('wrong'), 'disabledPlugins': []}) as t:
        canvas = canvas_of(t)
        t.check(bool(canvas), 'the map is there')
        refresh(t, canvas)
        t.check('SNMP: rack' in status(canvas) and bool(agent.refused), 'a wrong community is told apart from an answer', status(canvas))
        agent.close()
        refresh(t, canvas)
        t.check('nothing answers SNMP there' in status(canvas), 'and so is nobody there', status(canvas))
    return failures + t.failures


def closing():
    """Closing the popped-out map closes its tab, or its pane of a split tab."""
    base = {'hostLookup': HOSTS, 'networkMap': None, 'disabledPlugins': []}
    failures = 0
    for split, box in ((False, True), (True, False)):
        with Live(tabs=[pane('Command Prompt')], start_wait=5, settings=base) as t:
            def press(vk, mods, wait=0.8):
                t.give_back_foreground()
                t.press(vk, mods, wait)
            canvas = open_map(t)
            outer = user32.GetParent(canvas)
            if split:
                t.give_back_foreground()
                palette(t, 'Split Pane Right')
                time.sleep(1.5)
                press(0x4F, CTRL + SHIFT)  # Focus Next Pane: the map's again
            t.give_back_foreground()
            palette(t, 'Pop Out or Put Back')
            t.check(wait_until(lambda: not user32.IsChild(t.hwnd, outer), 5.0), 'the map is popped out' + (' of a split tab' if split else ''))
            if box:
                click(outer, CONTROLLERS)
                d = window('Network Map: Controllers')
                t.check(bool(d), 'a box of the map is open')
            user32.PostMessageW(outer, 0x0010, 0, 0)  # WM_CLOSE
            t.check(wait_until(lambda: not user32.IsWindow(outer), 3.0), 'its window closes')
            time.sleep(1.0)
            if box and d:
                t.check(user32.IsWindow(d) and t.proc.poll() is None, 'the box stays open')
                click(d, 2)  # Cancel
                t.check(closed(d), 'and closes')
                time.sleep(1.0)
            t.shot('netmap-closed-split' if split else 'netmap-closed')
            # What is left: the Command Prompt's tab, and that of the split. The program ends with the last.
            if split:
                press(0x57, CTRL + SHIFT, 1.5)
                t.check(t.proc.poll() is None, 'the other pane of the split was left, and its tab closes')
            try:
                press(0x57, CTRL + SHIFT, 1.5)
            except RuntimeError:  # it has ended before answering: its exit code tells how
                pass
            t.check(wait_until(lambda: t.proc.poll() == 0, 8.0), 'no tab of the map was left', repr(t.proc.poll()))
        failures += t.failures
    return failures


def main():
    for name, secret in SECRETS.items():
        blob = ctypes.create_string_buffer(secret.encode(), len(secret))
        entry = CREDENTIAL(Type=1, TargetName=cred(name)[5:], CredentialBlobSize=len(secret), CredentialBlob=ctypes.cast(blob, ctypes.c_void_p),
                           Persist=1, UserName='tn-live')
        if not advapi32.CredWriteW(ctypes.byref(entry), 0):
            raise SystemExit('CredWrite failed (%d)' % ctypes.get_last_error())
    try:
        failures = 0
        for part in (by_hand, copy_ip, names, same_address, closing, stripes, refreshing, windows, version_2c):
            if len(sys.argv) < 2 or part.__name__ in sys.argv[1:]:
                print('--- ' + part.__name__, flush=True)
                failures += part()
        return failures
    finally:
        for name in SECRETS:
            advapi32.CredDeleteW(cred(name)[5:], 1, 0)


if __name__ == '__main__':
    sys.exit(1 if main() else 0)
