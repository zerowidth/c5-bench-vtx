"""Print the C5's serial port: $PORT, or the only ESP USB-serial-JTAG port attached. Exits non-zero, listing the
candidates, when there are several, so a task never flashes some other board on the bench by guessing."""
import os, sys
from serial.tools import list_ports

if os.environ.get("PORT"):
    print(os.environ["PORT"]); sys.exit()
esp = [p for p in list_ports.comports() if p.vid == 0x303A and p.pid == 0x1001]
if len(esp) == 1:
    print(esp[0].device); sys.exit()
print("no ESP USB-serial port found" if not esp else "several ESP USB-serial ports; set PORT to the C5's:", file=sys.stderr)
# Only USB descriptors: opening a port would reset a board another session may be using.
for p in esp:
    print("  %s  MAC %s  USB location %s  %s" % (p.device, p.serial_number, p.location, p.product or p.description),
          file=sys.stderr)
if esp: print("The firmware prints its MAC when it starts; the USB location follows the hub port.", file=sys.stderr)
sys.exit(1)
