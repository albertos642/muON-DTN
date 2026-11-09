import serial
import threading
import time

def node_b_reader(port, stop_evt):
    try:
        s = serial.Serial()
        s.port = port
        s.baudrate = 115200
        s.dtr = True
        s.rts = True
        s.timeout = 0.2
        s.open()
        total_bytes = 0
        while not stop_evt.is_set():
            data = s.read(s.in_waiting or 1)
            if data:
                total_bytes += len(data)
                print(f"[NodeB COM7 Raw] Read {len(data)} bytes (total {total_bytes}): {data[:30]}", flush=True)
        s.close()
    except Exception as e:
        print(f"[NodeB Error] {e}", flush=True)

def node_a_reader(port, stop_evt):
    try:
        s = serial.Serial()
        s.port = port
        s.baudrate = 115200
        s.dtr = True
        s.rts = True
        s.timeout = 0.2
        s.open()
        while not stop_evt.is_set():
            line = s.readline()
            if line:
                decoded = line.decode('utf-8', errors='replace').strip()
                if decoded:
                    print(f"[NodeA] {decoded}", flush=True)
        s.close()
    except Exception as e:
        print(f"[NodeA Error] {e}", flush=True)

stop_evt = threading.Event()
tb = threading.Thread(target=node_b_reader, args=('COM7', stop_evt))
tb.start()

# For Node A, keep port in main thread
s_a = serial.Serial('COM4', 115200, timeout=0.2)
s_a.dtr = True
s_a.rts = True

time.sleep(1)
print("Sending command 'L' to Node A on COM4 (Send to Node B / IONe)...", flush=True)
s_a.write(b'L')

t_end = time.time() + 6
while time.time() < t_end:
    line = s_a.readline()
    if line:
        decoded = line.decode('utf-8', errors='replace').strip()
        if decoded:
            print(f"[NodeA] {decoded}", flush=True)

s_a.close()
stop_evt.set()
tb.join()
