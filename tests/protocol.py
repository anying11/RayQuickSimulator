"""Run in the integration test's isolated data directory."""
import socket
from pathlib import Path
from contextlib import ExitStack

def receive(sock, end):
    data = b''
    while not data.endswith(end):
        part = sock.recv(1024)
        assert part, data
        data += part
    return data

Path('data/8/camera.json').write_text('{"left":[[11,22]],"right":[[33,44]]}')
with ExitStack() as stack:
    cameras = [stack.enter_context(socket.create_connection((f'127.0.0.{n}',50500),3)) for n in range(1,9)]
    for i, cam in enumerate(cameras,1):
        assert receive(cam,b'$') == b'^cmd,CAMERA_TYPE,1,2$'
        cam.sendall(b'^cmd,test,')
        cam.sendall(f'{200+i},takeShot,$'.encode())
        body = 'NOT_MOVE,' if i < 8 else 'LEFTPOS,11,22,RIGHTPOS,33,44,'
        assert receive(cam,b'$') == f'^cmd,CAMERAPOS,test,{200+i},{body}$'.encode()
with socket.create_connection(('127.0.0.1',50000),3) as dev:
    dev.sendall(b'tempVal')
    dev.sendall(b'ue:0:0:\r\nReadParam:0:0:\r\n')
    assert receive(dev,b'\n') == b'tempValue:32.100000\r\n'
    dev.sendall(b'Unknown:0:0:\r\n')
    assert receive(dev,b'\n') == b'Unknown:0:0:0:\r\n'
print('PASS: 8 cameras, replay, reconnect, framing, unknown command')
