import serial, time, threading, subprocess

s_sg = serial.Serial('COM10', 115200, timeout=0.1)
stop_event = threading.Event()
logs_sg = []

def reader_sg():
    while not stop_event.is_set():
        line = s_sg.readline()
        if line:
            logs_sg.append(line.decode('utf-8', errors='replace').strip())

t_sg = threading.Thread(target=reader_sg)
t_sg.start()

time.sleep(0.5)
print('--- SENDING TEST UDP PACKET FROM ZERAXA TO SUPERGATEWAY 10.1.73.57:4556 ---')
remote_cmd = 'python3 -c "import socket; s = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); s.sendto(b\'HELLO_SUPERGW\', (\'10.1.73.57\', 4556))"'
subprocess.run(['ssh', '-p', '64246', 'alberto@zeraxa', remote_cmd])

time.sleep(3)
stop_event.set()
t_sg.join()
s_sg.close()

print('=== LOGS SUPERGATEWAY (COM10) ===')
for l in logs_sg:
    print('  [SG]', l)
