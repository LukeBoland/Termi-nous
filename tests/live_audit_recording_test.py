# Live test of session audit logging (audit.jsonl) and on-demand asciicast recording in the running program
# (see live_harness.py), using a temporary logDirectory:
#   - Enables global auditLogging in settings.json
#   - Runs a command containing a secret in Command Prompt
#   - Starts recording via "Toggle Session Recording (Asciicast)" in the command palette, runs a command, stops recording
#   - Verifies audit.jsonl contains session_start, redacted command (secret stripped), recording_start, recording_stop,
#     and session_end
#   - Verifies the saved .cast file is valid asciicast v2 containing the recorded output
#
#   python tests\live_audit_recording_test.py
import glob
import json
import os
import shutil
import tempfile
import time

from live_harness import Live, VK_CONTROL, VK_RETURN, VK_SHIFT, pane

VK_P = 0x50


def main():
    log_dir = tempfile.mkdtemp(prefix='tn_live_audit_')
    try:
        with Live(tabs=[pane('Command Prompt')], start_wait=5,
                  settings={'auditLogging': True, 'logDirectory': log_dir}) as t:
            # 1. Run a command with a made-up secret (must be redacted in audit.jsonl).
            t.run('echo audit_check_ok DB_PASSWORD=LiveSecretValue777', wait=1.5)

            # 2. Start asciicast recording from the command palette.
            t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.5)
            t.send_text('Toggle Session Recording')
            time.sleep(0.4)
            t.press(VK_RETURN, wait=0.8)

            # 3. Emit output while recording.
            t.run('echo asciicast_marker_line_42', wait=1.5)

            # 4. Stop asciicast recording from the command palette.
            t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.5)
            t.send_text('Toggle Session Recording')
            time.sleep(0.4)
            t.press(VK_RETURN, wait=0.8)

            # 5. Exit shell cleanly so session_end with exitCode 0 is logged.
            t.run('exit 0', wait=1.2)

        # Inspect files after Termi-nous exits.
        failures = t.failures

        def check(ok, msg, detail=''):
            nonlocal failures
            if ok:
                print('ok    ', msg)
            else:
                print('FAILED', msg + (': ' + detail if detail else ''))
                failures += 1

        audit_path = os.path.join(log_dir, 'audit.jsonl')
        check(os.path.isfile(audit_path), 'audit.jsonl created in logDirectory')
        events = []
        raw_audit = ''
        if os.path.isfile(audit_path):
            raw_audit = open(audit_path, encoding='utf-8').read()
            for line in raw_audit.splitlines():
                if line.strip():
                    events.append(json.loads(line))
        kinds = [e.get('event') for e in events]
        check('session_start' in kinds and 'session_end' in kinds,
              'audit.jsonl recorded session_start and session_end', str(kinds))
        check('recording_start' in kinds and 'recording_stop' in kinds,
              'audit.jsonl recorded recording_start and recording_stop', str(kinds))
        cmds = [e.get('command', '') for e in events if e.get('event') == 'command']
        check(any('audit_check_ok' in c and 'DB_PASSWORD=[REDACTED]' in c for c in cmds),
              'audit.jsonl recorded command with DB_PASSWORD redacted', str(cmds))
        check('LiveSecretValue777' not in raw_audit,
              'raw secret never appears in audit.jsonl')

        casts = glob.glob(os.path.join(log_dir, '*.cast'))
        check(len(casts) == 1, 'exactly one .cast recording created', str(casts))
        if casts:
            lines = open(casts[0], encoding='utf-8').read().splitlines()
            header = json.loads(lines[0]) if lines else {}
            check(header.get('version') == 2 and header.get('width', 0) > 0 and header.get('height', 0) > 0,
                  'asciicast v2 header is valid', str(header))
            frames = [json.loads(ln) for ln in lines[1:] if ln.strip()]
            combined = ''.join(f[2] for f in frames if len(f) == 3 and f[1] == 'o')
            check('asciicast_marker_line_42' in combined,
                  'asciicast recording captured session output', repr(combined[:200]))

        return 1 if failures else 0
    finally:
        shutil.rmtree(log_dir, ignore_errors=True)


if __name__ == '__main__':
    raise SystemExit(main())
