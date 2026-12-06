# VM デバッガ: Visual Studio の Debug Adapter Host から使う（試作・未確認）

2026-12-06 · 前提: [vm-debugger-d3.md](vm-debugger-d3.md)（DAP サーバー）

Visual Studio（本体）には、VS Code と同じ DAP を話すデバッガを読み込む「Debug Adapter Host」という仕組みがある（Visual Studio 2017 15.6 から入っている。説明は [microsoft/VSDebugAdapterHost の wiki](https://github.com/microsoft/VSDebugAdapterHost/wiki)）。D3 で作った DAP サーバーにそのままつなぎ、Visual Studio の Player.cs のブレークポイントで止められるかを試す。

**初めて試す時は、1 つずつ書いた手順書 [vm-debugger-vs-guide.md](vm-debugger-vs-guide.md) を見る。**

**状態: 設定ファイルと手順は用意したが、Visual Studio の画面での確認はまだ**。Visual Studio のコマンド ウィンドウへの入力が必要で、こちらからは操作できなかったため。下の手順で試して、結果を教えてほしい。

## (a) 仕組み

```
Visual Studio（Player.cs にブレークポイント）
   │ Debug Adapter Host（"$debugServer": 4711 → TCP でつなぐ）
   ▼
Marionette.exe --vmdap（D3 と同じ DAP サーバー）
```

Debug Adapter Host は、普通は stdin/stdout で話すデバッガ（.exe）を起動するが、`"$debugServer": ポート番号` を書くと、もう動いている DAP サーバーに TCP でつなぐ。D3 の VM はまさにその形なので、つなぐための別のプログラムは要らない。

設定ファイル `Tools/VmDap/vs-debugadapterhost.json`:

```json
{
  "type": "marionette-vm",
  "request": "attach",
  "$debugServer": "127.0.0.1:4711",
  "$languageMappings": {
    "C#": {
      "languageId": "3F5162F8-07C6-11D3-9053-00C04FA302A1",
      "extensions": [ "*" ]
    }
  }
}
```

- `$debugServer` は `"ホスト:ポート"` の文字列。数だけ（`4711`）だと Visual Studio は `localhost` につなぎに行き、先に IPv6（`::1`）を試してから IPv4 に戻るので、つながるまで約 2 秒かかる（VM は `127.0.0.1` で待っている）。`127.0.0.1` を書くとすぐつながる
- `$languageMappings` は「どのファイルのブレークポイントをこのデバッガに渡すか」の指定。`"*"` は「ほかに当てはまらない全てのファイル」
- **ここが一番の不確定要素**: Visual Studio の .cs ファイルは普段 Visual Studio 自身の C# デバッガ（.NET 用）が受け持っている。.cs のブレークポイントが自作のデバッガにちゃんと渡るかは、試してみないと分からない（wiki にもはっきり書かれていない）

## (b) 試す手順

1. `.mvm` を作り直し、Marionette を Debug でビルドする（[vm-debugger-d3.md](vm-debugger-d3.md) の (b) 3.）
2. PowerShell で、デバッガを待つ形でゲームを起動する（「接続を待っています」と出て止まる）:

   ```powershell
   .\bin\x64\Debug\Marionette.exe --vmdap
   ```

3. Visual Studio で `GameContent\Player.cs` を開き、53 行目（`y = 0.0f;`）に F9 でブレークポイントを置く
4. 「表示」→「その他のウィンドウ」→「コマンド ウィンドウ」を開き、まずログを出す設定をする（つながらない時の原因が「出力」ウィンドウの「Debug Adapter Host Log」に出る）:

   ```
   DebugAdapterHost.Logging /On /OutputWindow
   ```

5. 続けて、コマンド ウィンドウで開始する:

   ```
   DebugAdapterHost.Launch /LaunchJson:"D:\work\Marionette\Tools\VmDap\vs-debugadapterhost.json"
   ```

6. うまくいけば、ゲームのウィンドウが開き、Visual Studio の 53 行目で止まって、呼び出し履歴・ローカル（「ローカル」「this のフィールド」「レジスタ（VM）」）・ステップ オーバー（F10）・続行（F5）が使える

**結果の見方**:

- ゲームのコンソールに `vmdbg: DAP ブレークポイント Player.cs:53 → 53 行目に置きました` と出れば、ブレークポイントは自作のデバッガに渡っている
- 「デバッガがつながりました」は出るのに上の行が出ない時は、.cs のブレークポイントが渡っていない（Visual Studio の C# デバッガが受け持ったまま）。この時は「出力」の「Debug Adapter Host Log」に、送られたメッセージの一覧が出る

## (c) つながらない時の調べ方

ゲームのコンソールに、待っている間の様子が出る（10 秒ごとに「まだ待っています」、つながると「デバッガ（DAP）がつながりました」、届いた要求ごとに「← initialize」など）。

| ゲームのコンソール | 原因 | 直し方 |
| --- | --- | --- |
| 「まだ誰もつながっていません」のまま | Visual Studio から接続していない（コマンドが失敗している） | Visual Studio の表示を確認（下の表） |
| 「つながりました」の後に「← initialize」が出ない・すぐ「切れました」 | 接続はしたがやり取りが始まらない | 「出力」→「Debug Adapter Host Log」を見る |
| 「← configurationDone」の後「DAP ブレークポイント」が出ない | .cs のブレークポイントがこちらに渡っていない | (d) の 1. を試す |

Visual Studio 側で出るエラー（コマンド ウィンドウ・メッセージ）:

| 表示 | 原因 | 直し方 |
| --- | --- | --- |
| デバッガーはデザイン モードからのみ起動できます。 | Visual Studio がデバッグ中（F5 で Marionette を起動しているなど） | デバッグを止めてから実行する。ゲームは Ctrl+F5（デバッグなしで開始）か PowerShell で起動する |
| ソリューションが読み込まれていない場合、'/LaunchJson' オプションには完全修飾パスを指定する必要があります。 | 相対パスで書いた | `D:\...` からのフルパスを `"` で囲んで書く |
| デバッグ アダプターを起動できませんでした。… | つながらない・JSON の誤り | 「出力」ウィンドウの「Debug Adapter Host Log」（`DebugAdapterHost.Logging /On /OutputWindow` を先に実行）に `Connecting to debug server '127.0.0.1:4711'` などの経過が出る |
| 何も起きない | コマンドの打ち間違い | `DebugAdapterHost.Launch /LaunchJson:"D:\work\Marionette\Tools\VmDap\vs-debugadapterhost.json"` をそのまま貼る |

- ゲームを動かしたまま（待っている間も）Marionette をビルドし直すと、`mimalloc.dll を開くことができません` になる。ビルドの前にゲームを終える（Ctrl+C か `Stop-Process -Name Marionette`）

## (d) うまくいかなかった時の代わりの案

1. **`$languageMappings` を変えてみる**: `"extensions": [ "cs" ]` にする、`languageId` を C# の言語サービスの GUID（`694DD9B6-B865-4C5B-AD85-86356E9C88DC`）にする、など
2. **Visual Studio 用の小さな拡張機能（VSIX）にする**: wiki の「Packaging a VS Code Debug Adapter For Use in VS」の方法で、デバッガを「エンジン」として登録する。言語の対応を pkgdef に書ける
3. **C++ デバッガで止める（すぐ作れる）**: `--vmbreak` の行に来たら VM が `__debugbreak()` を呼び、Visual Studio の C++ デバッガで止まる。止まった所で、natvis（Visual Studio の表示設定ファイル）を使い、VM のフレーム・C# の行・変数を読みやすく見せる。ブレークポイントを .cs の画面で置くことはできないが、C++ と同じ Visual Studio の画面で調べられる
4. **Concord 拡張**（計画書の案 3）: Visual Studio の C++ デバッガの中で、VM のフレームを C# の行として呼び出し履歴に出す。作る量は一番大きいが、C++ と C# を1つの画面で行き来できる
5. **VS Code を使う**: D3 の拡張機能で、ブレークポイント・変数・ステップが使える（[vm-debugger-d3.md](vm-debugger-d3.md)）
