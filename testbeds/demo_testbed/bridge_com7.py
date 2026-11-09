import socket
import serial
import threading
import sys
import time

def socket_to_serial(sock, ser, stop_evt):
    while not stop_evt.is_set():
        try:
            data = sock.recv(1024)
            if not data:
                break
            ser.write(data)
        except Exception as e:
            break
    stop_evt.set()

def serial_to_socket(ser, sock, stop_evt):
    while not stop_evt.is_set():
        try:
            data = ser.read(ser.in_waiting or 1)
            if data:
                sock.sendall(data)
        except Exception as e:
            break
    stop_evt.set()

def main():
    port = 'COM7'
    host = '0.0.0.0'
    tcp_port = 7777

    print(f"Opening {port} at 115200 baud...")
    ser = serial.Serial()
    ser.port = port
    ser.baudrate = 115200
    ser.dtr = True
    ser.rts = True
    ser.timeout = 0.5
    ser.open()

    server = socket.socket(socket.AF_INET, socket.SOCK_STREAM)
    server.setsockopt(socket.SOL_SOCKET, socket.SO_REUSEADDR, 1)
    server.bind((host, tcp_port))
    server.listen(1)
    print(f"Bridge listening on {host}:{tcp_port} for zeraxa connection...")

    try:
        while True:
            conn, addr = server.accept()
            print(f"Client connected from {addr}")
            stop_evt = threading.Event()
            t1 = threading.Thread(target=socket_to_serial, args=(conn, ser, stop_evt))
            t2 = threading.Thread(target=serial_to_socket, args=(ser, conn, stop_evt))
            t1.daemon = True
            t2.daemon = True
            t1.start()
            t2.start()
            while not stop_evt.is_set():
                time.sleep(0.5)
            print("Client disconnected, waiting for new connection...")
            conn.close()
    except KeyboardInterrupt:
        pass
    finally:
        ser.close()
        server.close()

if __name__ == '__main__':
    main()
