// Marionette VM デバッガの VS Code 拡張機能（docs/vm-debugger-d3.md）
//
// やることは2つだけ。DAP（デバッガとのやり取り）は全て Marionette.exe の中の VM が行う。
//   launch: Marionette.exe を「--vmdap=ポート」付きで起動し、待ち受けが始まったらそのポートにつなぐ
//   attach: すでに「--vmdap」で起動している Marionette.exe のポートにつなぐ
'use strict';

const vscode = require('vscode');
const childProcess = require('child_process');
const net = require('net');
const path = require('path');

// port に TCP でつながるようになるまで待つ（ゲームの起動と .mvm の読み込み・動作確認の時間）
function waitForPort(port, timeoutMs) {
    const deadline = Date.now() + timeoutMs;
    return new Promise((resolve, reject) => {
        const tryOnce = () => {
            const socket = net.connect(port, '127.0.0.1');
            socket.once('connect', () => { socket.destroy(); resolve(); });
            socket.once('error', () => {
                socket.destroy();
                if (Date.now() > deadline) reject(new Error(`localhost:${port} につながりません`));
                else setTimeout(tryOnce, 200);
            });
        };
        tryOnce();
    });
}

// 注意: 上の確認でつないで切ると、VM 側は「つながった → 切れた」と受け取る。
// VM はつながり直しを待つ作りなので、そのあと VS Code が本番の接続をすれば問題ない。

class Factory {
    constructor(output) { this.output = output; this.games = new Map(); }

    async createDebugAdapterDescriptor(session) {
        const config = session.configuration;
        const port = config.port || 4711;
        if (config.request === 'launch') {
            const program = config.program;
            const args = (config.args || []).concat([`--vmdap=${port}`]);
            this.output.appendLine(`起動: ${program} ${args.join(' ')}`);
            const game = childProcess.spawn(program, args, { cwd: path.dirname(program) });
            game.stdout.on('data', (d) => this.output.append(d.toString('utf8')));
            game.stderr.on('data', (d) => this.output.append(d.toString('utf8')));
            game.on('exit', (code) => this.output.appendLine(`Marionette.exe が終わりました（終了コード ${code}）`));
            this.games.set(session.id, game);
            await waitForPort(port, 30000);
        }
        return new vscode.DebugAdapterServer(port, '127.0.0.1');
    }

    // デバッグを終えた時、起動したゲームがまだ動いていれば終わらせる（普通は停止ボタンで VM が自分で終わる）
    onSessionEnded(session) {
        const game = this.games.get(session.id);
        if (game && game.exitCode === null) setTimeout(() => { if (game.exitCode === null) game.kill(); }, 3000);
        this.games.delete(session.id);
    }
}

function activate(context) {
    const output = vscode.window.createOutputChannel('Marionette VM');
    const factory = new Factory(output);
    context.subscriptions.push(
        output,
        vscode.debug.registerDebugAdapterDescriptorFactory('marionette-vm', factory),
        vscode.debug.onDidTerminateDebugSession((s) => factory.onSessionEnded(s)));
}

function deactivate() {}

module.exports = { activate, deactivate };
