"""VM の DAP サーバーの自動確認（docs/vm-debugger-d3.md）

VS Code がデバッグを始める時と同じ順番で DAP のメッセージを送り、答えを確かめる。

  python Tools/VmDap/dap_smoke_test.py            … ゲームを起動して Player.cs:53 で止める
  python Tools/VmDap/dap_smoke_test.py --vmcalc   … 四則演算のサンプルを Calculator.cs:30 で止める

Marionette.exe（Debug）と GameContent.mvm（版 4 以上）がある前提。
"""
import json
import os
import socket
import subprocess
import sys
import time

ROOT = os.path.abspath(os.path.join(os.path.dirname(__file__), '..', '..'))
EXE = os.environ.get('MARIONETTE_EXE') or os.path.join(ROOT, 'bin', 'x64', 'Debug', 'Marionette.exe')  # 別の場所の exe を試す時は MARIONETTE_EXE
PORT = 4712


class Client:
    def __init__(self, port):
        # ゲームが待ち受けを始めるまで、つながるまで何度か試す
        for _ in range(100):
            try:
                self.sock = socket.create_connection(('127.0.0.1', port))
                break
            except OSError:
                time.sleep(0.2)
        else:
            raise RuntimeError('つながりません')
        self.buf = b''
        self.seq = 1
        self.events = []

    def send(self, command, arguments=None):
        msg = {'seq': self.seq, 'type': 'request', 'command': command}
        if arguments is not None:
            msg['arguments'] = arguments
        self.seq += 1
        body = json.dumps(msg).encode('utf-8')
        self.sock.sendall(b'Content-Length: %d\r\n\r\n' % len(body) + body)
        return msg['seq']

    def read(self, timeout=20):
        self.sock.settimeout(timeout)
        while b'\r\n\r\n' not in self.buf:
            self.buf += self.sock.recv(65536)
        header, rest = self.buf.split(b'\r\n\r\n', 1)
        length = int(header.split(b':')[1])
        while len(rest) < length:
            rest += self.sock.recv(65536)
        self.buf = rest[length:]
        return json.loads(rest[:length].decode('utf-8'))

    def request(self, command, arguments=None):
        seq = self.send(command, arguments)
        while True:
            m = self.read()
            if m['type'] == 'response' and m['request_seq'] == seq:
                assert m['success'], m
                return m.get('body', {})
            self.events.append(m)

    def wait_event(self, name, timeout=20):
        for i, e in enumerate(self.events):
            if e.get('event') == name:
                return self.events.pop(i)
        end = time.time() + timeout
        while time.time() < end:
            m = self.read(timeout)
            if m['type'] == 'event' and m['event'] == name:
                return m
            self.events.append(m)
        raise RuntimeError(name + ' が来ません')


def show(title, value):
    print('---- ' + title)
    print(json.dumps(value, ensure_ascii=False, indent=1))


def main():
    vmcalc = '--vmcalc' in sys.argv
    if vmcalc:
        source = os.path.join(ROOT, 'GameContent', 'Calculator.cs')
        line, blank, args = 30, 34, [EXE, '--vmcalc', '7', '3', '--vmdap=%d' % PORT]  # 34 行目は空行（次のコードのある行にずれる）
    else:
        source = os.path.join(ROOT, 'GameContent', 'Player.cs')
        line, blank, args = 53, 92, [EXE, '--vmdap=%d' % PORT]  # 92 行目は空行（93 行目の Move にずれる）

    game = subprocess.Popen(args, cwd=os.path.dirname(EXE), stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    try:
        c = Client(PORT)
        # VS Code と同じ順番: initialize → launch → (initialized イベント) → setBreakpoints → configurationDone
        show('initialize', c.request('initialize', {'clientID': 'test', 'adapterID': 'marionette-vm',
                                                     'linesStartAt1': True, 'columnsStartAt1': True}))
        c.request('launch', {})
        c.wait_event('initialized')
        show('setBreakpoints', c.request('setBreakpoints', {'source': {'path': source},
                                                           'breakpoints': [{'line': line}, {'line': blank}]}))
        c.request('setExceptionBreakpoints', {'filters': []})
        c.request('configurationDone')

        stopped = c.wait_event('stopped')
        show('stopped', stopped['body'])
        show('threads', c.request('threads'))
        stack = c.request('stackTrace', {'threadId': 1})
        show('stackTrace', stack)
        frame = stack['stackFrames'][0]
        assert frame['line'] == line, frame
        scopes = c.request('scopes', {'frameId': frame['id']})['scopes']
        for s in scopes:
            show('variables: ' + s['name'], c.request('variables', {'variablesReference': s['variablesReference']}))
        name = 'diff' if vmcalc else 'y'
        show('evaluate ' + name, c.request('evaluate', {'expression': name, 'frameId': frame['id'], 'context': 'hover'}))

        # 次の行へ
        c.request('next', {'threadId': 1})
        stopped = c.wait_event('stopped')
        stack = c.request('stackTrace', {'threadId': 1})
        print('---- next の後: reason=%s line=%d' % (stopped['body']['reason'], stack['stackFrames'][0]['line']))
        assert stack['stackFrames'][0]['line'] == line + 1

        if vmcalc:
            # 続ける → サンプルが終わって terminated が来る
            c.request('continue', {'threadId': 1})
            c.wait_event('terminated')
            print('---- continue → terminated（サンプルが最後まで動いた）')
        else:
            # 続ける → 次のフレームでまた 53 行目に止まる → 停止ボタン（disconnect + terminateDebuggee）
            c.request('continue', {'threadId': 1})
            stopped = c.wait_event('stopped')
            stack = c.request('stackTrace', {'threadId': 1})
            print('---- continue の後: reason=%s line=%d（ブレークポイント 2: 空行 92 からずれた Move の 93 行目）' % (stopped['body']['reason'], stack['stackFrames'][0]['line']))
            c.request('disconnect', {'terminateDebuggee': True})
            print('---- disconnect（terminateDebuggee）')
        game.wait(timeout=20)
        print('---- ゲームの終了コード: %d' % game.returncode)
        print('OK')
    finally:
        if game.poll() is None:
            game.kill()


if __name__ == '__main__':
    main()
