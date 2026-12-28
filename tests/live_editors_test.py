# Live test of host editors that weren't driven before, in the running program (see live_harness.py), through the
# command palette:
#
#   - Web Consoles...: one added (its name, address, timezone and Production kept), "accept this server's certificate"
#     refused for an http:// address, an address that isn't one refused, one edited and one removed, and the local
#     network certificates box, all in settings.json afterwards;
#   - Web Page: asks for an address, refuses one that isn't http or https, and opens the page (served by this test);
#   - "Password from" in the Remote Desktop and FTP editors (the VNC one is live_password_chooser_test.py's): it lists
#     a throwaway Credential Manager entry, refuses what can't name an entry, and saves the entry chosen.
#
# Only messages are posted. The entry is deleted afterwards; settings.json is put back by the harness.
#
#   python tests\live_editors_test.py
import ctypes
import functools
import http.server
import json
import os
import random
import subprocess
import threading
import time
from ctypes import wintypes

from live_dialogs import (BM_CLICK, IDCANCEL, IDOK, children, class_of, dismiss_box, listview_rows, listview_select,
                          message_boxes, shot_window, wait_until)
from live_harness import hosts_of, CTRL, DEFAULT_EXE, SHIFT, VK_RETURN, Live, pane, user32

VK_P = 0x50
WM_SETTEXT, WM_CLOSE, BM_SETCHECK, BM_GETCHECK = 0x000C, 0x0010, 0x00F1, 0x00F0
CB_GETCOUNT, CB_GETLBTEXT = 0x0146, 0x0148
TAG = '%06x' % random.randrange(1 << 24)
CRED = 'tn-live-editors-' + TAG

advapi32 = ctypes.WinDLL('advapi32', use_last_error=True)


class CREDENTIAL(ctypes.Structure):
    _fields_ = [('Flags', wintypes.DWORD), ('Type', wintypes.DWORD), ('TargetName', wintypes.LPWSTR),
                ('Comment', wintypes.LPWSTR), ('LastWritten', wintypes.FILETIME), ('CredentialBlobSize', wintypes.DWORD),
                ('CredentialBlob', ctypes.c_void_p), ('Persist', wintypes.DWORD), ('AttributeCount', wintypes.DWORD),
                ('Attributes', ctypes.c_void_p), ('TargetAlias', wintypes.LPWSTR), ('UserName', wintypes.LPWSTR)]


def window(title, seconds=8.0):
    """Once it is shown: before that it still fills in its own fields, over what a test puts there."""
    def shown():
        found = user32.FindWindowW('#32770', title)
        return found if found and user32.IsWindowVisible(found) else None
    return wait_until(shown, seconds)


def fill(dialog, id_, value):
    buf = ctypes.create_unicode_buffer(value)
    user32.SendMessageW(user32.GetDlgItem(dialog, id_), WM_SETTEXT, 0, ctypes.cast(buf, ctypes.c_void_p).value)


def tick(dialog, id_, on):
    user32.SendMessageW(user32.GetDlgItem(dialog, id_), BM_SETCHECK, 1 if on else 0, 0)


def click(dialog, id_):
    user32.PostMessageW(user32.GetDlgItem(dialog, id_), BM_CLICK, 0, 0)


def closed(dialog):
    return wait_until(lambda: not user32.IsWindow(dialog), 5.0)


def combo_items(dialog, id_):
    combo, out = user32.GetDlgItem(dialog, id_), []
    for i in range(user32.SendMessageW(combo, CB_GETCOUNT, 0, 0)):
        buf = ctypes.create_unicode_buffer(1024)
        user32.SendMessageW(combo, CB_GETLBTEXT, i, ctypes.cast(buf, ctypes.c_void_p).value)
        out.append(buf.value)
    return out


def palette(t, text):
    t.press(VK_P, CTRL + SHIFT, 0.6)
    t.send_text(text)
    wait_until(lambda: False, 0.4)
    t.press(VK_RETURN, wait=1.0)


def refused(t, dialog, title, what, says):
    """OK pressed on a dialog that should answer with a message box and stay open."""
    click(dialog, IDOK)
    boxes = wait_until(lambda: message_boxes(t.proc.pid, title), 5.0) or []
    t.check(bool(boxes) and says in boxes[0][1] and user32.IsWindow(dialog), what, repr(boxes))
    for box, _ in boxes:
        dismiss_box(box)


def saved(t, key):
    """What settings.json has for a key; all of it for None."""
    try:
        settings = json.load(open(t.settings_path, encoding='utf-8'))
        return settings if key is None else settings.get(key)
    except (OSError, ValueError):
        return None


