import sys, time, subprocess, serial
S=sys.argv[1]; chan=sys.argv[2]; mhz=sys.argv[3]; pl=sys.argv[4:]
s=serial.Serial("/dev/cu.usbmodem11201",115200,timeout=0.2)
def tx(c):
    s.write(c.encode()+b"\r\n"); time.sleep(0.4); s.read(4096)
tx("wifiscwout -e 0 -c %s"%chan)
for p in pl:
    t0=time.time(); tx(f"wifiscwout -e 1 -c {chan} -p {p}")
    r=subprocess.run(["python3","-I","/Users/nathan/Documents/projects/fpv/C5VRX/p4usb/tools/iqcap.py","-c",mhz,"-n","500000","-o",f"cw{chan}_p{p}","-d",S+"/cap"],capture_output=True,text=True)
    tx(f"wifiscwout -e 0 -c {chan}")
    print(p, "burst %.1fs"%(time.time()-t0), r.stdout.strip().splitlines()[-1] if r.stdout else r.stderr[-200:], flush=True)
