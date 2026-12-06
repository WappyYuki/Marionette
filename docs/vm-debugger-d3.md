# VM デバッガ D3: DAP サーバーと VS Code

2026-12-06 · 計画書: [vm-debugger-plan.md](vm-debugger-plan.md) · 前の段階: [vm-debugger-d1.md](vm-debugger-d1.md) · Visual Studio: [vm-debugger-vs.md](vm-debugger-vs.md)

VM の中に DAP（Debug Adapter Protocol）のサーバーを作り、VS Code の Player.cs の行に置いたブレークポイントで、VM が動かしている C# を止められるようにした。止まったら、呼び出し履歴・変数（ローカル・this のフィールド・VM のレジスタ）・次へ・続ける・一時停止が VS Code の画面で使える。Debug ビルドだけの機能。

## (a) 全体の形

```
VS Code（Player.cs にブレークポイント）
   │ ① 拡張機能（Tools/vscode-marionette-vm）が Marionette.exe を --vmdap=4711 で起動
   │ ② localhost:4711 に TCP でつなぐ（VS Code の DebugAdapterServer）
   ▼
Marionette.exe（Debug）
  ├ 受信スレッド（dapserver.cpp）… メッセージを読んでキューに積むだけ
  └ メインスレッド
      ・起動時: デバッガがつながり、ブレークポイントを送り終える（configurationDone）まで待つ
      ・動いている間: 毎フレームの終わりにキューを処理（DebugPollFrame）
      ・止まっている間: キューを処理しながら待つ（debugger.cpp の pause）
```

- DAP のメッセージは `Content-Length: <バイト数>\r\n\r\n<JSON>`。JSON の読み書きは小さな自作の `minijson.h`（外部のライブラリは入れていない）
- 止める判定・ステップ・値の読み方は D1（コンソール版）と同じ `debugger.cpp` の仕組みをそのまま使う。DAP がつながっている時は、止まった時にコンソールではなく DAP で答える
- VS Code の拡張機能は「ゲームを起動して、ポートにつなぐ」だけ。DAP は全て Marionette.exe の中の VM が話す

| DAP の要求 | VM の答え |
| --- | --- |
| `initialize` | できること（configurationDone・ホバーで値を見る）を返し、`initialized` イベントを送る |
| `launch` / `attach` | 何もしない（ゲームはもう動いている） |
| `setBreakpoints` | そのファイルのブレークポイントを置き直す。コードの無い行は次の行にずらし、実際の行を返す |
| `configurationDone` | 起動時の待ちを終えて、ゲームを始める |
| `threads` | スレッドは1つ（VM はメインスレッドだけで動く） |
| `stackTrace` | 呼び出しの階層（メソッド名・ソースのフルパス・行） |
| `scopes` / `variables` | 「ローカル」「this のフィールド」「レジスタ（VM）」の3つ |
| `evaluate` | 変数名・フィールド名だけ（マウスを乗せた時の値）。式の計算はしない |
| `continue` / `next` / `stepIn` / `stepOut` | D1 の c / n / s / o と同じ |
| `pause` | 次に VM が実行する行で止まる |
| `disconnect` | ブレークポイントを外して続ける。停止ボタン（terminateDebuggee）ならゲームも終える |

イベント: `initialized`・`stopped`（reason は breakpoint / step / pause）・`exited`・`terminated`。

## (b) VS Code で使う

**1. 拡張機能を入れる**（どちらか）

フォルダーを VS Code の拡張機能の場所につなぐ（ジャンクション。VS Code を再起動すると読み込まれる）:

```powershell
New-Item -ItemType Junction -Path "$env:USERPROFILE\.vscode\extensions\marionette-vm" -Target "D:\work\Marionette\Tools\vscode-marionette-vm"
```

入れずに試すだけなら、拡張機能の開発用ウィンドウで開く:

```powershell
code --extensionDevelopmentPath="D:\work\Marionette\Tools\vscode-marionette-vm" "D:\work\Marionette"
```

**2. launch.json を作る**: `Tools/vscode-marionette-vm/launch.example.json` の中身を `D:\work\Marionette\.vscode\launch.json` に入れる（ゲーム・四則演算のサンプル・起動済みにつなぐ、の3つ）。

