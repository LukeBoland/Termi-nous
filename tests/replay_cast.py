# Writes an asciicast's output to the terminal, then waits: a recorded program's screen, shown again without the
# program (for the cursor focus test: TN_CURSOR_AGENT="python tests\replay_cast.py <file.cast>").
#
#   python tests\replay_cast.py file.cast [seconds to wait]
import json
import sys
import time


def main():
    lines = open(sys.argv[1], encoding='utf-8').read().splitlines()
    wait = float(sys.argv[2]) if len(sys.argv) > 2 else 60.0
    out = sys.stdout
    out.reconfigure(encoding='utf-8')
    for line in lines[1:]:
        if line.strip():
            event = json.loads(line)
            if event[1] == 'o':
                out.write(event[2])
    out.flush()
    time.sleep(wait)
    out.write('\x1b[?1049l\x1b[?25h')
    out.flush()


if __name__ == '__main__':
    main()
