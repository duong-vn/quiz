"""Integration tests for HTTP static serving, WebSocket RFC 6455 framing,
and cross-client interoperability (WebSocket + raw TCP on the same server).
Uses only the Python standard library.
"""
import base64
import hashlib
import os
import secrets
import select
import shutil
import socket
import struct
import subprocess
import tempfile
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parent
SERVER = ROOT / 'server'
WEB_DIR = ROOT / 'web'
WS_GUID = '258EAFA5-E914-47DA-95CA-C5AB0DC85B11'


class TcpSession:
    def __init__(self, port):
        self.sock = socket.create_connection(('127.0.0.1', port), timeout=10)
        self.reader = self.sock.makefile('rb')

    def send(self, line):
        self.sock.sendall(line.encode() + b'\n')

    def line(self):
        raw = self.reader.readline(2048)
        if not raw.endswith(b'\n'):
            raise AssertionError('TCP peer closed or sent incomplete line')
        return raw.decode().rstrip('\n')

    def close(self):
        self.reader.close()
        self.sock.close()


class WsSession:
    def __init__(self, port, key=None, extra_headers=''):
        self.sock = socket.create_connection(('127.0.0.1', port), timeout=10)
        self.key = key or base64.b64encode(os.urandom(16)).decode()
        req = (
            f'GET /ws HTTP/1.1\r\n'
            f'Host: 127.0.0.1:{port}\r\n'
            f'Upgrade: websocket\r\n'
            f'Connection: keep-alive, Upgrade\r\n'
            f'Sec-WebSocket-Key: {self.key}\r\n'
            f'Sec-WebSocket-Version: 13\r\n'
            f'{extra_headers}\r\n'
        ).encode()
        self.sock.sendall(req)
        self.buf = bytearray()
        while b'\r\n\r\n' not in self.buf:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise AssertionError('EOF during WebSocket handshake')
            self.buf.extend(chunk)
        end = self.buf.index(b'\r\n\r\n') + 4
        self.handshake = bytes(self.buf[:end]).decode()
        del self.buf[:end]

    def _read_exact(self, n):
        while len(self.buf) < n:
            chunk = self.sock.recv(4096)
            if not chunk:
                raise AssertionError('Unexpected EOF reading WS frame')
            self.buf.extend(chunk)
        out = bytes(self.buf[:n])
        del self.buf[:n]
        return out

    def send_frame(self, opcode, payload: bytes):
        mask = os.urandom(4)
        length = len(payload)
        hdr = bytearray([0x80 | opcode])
        if length < 126:
            hdr.append(0x80 | length)
        else:
            hdr.append(0x80 | 126)
            hdr.extend(struct.pack('!H', length))
        hdr.extend(mask)
        masked = bytes(payload[i] ^ mask[i & 3] for i in range(length))
        self.sock.sendall(bytes(hdr) + masked)

    def send_text(self, text: str):
        self.send_frame(0x1, text.encode())

    def recv_frame(self):
        b0, b1 = self._read_exact(2)
        opcode = b0 & 0x0F
        masked = (b1 & 0x80) != 0
        if masked:
            raise AssertionError('Server frame must not be masked')
        length = b1 & 0x7F
        if length == 126:
            length = struct.unpack('!H', self._read_exact(2))[0]
        elif length == 127:
            length = struct.unpack('!Q', self._read_exact(8))[0]
        data = self._read_exact(length)
        return opcode, data

    def recv_text(self):
        op, data = self.recv_frame()
        if op != 0x1:
            raise AssertionError(f'Expected text frame (0x1), got {op:#x}')
        return data.decode()

    def close(self):
        self.sock.close()


def http_raw(port, raw_req: bytes) -> bytes:
    with socket.create_connection(('127.0.0.1', port), timeout=10) as s:
        s.sendall(raw_req)
        chunks = []
        while True:
            data = s.recv(8192)
            if not data:
                break
            chunks.append(data)
        return b''.join(chunks)


class WebAndInteropTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.cwd = Path(directory.name)
        (self.cwd / 'questions.tsv').write_text('Test?\ta\tb\tc\td\tB\n', encoding='utf8')
        shutil.copytree(WEB_DIR, self.cwd / 'web')
        self.password = secrets.token_hex(12)

        with socket.socket() as sock:
            sock.bind(('127.0.0.1', 0))
            self.port = sock.getsockname()[1]

        proc = subprocess.Popen([str(SERVER), str(self.port)], cwd=self.cwd, stdout=subprocess.PIPE)
        self.addCleanup(self._stop, proc)
        self.assertTrue(select.select([proc.stdout], [], [], 5)[0], 'Server startup timed out')
        self.assertEqual(proc.stdout.readline(), f'READY {self.port}\n'.encode())

    @staticmethod
    def _stop(proc):
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
        proc.stdout.close()

    def test_http_static_and_security(self):
        resp = http_raw(self.port, f'GET / HTTP/1.1\r\nHost: 127.0.0.1:{self.port}\r\n\r\n'.encode())
        head, body = resp.split(b'\r\n\r\n', 1)
        self.assertIn(b'200 OK', head)
        self.assertIn(b'text/html; charset=utf-8', head)
        self.assertEqual(body, (WEB_DIR / 'index.html').read_bytes())

        for route, fname in [('/style.css', 'style.css'), ('/app.js', 'app.js'), ('/favicon.svg', 'favicon.svg')]:
            r = http_raw(self.port, f'GET {route} HTTP/1.1\r\nHost: 127.0.0.1:{self.port}\r\n\r\n'.encode())
            h, b = r.split(b'\r\n\r\n', 1)
            self.assertIn(b'200 OK', h)
            self.assertEqual(b, (WEB_DIR / fname).read_bytes())

        # HEAD returns headers without body
        r_head = http_raw(self.port, f'HEAD /app.js HTTP/1.1\r\nHost: 127.0.0.1:{self.port}\r\n\r\n'.encode())
        h, b = r_head.split(b'\r\n\r\n', 1)
        self.assertIn(b'200 OK', h)
        self.assertEqual(b, b'')

        # Unknown / traversal routes rejected with 404
        r_404 = http_raw(self.port, f'GET /../quiz.db HTTP/1.1\r\nHost: 127.0.0.1:{self.port}\r\n\r\n'.encode())
        self.assertTrue(r_404.startswith(b'HTTP/1.1 404'))

        # Cross-origin WebSocket upgrade rejected with 403
        r_403 = http_raw(
            self.port,
            (
                f'GET /ws HTTP/1.1\r\n'
                f'Host: 127.0.0.1:{self.port}\r\n'
                f'Origin: http://evil.example\r\n'
                f'Upgrade: websocket\r\n'
                f'Connection: Upgrade\r\n'
                f'Sec-WebSocket-Key: dGhlIHNhbXBsZSBub25jZQ==\r\n'
                f'Sec-WebSocket-Version: 13\r\n\r\n'
            ).encode(),
        )
        self.assertTrue(r_403.startswith(b'HTTP/1.1 403'))

    def test_rfc6455_handshake_and_ping_pong(self):
        # Verify exact RFC 6455 Section 4.2.2 test vector
        ws = WsSession(
            self.port,
            key='dGhlIHNhbXBsZSBub25jZQ==',
            extra_headers=f'Origin: http://127.0.0.1:{self.port}\r\n',
        )
        self.addCleanup(ws.close)
        self.assertTrue(ws.handshake.startswith('HTTP/1.1 101 Switching Protocols'))
        expected = base64.b64encode(hashlib.sha1(('dGhlIHNhbXBsZSBub25jZQ==' + WS_GUID).encode()).digest()).decode()
        self.assertEqual(expected, 's3pPLMBiTxaQ9kYGzzhZRbK+xOo=')
        self.assertIn(f'Sec-WebSocket-Accept: {expected}\r\n', ws.handshake)

        # Ping -> Pong
        ws.send_frame(0x9, b'ping-check')
        op, payload = ws.recv_frame()
        self.assertEqual((op, payload), (0xA, b'ping-check'))

        # QUIT -> OK QUIT + clean close 1000
        ws.send_text('QUIT')
        self.assertEqual(ws.recv_text(), 'OK QUIT')
        op, code = ws.recv_frame()
        self.assertEqual((op, code), (0x8, b'\x03\xe8'))

    def test_websocket_and_tcp_shared_room(self):
        web_host = WsSession(self.port, extra_headers=f'Origin: http://127.0.0.1:{self.port}\r\n')
        self.addCleanup(web_host.close)
        cli_guest = TcpSession(self.port)
        self.addCleanup(cli_guest.close)

        # Host registers & logs in via WebSocket (test pipelined commands too)
        web_host.send_text(f'REGISTER webhost {self.password}')
        self.assertEqual(web_host.recv_text(), 'OK REGISTER')
        web_host.send_text(f'LOGIN webhost {self.password}')
        self.assertEqual(web_host.recv_text(), 'OK LOGIN')

        # Guest registers & logs in via raw TCP terminal protocol
        cli_guest.send(f'REGISTER cliguest {self.password}')
        self.assertEqual(cli_guest.line(), 'OK REGISTER')
        cli_guest.send(f'LOGIN cliguest {self.password}')
        self.assertEqual(cli_guest.line(), 'OK LOGIN')

        # Host creates room on WebSocket; guest sees it and joins on TCP
        web_host.send_text('CREATE 1 3')
        self.assertEqual(web_host.recv_text(), 'OK CREATE 1')

        cli_guest.send('LIST')
        self.assertEqual(cli_guest.line(), 'ROOM 1 WAITING webhost 1 3 1')
        self.assertEqual(cli_guest.line(), 'OK LIST')
        cli_guest.send('JOIN 1')
        self.assertEqual(cli_guest.line(), 'OK JOIN 1')

        # Host starts exam on WebSocket; both receive identical question
        web_host.send_text('START')
        self.assertEqual(web_host.recv_text(), 'OK START')
        self.assertTrue(web_host.recv_text().startswith('EVENT BEGIN 1 '))
        self.assertEqual(web_host.recv_text(), 'QUESTION 1 Test? | A: a | B: b | C: c | D: d')

        self.assertTrue(cli_guest.line().startswith('EVENT BEGIN 1 '))
        self.assertEqual(cli_guest.line(), 'QUESTION 1 Test? | A: a | B: b | C: c | D: d')

        # Host answers correctly (B) via WS; guest answers wrongly (A) via TCP
        web_host.send_text('ANSWER 1 B')
        self.assertEqual(web_host.recv_text(), 'OK ANSWER 1')
        web_host.send_text('SUBMIT')
        self.assertEqual(web_host.recv_text(), 'OK SUBMIT')

        cli_guest.send('ANSWER 1 A')
        self.assertEqual(cli_guest.line(), 'OK ANSWER 1')

        # Room expires after 3s -> both get their own scores
        self.assertEqual(web_host.recv_text(), 'RESULT 1 1')
        self.assertEqual(cli_guest.line(), 'RESULT 0 1')

        # Both can inspect archived scoreboard
        web_host.send_text('RESULTS 1')
        self.assertEqual(
            [web_host.recv_text() for _ in range(3)],
            ['SCORE webhost 1 1', 'SCORE cliguest 0 1', 'OK RESULTS'],
        )


if __name__ == '__main__':
    unittest.main()
