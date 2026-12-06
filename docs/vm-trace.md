# VM の実行トレースと C# の行番号

2026-12-06 · 前の段階: [vm-step2.md](vm-step2.md) · 設計の元: [vm-implementation-plan.md](vm-implementation-plan.md)

VM は自作なので、Visual Studio の C# のブレークポイントでは止められない（.NET のデバッガは本物の .NET ランタイムにしかつながらない）。その代わりに、**ゲームを動かしたまま「VM がいま Player.cs の何行目を実行しているか」と「その時のレジスタの値」を1命令ずつ出せる**ようにした。止める機能（ブレーク）はまだない。Debug ビルドだけの機能。

## (a) 使い方

`.mvm` を作り直してから（C# の行番号は `.mvm` に入るので、古い `.mvm` には無い）、Debug の Marionette.exe に引数を付けて起動する。

```powershell
dotnet build GameContent -c Debug
```

```powershell
dotnet run --project Tools/ILConverter -- GameContent/bin/Debug/net10.0/GameContent.dll bin/x64/Debug --mvm GameContent.Calculator GameContent.Player
```

| 引数 | 意味 |
| --- | --- |
| `--vmtrace` | 全てのメソッドをトレースする |
| `--vmtrace=Player::UpdateLift` | 名前に「Player::UpdateLift」を含むメソッドだけ（部分一致。`--vmtrace=Player` なら Player の全メソッド） |
| `--vmtrace-frames=3` | ゲームの最初の 3 フレームだけ出して止める（付けないと終わるまで出し続ける） |

例:

```powershell
.\bin\x64\Debug\Marionette.exe --vmtrace=Player::UpdateLift --vmtrace-frames=3
```

```powershell
.\bin\x64\Debug\Marionette.exe --vmcalc 7 3 --vmtrace=CombineLocal
```

- ゲームでは、起動時の動作確認（`--vmtest` と同じもの）はトレースせず、ゲームが始まる所（`Player::Init`）からトレースする
- `--vmtest --vmtrace=...` とすると動作確認の方をトレースする
- `--vmcalc` の 2 つの数は `--vmtrace` より前に書く
- 出力は標準出力。量が多いのでファイルに書き出して読むとよい（`> trace.txt`）。トレースは 1 フレームごとにファイルへ書き出し終える

## (b) 出力の読み方

`--vmtrace=Player::UpdateLift --vmtrace-frames=3` の実際の出力（1 フレーム目、地面にいる時）:

```
---- VM トレース開始（対象: Player::UpdateLift、3 フレーム）
...
Player: ロジックは C#（GameContent/Player.cs）を VM で動かします
▶ Player::UpdateLift( r0(this) = 0000020000111D50 )
  Player::UpdateLift  Player.cs:49    0000 LDC_R4          r8, 0f                    → r8(st0_f4) = 0
  Player::UpdateLift  Player.cs:49    0004 MOV             r1, r8                    → r1(l0) = 0
  Player::UpdateLift  Player.cs:50    0007 MOV             r9, r0                    → r9(st0_o) = 0000020000111D50
  Player::UpdateLift  Player.cs:50    000A LDFLD_I4        r10, r9, +20              → r10(st0_i4) = 0
  Player::UpdateLift  Player.cs:50    000E MOV             r3, r10                   → r3(l2) = 0
  Player::UpdateLift  -               0011 MOV             r10, r3                   → r10(st0_i4) = 0
  Player::UpdateLift  -               0014 MOV             r2, r10                   → r2(l1) = 0
  Player::UpdateLift  -               0017 MOV             r10, r2                   → r10(st0_i4) = 0
  Player::UpdateLift  -               001A SWITCH          r10, (3 個の分岐先)  → @0022 へ
  Player::UpdateLift  Player.cs:53    0022 MOV             r9, r0                    → r9(st0_o) = 0000020000111D50
  Player::UpdateLift  Player.cs:53    0025 LDC_R4          r11, 0f                   → r11(st1_f4) = 0
  Player::UpdateLift  Player.cs:53    0029 STFLD_R4        r11, r9, +4               → [r9+4] = 0
  Player::UpdateLift  Player.cs:54    002D BR              @0078                     → @0078 へ
  Player::UpdateLift  Player.cs:66    0078 MOV             r9, r0                    → r9(st0_o) = 0000020000111D50
  Player::UpdateLift  Player.cs:66    007B LDFLD_I4        r10, r9, +24              → r10(st0_i4) = 0
  Player::UpdateLift  Player.cs:66    007F LDC_I4          r14, 5                    → r14(st1_i4) = 5
  Player::UpdateLift  Player.cs:66    0083 CEQ_I4          r10, r10, r14             → r10(st0_i4) = 0
  Player::UpdateLift  Player.cs:66    0087 BRFALSE         r10, @009B                → @009B へ
  ...
  Player::UpdateLift  Player.cs:71    00BE CLT_UN_R4       r10, r8, r11              → r10(st0_i4) = 1
  ...
  Player::UpdateLift  Player.cs:79    0103 MOV             r8, r1                    → r8(st0_f4) = 0
  Player::UpdateLift  Player.cs:80    010E RET             r8
◀ Player::UpdateLift → 0
---- フレーム 1 終わり
...
---- フレーム 3 終わり
---- VM トレース終了（3 フレーム）
```