def web_consoles(t, page):
    palette(t, 'Web Consoles...')
    dialog = window('Web Consoles')
    t.check(bool(dialog), 'Web Consoles... opened')
    if not dialog:
        return
    before = user32.SendMessageW(user32.GetDlgItem(dialog, 304), BM_GETCHECK, 0, 0)
    click(dialog, 301)
    editor = window('Add Web Console')
    t.check(bool(editor), 'Add... opened the editor')
    fill(editor, 140, 'Router ' + TAG)
    fill(editor, 141, 'http://192.0.2.1/')
    tick(editor, 142, True)
    refused(t, editor, 'Termi-nous', 'a certificate to accept is refused for http://', 'https://')
    fill(editor, 141, 'ftp://192.0.2.1/')
    tick(editor, 142, False)
    refused(t, editor, 'Termi-nous', 'an ftp:// address is refused', 'http')
    fill(editor, 141, 'https://192.0.2.1:8443/')
    tick(editor, 142, True)
    fill(editor, 143, 'Not a timezone!')
    refused(t, editor, 'Termi-nous', 'a timezone that is not one is refused', 'timezone')
    fill(editor, 143, 'Nowhere/Atall')
    refused(t, editor, 'Termi-nous', 'and a made-up one that looks like one', 'timezone')
    fill(editor, 143, 'Australia/Darwin')
    tick(editor, 144, True)
    shot_window('editors-web-console', editor)
    click(editor, IDOK)
    t.check(closed(editor), 'a good one is taken')
    lv = user32.GetDlgItem(dialog, 300)
    rows = listview_rows(lv, t.proc.pid, 3)
    t.check(rows == [['First', page, ''], ['Router ' + TAG, 'https://192.0.2.1:8443/', 'PROD']], 'both are listed',
            repr(rows))

    listview_select(lv, t.proc.pid, 1)
    click(dialog, 302)
    editor = window('Edit Web Console')
    t.check(bool(editor), 'Edit... opened the editor')
    fill(editor, 140, 'First')
    refused(t, editor, 'Termi-nous', 'a name already used is refused', 'already')
    fill(editor, 140, 'Renamed ' + TAG)
    click(editor, IDOK)
    closed(editor)
    listview_select(lv, t.proc.pid, 0)
    click(dialog, 303)
    rows = wait_until(lambda: len(listview_rows(lv, t.proc.pid, 3)) == 1 and listview_rows(lv, t.proc.pid, 3), 4.0)
    t.check(bool(rows) and rows[0][0] == 'Renamed ' + TAG, 'edited, and the first one removed', repr(rows))
    tick(dialog, 304, not before)
    click(dialog, IDOK)
    closed(dialog)
    want = [{'name': 'Renamed ' + TAG, 'url': 'https://192.0.2.1:8443/', 'acceptUntrustedCertificate': True,
             'production': True, 'timezone': 'Australia/Darwin'}]
    t.check(wait_until(lambda: hosts_of(saved(t, None), 'webconsoles') == want, 6.0), 'settings.json has it as entered',
            json.dumps(hosts_of(saved(t, None), 'webconsoles')))
    s = json.load(open(t.settings_path, encoding='utf-8'))
    t.check(any(k.lower().startswith('webconsoles') and v is (not before) for k, v in s.items()),
            'and the local network certificates box', repr({k: v for k, v in s.items() if 'onsole' in k and v != want}))


def web_page(t, page, asked):
    subprocess.run([os.path.abspath(DEFAULT_EXE), '--profile', 'Web Page'], timeout=15, check=False)
    time.sleep(1.5)
    user32.PostMessageW(t.bar(), 0x0102, ord('1'), 0)  # WM_CHAR: the menu's one row, "Open a web page..."
    dialog = window('Open a Web Page', 3.0)
    t.check(bool(dialog), 'Web Page asks for an address when started with --profile')
    if not dialog:  # from the tab's menu: the saved page is its first row, Web Page the second
        user32.PostMessageW(t.hwnd, 0x0312, 100, 0)  # WM_HOTKEY: the first section's key
        time.sleep(1.0)
        user32.PostMessageW(t.bar(), 0x0102, ord('2'), 0)
        time.sleep(1.0)
        user32.PostMessageW(t.bar(), 0x0102, ord('1'), 0)
        dialog = window('Open a Web Page')
        t.check(bool(dialog), "and from the tab's menu")
    if not dialog:
        return
    time.sleep(0.5)  # found before its controls are made
    fill(dialog, 145, 'file:///C:/Windows/win.ini')
    refused(t, dialog, 'Termi-nous', 'a file:// address is refused', 'http')
    fill(dialog, 145, page)
    click(dialog, IDOK)
    closed(dialog)
    t.check(wait_until(lambda: '/' in asked, 15.0), 'and the page is opened')


