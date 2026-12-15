# Records what an AI agent draws on start-up, as an asciicast, for looking at how it marks its cursor (see
# FindDrawnCursor in src/PaneGrid.cpp). Starts the agent, waits, and saves the recording; sends the agent nothing.
#
#   python tests\capture_agent_screen.py claude [out.cast]
import glob
import os
import shutil
import sys
import tempfile
import time

from live_cursor_focus_test import Other
from live_harness import Live, VK_CONTROL, VK_RETURN, VK_SHIFT, pane, user32

VK_P = 0x50


def toggle_recording(t):
    t.press(VK_P, [VK_CONTROL, VK_SHIFT], 0.5)
    t.send_text('Toggle Session Recording')
    time.sleep(0.4)
    t.press(VK_RETURN, wait=0.8)


def main():
    agent = sys.argv[1] if len(sys.argv) > 1 else 'claude'
    out = sys.argv[2] if len(sys.argv) > 2 else os.path.join(os.environ['TEMP'], 'tn_agent_%s.cast' % agent)
    log_dir = tempfile.mkdtemp(prefix='tn_agent_cast_')
    try:
        with Live(tabs=[pane('Command Prompt')], keyboard=True, start_wait=5, settings={'logDirectory': log_dir}) as t:
            other = Other(t.hwnd)
            try:
                user32.SetForegroundWindow(t.hwnd)
                time.sleep(0.4)
                toggle_recording(t)
                t.send_text(agent + '\r')
                time.sleep(20.0)
                # The focus away and back, twice: what the agent draws when told (focus reports, DECSET 1004).
                for _ in range(2):
                    other.take_focus()
                    time.sleep(3.0)
                    user32.SetForegroundWindow(t.hwnd)
                    time.sleep(3.0)
                other.take_focus()
                time.sleep(3.0)
                user32.SetForegroundWindow(t.hwnd)
                time.sleep(0.4)
                toggle_recording(t)
            finally:
                other.close()
        casts = glob.glob(os.path.join(log_dir, '*.cast'))
        if not casts:
            print('FAILED no recording was saved')
            return 1
        shutil.copyfile(casts[0], out)
        print('saved', out)
        return 0
    finally:
        shutil.rmtree(log_dir, ignore_errors=True)


if __name__ == '__main__':
    raise SystemExit(main())