| 部分 | 意味 |
| --- | --- |
| `▶ Player::UpdateLift( … )` | メソッドに入った。引数のレジスタの値（r0 は this） |
| `Player.cs:53` | この命令が C# のどの行の処理か。`-` はコンパイラが足した命令で、対応する行がない |
| `0022 MOV r9, r0` | 命令位置と命令（`GameContent.mvm.txt` の右側と同じ） |
| `→ r9(st0_o) = …` | 実行した後の書き込み先のレジスタの値。( ) の中はレジスタの名前（`l0` はローカル変数、`st0_i4` は評価スタックの深さ 0 の int） |
| `→ [r9+4] = 0` | フィールドへの書き込み（オブジェクト r9 の +4 バイト目 = y） |
| `→ @0078 へ` | 分岐した（次の命令がすぐ後ろでない） |
| `◀ Player::UpdateLift → 0` | 戻った。戻り値 |

ソースと突き合わせると、`Player.cs:49` は `float lift = 0.0f;`、`:50` は `switch (liftState)`、`:53` は `y = 0.0f;`（地面にいるので case OnGround に分岐）、`:66` は `if (balloonCount == 5 && y < 10)`、`:71` は `if (y >= 10)`、`:79` は `return lift;`、`:80` は最後の `}`（C# のコンパイラは ret をメソッドの閉じかっこの行にする）。

**実行時エラーの時**は、トレースしていなくても C# の行と呼び出しの階層を出す（`--vmcalc 10 0 --vmtrace=DivI`）:

```
▶ Calculator::DivI( r0(this) = 0000000000000000, r1(a) = 10, r2(b) = 0 )
  Calculator::DivI  Calculator.cs:12  0000 MOV             r3, r1                    → r3(st0_i4) = 10
  Calculator::DivI  Calculator.cs:12  0003 MOV             r4, r2                    → r4(st1_i4) = 0
  Calculator::DivI  Calculator.cs:12  0006 DIV_I4          r3, r3, r4                ✕ ここで止まりました
scriptvm: 実行時エラー: 0 で割りました（GameContent.Calculator::DivI の位置 0006、DIV_I4）
  C# の呼び出し階層（新しい順）:
    GameContent.Calculator::DivI  Calculator.cs:12  位置 0006 DIV_I4
```

今は C# から C# を呼ぶ命令（CALL）がないので、階層はいつも 1 段。CALL を足すと、呼び出し元が下に並ぶ。

## (c) 行番号の仕組み

```
Player.cs ─ Roslyn ─→ GameContent.dll（IL）
                      GameContent.pdb（IL の位置 → C# の行。シーケンスポイント）
                             │ ILConverter（DebugInfo.cs）
                             ▼
              IL の位置 → VM の命令位置（BytecodeCompiler が変換の時に覚えている）
                             ▼
              GameContent.mvm の行番号表「VM の命令位置 → ファイル名・行」
                             │ loader.cpp が読んで検査
                             ▼
              trace.cpp が命令ごとに FindLine で引いて表示する
```

1. C# のコンパイラ（Roslyn）は Debug ビルドで `GameContent.pdb`（Portable PDB）を出す。中には各メソッドの「シーケンスポイント」＝「IL のこの位置から、ソースのこの行の処理」という印が入っている。Visual Studio のステップ実行も同じ印を使っている
2. ILConverter の `DebugInfo.cs` が、dll の隣の `.pdb` を `System.Reflection.Metadata` で読む
3. `BytecodeCompiler` は IL 命令ごとに出した VM 命令の範囲を覚えているので、「VM の命令位置 → C# の行」が分かる。行が変わる所だけを `.mvm` の行番号表に書く（`.mvm` の形式は版 3。図は `BytecodeWriter.cs` の冒頭）
4. 一緒にレジスタ表（レジスタの名前と種類）も書く。トレースが `r9(st0_o)` のように名前を出し、int・float・参照を見分けて値を出すのに使う（将来は GC が参照のレジスタを見分けるのにも使える。計画書 4.1）
5. `GameContent.mvm.txt` にも、C# の行の見出しと各命令の行番号が出る:

