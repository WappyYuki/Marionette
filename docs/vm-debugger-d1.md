# VM デバッガ D1: コンソール版

2026-12-06 · 計画書: [vm-debugger-plan.md](vm-debugger-plan.md) · 前提: [vm-trace.md](vm-trace.md)

C# の行にブレークポイントを置き、VM がその行に来たら止まって、コンソールで「次の行へ進む」「変数を見る」ができるようにした。計画書の D1（DAP なしのコンソール版）。Debug ビルドだけの機能。

## (a) 使い方

`.mvm` を作り直す（形式が版 4 になった。古い `.mvm` は「形式の版が違います」で読めない）。

```powershell
dotnet build GameContent -c Debug
```

```powershell
dotnet run --project Tools/ILConverter -- GameContent/bin/Debug/net10.0/GameContent.dll bin/x64/Debug --mvm GameContent.Calculator GameContent.Player
```

ゲームを起動して、`Player.cs` の 53 行目（地面にいる時の `y = 0.0f;`）で止める:

```powershell
.\bin\x64\Debug\Marionette.exe --vmbreak=Player.cs:53
```

四則演算のサンプルで止める:

```powershell
.\bin\x64\Debug\Marionette.exe --vmcalc 7 3 --vmbreak=Calculator.cs:30
```

- `--vmbreak=ファイル:行` は何個でも付けられる。ファイルは名前だけ（`Player.cs`）でよい。フォルダーも書くと（`GameContent/Player.cs`）フルパスの後ろの部分で比べる
- その行にコードが無い（空行・コメント・`{`）時は、同じファイルでコードのある次の行に置き、そう表示する
- 止まったら、ゲームを起動した PowerShell（コンソール）にコマンドを打つ。ゲームのウィンドウは止まったまま（描画も止まる）だが「応答なし」にはならない
- `--vmtrace` と一緒にも使える

## (b) コマンド

| コマンド | 動き |
| --- | --- |
| `c` | 続ける（次のブレークポイントまで） |
| `n` | 次の行へ。Enter だけ打つと前のコマンドをくり返す |
| `s` / `o` | 中へ / 外へ。C# から C# を呼ぶ命令（CALL）がまだ無いので、今は `n` と同じ |
| `bt` | 呼び出し履歴（C# の部分） |
| `p` | 引数・ローカル変数と、this のフィールドを全部 |
| `p 名前` | 1 つだけ（`p lift`、`p y`、`p this.y`） |
| `r` | 全てのレジスタ（コンパイラが足した変数 `l1` や評価スタック用 `st0_i4` も） |
| `b ファイル:行` | ブレークポイントを足す |
| `q` | ブレークポイントを全部外して、最後まで続ける |
| `h` | コマンドの一覧 |

## (c) 実際の動き

ゲームを `--vmbreak=Player.cs:53` で起動し、`p` → `n` → `p y` → `b Player.cs:92` → `c` → `p` → `bt` → `q` と打った時の出力:

```
vmdbg: ブレークポイント 1: Player.cs:53（GameContent.Player::UpdateLift の位置 0022）
vmdbg: 止まったら h でコマンドの一覧を出せます
...
Player: ロジックは C#（GameContent/Player.cs）を VM で動かします

⏸ ブレークポイント 1 で止まりました: Player.cs:53  Player::UpdateLift（位置 0022 MOV）
     53 |                     y = 0.0f;
(vmdbg) p
    this             = 0000020000111E70    （参照、r0）
    lift             = 0    （float、r1）
    this.x           = 0    （float、+0）
    this.y           = 0    （float、+4）
    ...
    this.liftState   = 0    （int、+20）
    this.balloonCount = 0    （int、+24）
(vmdbg) n

⏸ ステップ（次へ） で止まりました: Player.cs:54  Player::UpdateLift（位置 002D BR）
     54 |                     break;
(vmdbg) p y
    this.y           = 0    （float、+4）
(vmdbg) b Player.cs:92
vmdbg: ブレークポイント 2: Player.cs:93（GameContent.Player::Move の位置 0015）  ※ 92 行目にはコードが無いので 93 行目に置きました
(vmdbg) c

⏸ ブレークポイント 2 で止まりました: Player.cs:93  Player::Move（位置 0015 MOV）
     93 |             float dx = -move * MathF.Sin(yaw / 180.0f * 3.14f); // X軸方向の移動量
(vmdbg) p
    this             = 0000020000111E70    （参照、r0）
    move             = 0    （float、r1）
    rot              = 0    （float、r2）
    dx               = 0    （float、r3）
    dz               = 0    （float、r4）
    this.x           = 0    （float、+0）
    ...
(vmdbg) bt
    #0  GameContent.Player::Move  Player.cs:93  （位置 0015）
    （ここから先は C++ の呼び出し元。Visual Studio の C++ の呼び出し履歴で見られます）
(vmdbg) q
vmdbg: ブレークポイントを全部外しました。最後まで続けます
```

