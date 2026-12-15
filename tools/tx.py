import os, sys, time, serial
s = serial.Serial(os.environ.get("PORT") or sys.exit("set PORT to the C5's serial port"), 115200, timeout=0.2)
def tx(c, wait=0.3):
    s.reset_input_buffer(); s.write(c.encode()+b"\r\n"); time.sleep(wait)
    return s.read(8192).decode(errors="replace")
if __name__ == "__main__":
    time.sleep(1.5); s.write(b"\r\n"); time.sleep(0.3); s.read(8192)
    for c in sys.argv[1:]: print(">", c); print(tx(c))