```
  ── Player.cs:56  y += 0.05f;
  IL_0031  ldarg.0              | 002F  MOV             r9, r0                   Player.cs:56
  IL_0032  ldarg.0              | 0032  MOV             r12, r0                  Player.cs:56
  IL_0033  ldfld y              | 0035  LDFLD_R4        r11, r12, +4             Player.cs:56
  IL_0038  ldc.r4 0.05          | 0039  LDC_R4          r13, 0.05f               Player.cs:56
  IL_003D  add                  | 003D  ADD_R4          r11, r11, r13            Player.cs:56
  IL_003E  stfld y              | 0041  STFLD_R4        r11, r9, +4              Player.cs:56
```

**PDB が無い時**（Release ビルドの dll など、隣に .pdb が無い時）は、ILConverter が `警告: … GameContent.pdb がないので、C# の行番号なしで書き出します` と出して続ける。`.mvm` は作られ、VM も普通に動く。トレースの行番号の欄は全て `-` になる。

## (d) 普段の実行を遅くしない作り

`interpreter.cpp` の実行ループは `run<Trace>` という template で、`run<false>`（普段）と `run<true>`（トレース中）の 2 つの実体ができる。トレースの処理は `if constexpr ( Trace )` の中に書いてあるので、`run<false>` からはコンパイル時に消える。どちらを使うかは `Execute` に入る時に 1 回だけ決める。

普段の実行で増えたのは、メソッドに入る・出る時の 2 つだけ:

- トレースするかの確認（`ShouldTrace`。無効ならすぐ false）
- 呼び出しの階層に積む・降ろす（`PushFrame` / `PopFrame`。実行時エラーの時に C# の行を出すため）

## (e) 今の制限

- **止められない**: 「この行に来たら止まる」はまだない。トレースを読んで後から追う形
- **出力が多い**: 1 命令 1 行なので、全メソッドを 1 フレームトレースするだけで数百行になる。`--vmtrace=名前` と `--vmtrace-frames=N` で絞る
- **ローカル変数の名前**: PDB から読んで `r3(sum)` のように出す（.mvm 版 4、vm-debugger-d1.md）。コンパイラが足した名前の無い変数は `l1` のまま
- **値はレジスタ単位**: フィールドは書き込んだ時だけ `[r9+4] = 0` の形で出る。オブジェクト全体の中身は出さない
- **Debug ビルドだけ**: Release（今は C++ のロジック、将来は AOT）にはトレースの仕組みは入らない

## (f) 次の一歩

小さい順に並べた。

1. **ローカル変数の名前**: PDB の LocalScope / LocalVariable 表から `l0 = lift` のような対応を読み、レジスタ表の名前にする。トレースが `r1(lift) = 0` になる
2. **行で止める（簡単なブレークポイント）**: `--vmbreak=Player.cs:56` で、その行の最初の命令に来たら VM がレジスタとフィールドを全部出して、Visual Studio の C++ デバッガで止まる（`__debugbreak()`）。止まった所で `regs` を C++ のウォッチで見られる。行番号表がもうあるので、検索は `FindLine` の逆引きだけ
3. **コンソールでのステップ実行**: 止まった所で「次の行まで進める・続ける」をキー入力で選ぶ。ゲームのメインループが止まるので、ウィンドウは固まる
4. **Visual Studio / VS Code の画面で止める（DAP）**: デバッガとエディタの間の共通の約束事（Debug Adapter Protocol）を VM が話すようにすると、エディタの C# の行にブレークポイントを置いて止められる。作る量が大きい（計画書 M6 相当）
5. **本物の .NET を組み込む案**: 開発中だけ Marionette.exe の中で .NET ランタイムを起動し（nethost / hostfxr）、`GameContent.dll` を VM ではなく .NET で動かす。Visual Studio の「混合（.NET Core とネイティブ）」デバッグで、普通の C# と同じようにブレークポイントが使える。VM が同じ結果になることは `--vmtest` のビット比較で別に確かめる。IScriptBackend（計画書 6.3）の 3 つ目の実装になる