`--vmcalc 7 3 --vmbreak=Calculator.cs:30` で `n` を 2 回打つと、30 → 31 → 32 行目と進み、`p` の `diff`・`product` が `0` から `4`・`40` に変わっていく。

**止まった行の命令**は「その行の最初の命令を、まだ実行していない所」。例えば 53 行目で止まった時、`y = 0.0f` はまだ実行されていない。

## (d) 仕組み

1. **ブレークポイントを置く**（`debugger.cpp` の `addBreakpoint`）: `.mvm` の行番号表を全部見て、指定した行以上でいちばん小さい「コードのある行」を探し、その行の最初の命令位置をメソッドごとに覚える
2. **止める判定**（`debug::OnInstruction`）: 実行ループの「詳しく見る版」`run<true>` が命令ごとに呼ぶ。行の始まりの命令でだけ、次のどれかに当たれば止まる
   - ブレークポイントの命令位置
   - `n` の後: 呼び出しの深さが `n` を打った時以下
   - `s` の後: いつでも
   - `o` の後: 呼び出しの深さが浅くなった（今は深さがいつも 1 なので `n` と同じ）
3. **普段の実行**: ブレークポイントもステップも無い時は `debug::IsActive()` が false で、今までどおり速い `run<false>` を使う。ブレークポイントを置いている間は、全てのメソッドが `run<true>` で動く
4. **値を見る**: レジスタ表（名前・種類・役割）と型表（フィールドの位置）から読む。止まっている時のレジスタは、呼び出しの階層（`CallFrame`）に覚えてある
5. **止まっている間**: コンソールの時は、キー入力を待ちながら Windows のメッセージを処理する（ウィンドウを閉じたら、デバッガを外して続け、そのまま終わる）。パイプやファイルからコマンドを流した時は、1 行ずつそのまま読む（入力が終わったら `q` と同じ）

**.mvm 版 4 で足したもの**（`BytecodeWriter.cs` の冒頭の図）

- 行番号表のファイル名を、ソースのフルパスにした（止まった行のソースを読むため。表示はファイル名だけ）
- レジスタ表に「役割」（引数・名前のあるローカル変数・コンパイラが足したローカル変数・評価スタック用）を足した
- ローカル変数の名前を PDB から読む（`DebugInfo.LocalNames`）。`--vmtrace` も `r3(sum)` のように名前で出るようになった

## (e) 今の制限

- **コンソールだけ**: VS Code の画面のブレークポイントとはまだつながらない（D3 の DAP で対応）
- **中へ・外へは n と同じ**: CALL が無いので区別できない（D4）
- **ローカル変数の有効範囲**: 同じ番号が別の範囲で別の名前に使われる時は、最初の名前を使う（D2）
- **値の書き換え・式の評価はできない**
- **ブレークポイントがある間は、全メソッドが少し遅い**「詳しく見る版」で動く
- **コンソールでの1文字ずつの入力**（ウィンドウを応答させたまま待つ部分）は、手で打って確かめる必要がある。自動の確認はパイプでコマンドを流す方でだけ行った