def password_from(t, kind, dialog, editor_title, name_id, host_id, from_id, box_title, key):
    editor = window(editor_title)
    t.check(bool(editor), kind + ': the editor opened')
    if not editor:
        return
    ref = 'cred:' + CRED
    t.check(ref in combo_items(editor, from_id), kind + ': Password from lists the Credential Manager entry')
    fill(editor, name_id, kind + ' ' + TAG)
    fill(editor, host_id, '192.0.2.1')
    fill(editor, from_id, 'hunter2')
    refused(t, editor, box_title, kind + ': one that can\'t name an entry is refused', '')
    fill(editor, from_id, ref)
    shot_window('editors-' + kind.lower().replace(' ', '-'), editor)
    click(editor, IDOK)
    t.check(closed(editor), kind + ': the entry is taken')
    if kind == 'Remote Desktop':
        click(dialog, IDOK)
        closed(dialog)
    entry = wait_until(lambda: next((h for h in hosts_of(saved(t, None) or {}, {'rdpHosts': 'rdp', 'ftpSites': 'ftp'}[key]) if h.get('name') == kind + ' ' + TAG), None), 6.0)
    t.check(bool(entry) and entry.get('passwordFrom') == ref, kind + ': saved with it', json.dumps(entry))


def main():
    asked = []

    class Page(http.server.BaseHTTPRequestHandler):
        def do_GET(self):
            asked.append(self.path)
            body = b'<!doctype html><title>Editors test</title><h1>Editors test</h1>'
            self.send_response(200)
            self.send_header('Content-Type', 'text/html')
            self.send_header('Content-Length', str(len(body)))
            self.end_headers()
            self.wfile.write(body)

        def log_message(self, *_):
            pass

    server = http.server.ThreadingHTTPServer(('127.0.0.1', 0), Page)
    threading.Thread(target=server.serve_forever, daemon=True).start()
    page = 'http://127.0.0.1:%d/' % server.server_address[1]
    blob = ctypes.create_string_buffer(b'made-up', 7)
    entry = CREDENTIAL(Type=1, TargetName=CRED, CredentialBlobSize=7, CredentialBlob=ctypes.cast(blob, ctypes.c_void_p),
                       Persist=1, UserName='tn-live')
    if not advapi32.CredWriteW(ctypes.byref(entry), 0):
        raise SystemExit('CredWrite failed (%d)' % ctypes.get_last_error())
    try:
        with Live(tabs=[pane('Command Prompt')], start_wait=5,
                  settings={'webConsoles': [{'name': 'First', 'url': page}], 'rdpHosts': [], 'ftpSites': [],
                            'sectionOrder': ['Web Consoles']}) as t:
            web_consoles(t, page)
            web_page(t, page, asked)
            t.give_back_foreground()

            palette(t, 'Remote Desktop Hosts')
            dialog = window('Remote Desktop Hosts')
            t.check(bool(dialog), 'Remote Desktop Hosts... opened')
            if dialog:
                click(dialog, 301)
                password_from(t, 'Remote Desktop', dialog, 'Add Remote Desktop Host', 140, 141, 147, 'Termi-nous', 'rdpHosts')
            t.give_back_foreground()

            palette(t, 'FTP Sites')
            dialog = window('FTP')
            t.check(bool(dialog), 'FTP Sites... opened')
            if dialog:
                click(dialog, 103)
                password_from(t, 'FTP', dialog, 'New FTP Site', 200, 201, 206, 'FTP Site', 'ftpSites')
                user32.PostMessageW(dialog, WM_CLOSE, 0, 0)
        failures = t.failures
        with Live(tabs=[pane('Command Prompt')], start_wait=2, args=['--profile', 'Web Page']) as t:
            user32.PostMessageW(t.bar(), 0x0102, ord('1'), 0)
            dialog = window('Open a Web Page')
            t.check(bool(dialog), 'and when Termi-nous itself starts with --profile "Web Page"')
            if dialog:
                click(dialog, IDCANCEL)
            t.give_back_foreground()
        return failures + t.failures
    finally:
        advapi32.CredDeleteW(CRED, 1, 0)
        server.shutdown()


if __name__ == '__main__':
    raise SystemExit(1 if main() else 0)
