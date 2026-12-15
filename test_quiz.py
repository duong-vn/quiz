"""Integration tests for the Linux/WSL server; no third-party Python modules."""
import secrets
import select
import socket
import subprocess
import tempfile
import unittest
from pathlib import Path

SERVER = Path(__file__).resolve().with_name('server')


class Session:
    def __init__(self, port):
        self.sock = socket.create_connection(('127.0.0.1', port), timeout=10)
        self.reader = self.sock.makefile('rb')

    def send(self, line):
        self.sock.sendall(line.encode() + b'\n')

    def line(self):
        raw = self.reader.readline(2048)
        if not raw.endswith(b'\n'):
            raise AssertionError('Server closed or sent an incomplete response')
        return raw.decode().rstrip('\n')

    def close(self):
        self.reader.close()
        self.sock.close()


class QuizTests(unittest.TestCase):
    def setUp(self):
        directory = tempfile.TemporaryDirectory()
        self.addCleanup(directory.cleanup)
        self.cwd = Path(directory.name)
        (self.cwd / 'questions.tsv').write_text('Test?\ta\tb\tc\td\tB\n', encoding='utf8')
        self.password = secrets.token_hex(12)
        self.start()

    def start(self):
        with socket.socket() as sock:
            sock.bind(('127.0.0.1', 0))
            self.port = sock.getsockname()[1]
        proc = subprocess.Popen([str(SERVER), str(self.port)], cwd=self.cwd, stdout=subprocess.PIPE)
        self.proc = proc
        self.addCleanup(self.stop, proc)
        print(f'Test server PID={proc.pid} port={self.port}; stop: kill -TERM {proc.pid}', flush=True)
        self.assertTrue(select.select([proc.stdout], [], [], 5)[0], 'Server startup timed out')
        self.assertEqual(proc.stdout.readline(), f'READY {self.port}\n'.encode())

    @staticmethod
    def stop(proc):
        if proc.poll() is None:
            proc.terminate()
            try:
                proc.wait(timeout=3)
            except subprocess.TimeoutExpired:
                proc.kill()
                proc.wait()
        proc.stdout.close()

    def connect(self):
        session = Session(self.port)
        self.addCleanup(session.close)
        return session

    def ok(self, s, cmd, expected):
        s.send(cmd)
        self.assertEqual(s.line(), expected)

    def user(self, name):
        s = self.connect()
        self.ok(s, f'REGISTER {name} {self.password}', 'OK REGISTER')
        self.ok(s, f'LOGIN {name} {self.password}', 'OK LOGIN')
        return s

    def paper(self, s):
        self.assertTrue(s.line().startswith('EVENT BEGIN 1 '))
        self.assertEqual(s.line(), 'QUESTION 1 Test? | A: a | B: b | C: c | D: d')

    def test_practice_and_framing(self):
        s = self.connect()
        s.sock.sendall(b'LI')
        s.sock.sendall(b'ST\n' + b'X' * 300 + b'\nLIST\n')
        self.assertEqual([s.line() for _ in range(3)], ['ERR LOGIN_REQUIRED', 'ERR BAD_LINE', 'ERR LOGIN_REQUIRED'])
        s = self.user('solo')
        self.ok(s, 'PRACTICE 1 20', 'OK PRACTICE 0')
        self.paper(s)
        s.sock.sendall(b'ANSWER 1 B\nSUBMIT\n')
        self.assertEqual([s.line() for _ in range(3)], ['OK ANSWER 1', 'OK SUBMIT', 'RESULT 1 1'])
        self.ok(s, 'PRACTICE 1 1', 'OK PRACTICE 0')
        self.paper(s)
        self.assertEqual(s.line(), 'RESULT 0 1')

    def test_room_and_persistence(self):
        host, guest, observer = [self.user(name) for name in ('host', 'guest', 'observer')]
        self.ok(host, 'CREATE 1 4', 'OK CREATE 1')
        self.ok(guest, 'JOIN 1', 'OK JOIN 1')
        self.ok(guest, 'START', 'ERR NOT_EDITABLE')
        observer.send('LIST')
        self.assertEqual(observer.line(), 'ROOM 1 WAITING host 1 4 2')
        self.assertEqual(observer.line(), 'OK LIST')
        self.ok(host, 'START', 'OK START')
        self.paper(host)
        self.paper(guest)
        self.ok(observer, 'JOIN 1', 'ERR CANNOT_JOIN')
        self.ok(observer, 'RESULTS 1', 'ERR NO_FINISHED_ROOM')
        observer.send('LIST')
        self.assertEqual(observer.line(), 'ROOM 1 RUNNING host 1 4 2')
        self.assertEqual(observer.line(), 'OK LIST')
        self.ok(host, 'ANSWER 1 B', 'OK ANSWER 1')
        self.ok(host, 'SUBMIT', 'OK SUBMIT')
        self.ok(host, 'ANSWER 1 C', 'ERR NOT_EDITABLE')
        self.assertEqual(guest.line(), 'RESULT 0 1')
        self.assertEqual(host.line(), 'RESULT 1 1')
        self.stop(self.proc)
        self.start()
        s = self.connect()
        self.ok(s, 'LOGIN observer ' + self.password + 'x', 'ERR LOGIN')
        self.ok(s, 'LOGIN observer ' + self.password, 'OK LOGIN')
        s.send('LIST')
        self.assertEqual(s.line(), 'ROOM 1 FINISHED host 1 4 2')
        self.assertEqual(s.line(), 'OK LIST')
        s.send('RESULTS 1')
        self.assertEqual([s.line() for _ in range(3)], ['SCORE host 1 1', 'SCORE guest 0 1', 'OK RESULTS'])


if __name__ == '__main__':
    unittest.main()
