# Draws Images\termi-nous.png, the plugin's picture in PowerToys Run: the top-left of a
# terminal screen with a "~" prompt, matching Termi-nous's application icon.
#
#   python tools\powertoys-run\make_icon.py
import os
import sys

tools_dir = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, tools_dir)
import make_icon

if __name__ == '__main__':
    make_icon.main()
