import serial
import threading
import time
import subprocess

def reader(port, name, stop_evt):
    try:
        s = serial.Serial()
        s.port = port
        s.baudrate = 115200
        if port == 'COM10':
            s.dtr = False
            s.rts = False
        else:
            s.dtr = True
            s.rts = True
        s.timeout = 0.2
        s.open()
        while not stop_evt.is_set():
            line = s.readline()
            if line:
                decoded = line.decode('utf-8', errors='replace').strip()
                if decoded:
                    print(f"[{name}] {decoded}", flush=True)
        s.close()
    except Exception as e:
        print(f"[{name} Error] {e}", flush=True)

stop_evt = threading.Event()
t10 = threading.Thread(target=reader, args=('COM10', 'SuperGW', stop_evt))
t4 = threading.Thread(target=reader, args=('COM4', 'NodeA', stop_evt))
t10.start()
t4.start()

print("Waiting 12s for system stabilization...")
time.sleep(12)
print("Sending bundle from IONe on zeraxa...")
remote_cmd = "echo TOGGLE > /tmp/cmd.txt && bpsendfile ipn:268500001.2 ipn:268500002.2 /tmp/cmd.txt && tail -n 10 ion.log"
res = subprocess.run(["ssh", "-p", "64246", "alberto@zeraxa", remote_cmd], capture_output=True, text=True)
print("IONe stdout:\n", res.stdout, flush=True)
if res.stderr:
    print("IONe stderr:\n", res.stderr, flush=True)

time.sleep(8)
stop_evt.set()
t10.join()
t4.join()
