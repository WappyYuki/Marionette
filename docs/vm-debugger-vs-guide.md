# Visual Studio で Player.cs のブレークポイントで止めるまで（手順書）

2026-12-06 · 仕組みと調べ方: [vm-debugger-vs.md](vm-debugger-vs.md) · DAP サーバー: [vm-debugger-d3.md](vm-debugger-d3.md)

Visual Studio の Debug Adapter Host から、VM で動いている C#（GameContent/Player.cs）に置いたブレークポイントで止めるまでを、1 つずつ書いた手順書。

- **準備**（手順 1〜4）は、最初の 1 回と、C# を変えた時に行う
- **止めてみる**（手順 5〜10）は、毎回行う

> 注意: この方法（Visual Studio の Debug Adapter Host から .cs のブレークポイントを渡す）は試作で、Visual Studio の画面での動作はまだ確かめきれていない。うまくいかなかった時は、最後の「教えてほしいもの」を見て原因を調べる。VS Code の方法は [vm-debugger-d3.md](vm-debugger-d3.md) の (b)。

## 準備（最初の 1 回、または C# を変えた時）

### 手順 1: 動いているゲームを終える

- ゲームのコンソール（黒い窓）をクリックして Ctrl+C を押す
- ゲームが動いたまま（デバッガを待っている間も）だと、ビルドが「`mimalloc.dll を開くことができません`」で失敗する

窓が見つからない時は、PowerShell で:

```powershell
Stop-Process -Name Marionette
```

### 手順 2: .mvm（C# を VM 用に変換したファイル）を作り直す

PowerShell を開き、1 行ずつ実行する。

```powershell
cd D:\work\Marionette
```

```powershell
dotnet build GameContent -c Debug
```

```powershell
dotnet run --project Tools/ILConverter -- GameContent/bin/Debug/net10.0/GameContent.dll bin/x64/Debug --mvm GameContent.Calculator GameContent.Player
```

最後に「2 個の型・29 個のメソッドを … 書き出しました」と出れば OK。

### 手順 3: Visual Studio でビルドする

1. 上のツールバーで、構成が「**Debug**」、プラットフォームが「**x64**」になっていることを確認する
2. メニューの「ビルド」→「ソリューションのビルド」（Ctrl+Shift+B）
3. 下の「出力」に「エラー 0」と出れば OK

### 手順 4: コマンド引数に --vmdap を入れる（最初の 1 回だけ）

1. ソリューション エクスプローラーで **Marionette** を右クリック →「プロパティ」
2. 上の「構成」が「Debug」、「プラットフォーム」が「x64」になっていることを確認する
3. 左の「構成プロパティ」→「デバッグ」→ 右の「コマンド引数」に `--vmdap` と入れる → OK
4. ソリューション エクスプローラーで Marionette が**太字**（スタートアップ プロジェクト）になっていることを確認する。なっていなければ、Marionette を右クリック →「スタートアップ プロジェクトに設定」

> 普段のプレイに戻す時は、コマンド引数を空に戻す。`--vmdap` のままだと、デバッガがつながるまでゲームが始まらない。

## 止めてみる（毎回）

### 手順 5: ブレークポイントを置く

1. ソリューション エクスプローラーで GameContent → **Player.cs** を開く
2. **53 行目**（`y = 0.0f;`）をクリックして **F9** を押す（行の左端の灰色の所をクリックしても同じ）。赤い丸が付く
3. 丸が白抜きになったり「このブレークポイントには現在ヒットしません」と出たりしても、この時点では気にしなくてよい

53 行目は「地面にいる時」の処理なので、ゲームを始めた最初のフレームで通る。

### 手順 6: ゲームを「デバッグなしで」起動する

1. メニュー「デバッグ」→「**デバッグなしで開始**」（**Ctrl+F5**）。※ F5 ではなく Ctrl+F5
2. 黒いコンソールに次のように出て、待った状態になる（ゲームのウィンドウはまだ開かない）

   ```
   vmdbg: デバッガ（DAP）の接続を待っています（127.0.0.1:4711）。ゲームはデバッガがつながるまで始まりません
   ```

3. Visual Studio の上のツールバーに**赤い四角（停止ボタン）が出ていない**ことを確認する。出ている（＝ Visual Studio がデバッグ中）と、手順 9 が「デバッガーはデザイン モードからのみ起動できます。」で失敗する

### 手順 7: コマンド ウィンドウを開く

メニュー「表示」→「その他のウィンドウ」→「**コマンド ウィンドウ**」（Ctrl+Alt+A）。下の方に「コマンド ウィンドウ」という窓が開き、`>` の後ろに文字を打てる。

### 手順 8: ログを出す設定をする

コマンド ウィンドウに次を貼り付けて Enter。

```
DebugAdapterHost.Logging /On /OutputWindow
```

（うまくいかなかった時の原因が、「出力」ウィンドウの「Debug Adapter Host Log」に出るようになる）

### 手順 9: デバッガをつなぐ

続けて、次を貼り付けて Enter。

```
DebugAdapterHost.Launch /LaunchJson:"D:\work\Marionette\Tools\VmDap\vs-debugadapterhost.json"
```

### 手順 10: 結果を見る

うまくいった時は、黒いコンソールに次のように出て、ゲームのウィンドウが開く。

```
vmdbg: デバッガ（DAP）がつながりました
vmdbg: ← initialize
vmdbg: ← attach
vmdbg: ← setBreakpoints
vmdbg: DAP ブレークポイント Player.cs:53 → 53 行目に置きました
vmdbg: ← configurationDone
vmdbg: デバッガの準備ができました。ゲームを始めます
```

- 「**DAP ブレークポイント Player.cs:53 → 53 行目に置きました**」が出ていれば、Visual Studio のブレークポイントが VM に届いている
- すぐに Visual Studio の Player.cs の 53 行目で止まる（黄色い矢印）
- 止まったら:
  - 「デバッグ」→「ウィンドウ」→「**ローカル**」で値を見る（「ローカル」「this のフィールド」「レジスタ（VM）」）
  - **F10** で次の行、**F5** で続行
  - **赤い四角（停止）** でデバッグを終える（ゲームも終わる）

## うまくいかなかった時に教えてほしいもの

1. 手順 9 の後、コマンド ウィンドウや画面に出たメッセージ
2. 「表示」→「出力」を開き、上の「出力元」で「**Debug Adapter Host Log**」を選んだ時の中身
3. 黒いコンソールの最後の数行

コンソールの表示から分かること:

| コンソールの最後 | 意味 |
| --- | --- |
| 「まだ待っています（まだ誰もつながっていません）」 | Visual Studio がつなぎに来ていない。手順 9 のメッセージを見る |
| 「つながりました」の後に何も来ない・すぐ「切れました」 | つながったが、やり取りが始まらない。Debug Adapter Host Log を見る |
| 「← configurationDone」まで出たが「DAP ブレークポイント」が出ない | .cs のブレークポイントが VM に渡っていない（Visual Studio の C# デバッガが受け持ったまま）。[vm-debugger-vs.md](vm-debugger-vs.md) の (d) の案を試す |

Visual Studio の表示ごとの直し方は [vm-debugger-vs.md](vm-debugger-vs.md) の (c)。