**3. .mvm を作り直す**（形式は版 4）:

```powershell
dotnet build GameContent -c Debug
```

```powershell
dotnet run --project Tools/ILConverter -- GameContent/bin/Debug/net10.0/GameContent.dll bin/x64/Debug --mvm GameContent.Calculator GameContent.Player
```

**4. 止める**: VS Code で `GameContent/Player.cs` を開き、53 行目（`y = 0.0f;`）の左をクリックして赤い丸を置く → 「実行とデバッグ」で「Marionette（VM で C# をデバッグ）」を選んで開始（F5）。ゲームのウィンドウが開いて最初のフレームで 53 行目に止まる。

- 左の「変数」に「ローカル」「this のフィールド」「レジスタ（VM）」が出る
- 上のツールバーの「ステップ オーバー」（F10）で次の行、「続行」（F5）で次に止まる所まで、「停止」でゲームも終わる
- 動いている間に「一時停止」（F6）を押すと、次に VM が実行する行で止まる
- 「出力」の「Marionette VM」に、ゲームのコンソール出力が出る

## (c) 確かめたこと

**DAP の自動テスト**（`Tools/VmDap/dap_smoke_test.py`）: VS Code が開始する時と同じ順番でメッセージを送り、答えを確かめる。

```powershell
python Tools/VmDap/dap_smoke_test.py
```

```powershell
python Tools/VmDap/dap_smoke_test.py --vmcalc
```

ゲーム（Player.cs:53 と、空行の 92 行目）での結果（抜粋）:

```
---- setBreakpoints   … 53 行目は 53、空行の 92 行目は 93 行目（Move）に置かれる（verified: true）
---- stopped          … reason: breakpoint、hitBreakpointIds: [1]
---- stackTrace       … GameContent.Player::UpdateLift  line 53  D:\work\Marionette\GameContent\Player.cs
---- variables: ローカル            … this、lift = 0
---- variables: this のフィールド   … x = 0、y = 0、z = 0、yaw = 0、dia = 1、liftState = 0、balloonCount = 0
---- variables: レジスタ（VM）      … r0 this、r1 lift、r2 l1、… r8 st0_f4 …
---- evaluate y       … 0
---- next の後: reason=step line=54
---- continue の後: reason=breakpoint line=93（ブレークポイント 2: 空行 92 からずれた Move の 93 行目）
---- disconnect（terminateDebuggee）
---- ゲームの終了コード: 0
OK
```

四則演算のサンプル（Calculator.cs:30）でも、止まる・`sum = 10` などの値・`evaluate diff`・next で 31 行目・continue でサンプルが最後まで動いて `terminated`、を確かめた。

**拡張機能の起動の流れ**: VS Code を使わずに `extension.js` を動かし（vscode のモジュールを偽物に差し替える）、Marionette.exe が `--vmdap` で起動され、ポートの準備を待ってからつなぎ、`initialize` → `initialized` → `configurationDone` → `terminated` まで届くことを確かめた。

**まだ確かめていないこと**: VS Code の画面を実際に操作しての確認（赤い丸を置いて F5、止まった行の強調、変数の欄の表示）。メッセージの順番と中身は上の自動テストで VS Code と同じものを確かめているが、画面での確認は手で行う必要がある。

## (d) 今の制限

- **ブレークポイントは起動時に置くのが確実**: 動いている間に足したブレークポイントは、次のフレームの区切りで反映される（ゲームは毎フレーム VM を呼ぶので、実際にはすぐ効く）
- **中へ・外へは次へと同じ**: CALL がまだ無いため（計画書 D4）
- **値の書き換え・式の評価はできない**
- **つなげるのは1つだけ**: 同時に2つのデバッガはつなげない。切れたら次の接続を待つ
- **ポート**: 既定は 4711。使われている時は `--vmdap=4712` と launch.json の `port` を合わせて変える
- **起動時の待ち**: `--vmdap` で起動すると、デバッガがつながるまでゲームは始まらない（最初のフレームのブレークポイントを逃さないため）
