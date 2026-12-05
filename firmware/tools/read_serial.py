# SPDX-License-Identifier: AGPL-3.0-or-later
"""Restart the board and print what it says for a while.

    python firmware/tools/read_serial.py <port> [seconds]      e.g. COM5 or /dev/ttyUSB0

Needs pyserial (PlatformIO brings it along).
"""
import sys
import time

import serial

if len(sys.argv) < 2:
    sys.exit(__doc__)
port = sys.argv[1]
seconds = float(sys.argv[2]) if len(sys.argv) > 2 else 15

s = serial.Serial()
s.port = port
s.baudrate = 115200
s.timeout = 0.2
s.dtr = False  # keep the board out of its download mode
s.rts = False
s.open()
s.rts = True   # pull reset low...
time.sleep(0.15)
s.rts = False  # ...and let it start
end = time.time() + seconds
buf = b''
while time.time() < end:
    buf += s.read(4096)
s.close()
text = buf.decode('utf-8', errors='replace')
sys.stdout.buffer.write(text.encode('utf-8', errors='replace'))
