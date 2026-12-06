# VM の第一歩: Calculator を VM で動かす

2026-12-06 · 設計の元: [vm-implementation-plan.md](vm-implementation-plan.md)

計画書の M0（ILConverter の分割）より前に、「C# → IL → バイトコード → C++ の VM で実行 → .NET と同じ結果」という流れを、いちばん小さな形で一度通したもの。扱えるのは int と float の四則演算・符号反転・int/float の変換・ローカル変数・引数への代入・無条件分岐だけ。フィールド、`new`、メソッド呼び出し、条件分岐はまだない。

## (a) 全体の流れ

```
GameContent/Calculator.cs
   │ dotnet build（Debug）
   ▼
GameContent/bin/Debug/net10.0/GameContent.dll ──── dotnet で実行 → 期待値（Program.Main の出力）
   │ ILConverter <dll> <出力先> --mvm GameContent.Calculator GameContent.Player
   ▼
bin/x64/Debug/GameContent.mvm   （＋ 人が読む一覧 GameContent.mvm.txt）
   │ Marionette.exe（Debug）の起動時に読む
   ▼
loader.cpp    … ファイルを丸ごと memsys::Persistent() に読み、検査して MethodInfo の表にする
scriptvm.cpp  … FindMethod で名前から探し、Invoke で引数を VM スタックに並べる
interpreter.cpp … 命令を1つずつ実行して戻り値を返す
selftest.cpp  … 31 通りの呼び出しを .NET の結果（表に写したもの）と比べて表示する
```

| 場所 | 新規・変更 | 役割 |
| --- | --- | --- |
| `GameContent/Calculator.cs` | 新規 | 例題のクラス |
| `GameContent/Program.cs` | 変更 | Hello World の後に、Calculator の結果（float はビット列も）を出す |
| `Tools/ILConverter/Bytecode.cs` | 新規 | 命令番号（`VmOp`）と命令の形 |
| `Tools/ILConverter/BytecodeCompiler.cs` | 新規 | 1メソッドの IL → VM 命令。レジスタ番号の割り当て |
| `Tools/ILConverter/BytecodeWriter.cs` | 新規 | `.mvm` ファイルの並びを決めて書く。形式の図は冒頭のコメント |
| `Tools/ILConverter/Program.cs` | 変更 | `--mvm` を付けた時だけバイトコードを出す。付けなければ今までどおり C++ を出す |
| `Tools/ILConverter/MethodTranslator.cs` | 変更 | IL の読み取り（`Instr`・`Decode`）を `internal` にして共有しただけ。C++ の出力は変わらない |
| `Source/Public/Script/scriptvm.h` | 新規 | エンジンから使う口（`Slot`・`Load`・`FindMethod`・`Invoke`・`RunSelfTest`） |
| `Source/Private/ScriptVM/bytecode.h` | 新規 | 命令番号とファイルの並び（C# 側と同じ番号） |
| `Source/Private/ScriptVM/loader.*` | 新規 | `.mvm` を読んで検査する |
| `Source/Private/ScriptVM/interpreter.*` | 新規 | 実行ループ |
| `Source/Private/ScriptVM/scriptvm.cpp` | 新規 | 口の実装。モジュールと VM スタック（1 MiB）を持つ |
| `Source/Private/ScriptVM/selftest.cpp` | 新規 | 動作確認 |
| `Source/Private/ScriptVM/calcsample.cpp` | 新規 | サンプル。C++ から C# の四則演算を VM で呼ぶ手順を一通り見せる（(e) を参照） |
| `Source/Private/App/main.cpp` | 変更 | `#if MARIONETTE_VM` の中で、memsys の初期化の直後に動作確認を呼ぶ |
| `Marionette.vcxproj`（.filters） | 変更 | ScriptVM の .cpp は Debug だけビルド。Debug に `MARIONETTE_VM=1` |

### .mvm を作って確かめる手順

今は手で実行する（Debug ビルドの前でも後でもよい。C++ の再ビルドは要らない）。リポジトリの一番上のフォルダーで:

```powershell
dotnet build GameContent -c Debug
```

```powershell
dotnet run --project Tools/ILConverter -- GameContent/bin/Debug/net10.0/GameContent.dll bin/x64/Debug --mvm GameContent.Calculator GameContent.Player
```

期待値（.NET での実行結果）を見る:

```powershell
dotnet GameContent/bin/Debug/net10.0/GameContent.dll
```

VM の動作確認だけをして終わる（ウィンドウを開かない。全部一致なら終了コード 0）:

```powershell
bin/x64/Debug/Marionette.exe --vmtest
```

引数なしで Debug 版を起動した時も、最初に同じ確認を表示してからゲームが始まる。`.mvm` が無い時は「読めませんでした」と出るだけで、ゲームはそのまま動く。

C++ 出力（Release 用）は今までと同じコマンドで、`Generated/` と一字一句同じものが出ることを確認済み:

```powershell
dotnet run --project Tools/ILConverter -- GameContent/bin/Release/net10.0/GameContent.dll Generated GameContent.Player
```

## (b) IL → VM 命令の対応（実際の出力）

`GameContent.mvm.txt` から抜粋。左が IL、右が VM 命令（位置はメソッド先頭からの 16 ビット単位、16 進）。

**AddI**（`public int AddI(int a, int b) => a + b;`）

```
GameContent.Calculator::AddI  引数 3・ローカル 0・レジスタ 5・戻り値 I4・コード 12 単位
  レジスタ: r0=this  r1=a  r2=b  r3=st0_i4  r4=st1_i4
  IL_0000  ldarg.1      | 0000  MOV             r3, r1
  IL_0001  ldarg.2      | 0003  MOV             r4, r2
  IL_0002  add          | 0006  ADD_I4          r3, r3, r4
  IL_0003  ret          | 000A  RET             r3
```

| IL | 評価スタック（実行後） | VM 命令 | 意味 |
| --- | --- | --- | --- |
| `ldarg.1` | [a] | `MOV r3, r1` | 深さ0（int）の置き場 r3 に a を写す |
| `ldarg.2` | [a, b] | `MOV r4, r2` | 深さ1（int）の置き場 r4 に b を写す |
| `add` | [a+b] | `ADD_I4 r3, r3, r4` | 上2つを足し、結果は深さ0 = r3 |
| `ret` | [] | `RET r3` | 深さ0 の値を返す |

**Combine**（`(a + b) * (a - b) / b`。スタックが3段まで積まれる）

```
GameContent.Calculator::Combine  引数 3・ローカル 0・レジスタ 6・戻り値 I4・コード 33 単位
  レジスタ: r0=this  r1=a  r2=b  r3=st0_i4  r4=st1_i4  r5=st2_i4
  IL_0000  ldarg.1      | 0000  MOV             r3, r1
  IL_0001  ldarg.2      | 0003  MOV             r4, r2
  IL_0002  add          | 0006  ADD_I4          r3, r3, r4
  IL_0003  ldarg.1      | 000A  MOV             r4, r1
  IL_0004  ldarg.2      | 000D  MOV             r5, r2
  IL_0005  sub          | 0010  SUB_I4          r4, r4, r5
  IL_0006  mul          | 0014  MUL_I4          r3, r3, r4
  IL_0007  ldarg.2      | 0018  MOV             r4, r2
  IL_0008  div          | 001B  DIV_I4          r3, r3, r4
  IL_0009  ret          | 001F  RET             r3
```

| IL | 評価スタック（実行後） | VM 命令 |
| --- | --- | --- |
| `ldarg.1` / `ldarg.2` / `add` | [a+b] | `MOV r3,r1` / `MOV r4,r2` / `ADD_I4 r3,r3,r4` |
| `ldarg.1` / `ldarg.2` / `sub` | [a+b, a-b] | `MOV r4,r1` / `MOV r5,r2` / `SUB_I4 r4,r4,r5`（深さ1・2を使う） |
| `mul` | [(a+b)*(a-b)] | `MUL_I4 r3,r3,r4` |
| `ldarg.2` / `div` | [… / b] | `MOV r4,r2` / `DIV_I4 r3,r3,r4` |
| `ret` | [] | `RET r3` |

**CombineLocal**（ローカル変数あり。Debug ビルドの C# コンパイラは `nop` と `br.s` も出す）

```
GameContent.Calculator::CombineLocal  引数 3・ローカル 4・レジスタ 9・戻り値 I4・コード 59 単位
  レジスタ: r0=this  r1=a  r2=b  r3=l0  r4=l1  r5=l2  r6=l3  r7=st0_i4  r8=st1_i4
  IL_0000  nop          |
  IL_0001  ldarg.1      | 0000  MOV             r7, r1
  IL_0002  ldarg.2      | 0003  MOV             r8, r2
  IL_0003  add          | 0006  ADD_I4          r7, r7, r8
  IL_0004  stloc.0      | 000A  MOV             r3, r7
  ...
  IL_0010  stloc.3      | 0031  MOV             r6, r7
  IL_0011  br.s IL_0013 | 0034  BR              @0036
  IL_0013  ldloc.3      | 0036  MOV             r7, r6
  IL_0014  ret          | 0039  RET             r7
```

- `nop` は何も出さない（右側が空）
- `l3` はソースにない変数。Debug ビルドのコンパイラが「戻り値を一度しまってから `ret` へ飛ぶ」形にするために足したもの
- `br.s IL_0013` の分岐先は、IL の位置 0013 を VM の位置 0036 に置き換えて書く（全部出し終えてから書き込む）

## (c) レジスタ番号の振り方

1つのメソッドのレジスタは、次の順で番号を振る（`BytecodeCompiler.cs` の冒頭）。

```
r0 .. r(引数-1)            引数。インスタンスメソッドなら r0 = this
その後ろ                   ローカル変数 l0, l1, ...
その後ろ                   評価スタック用。「深さ × 種類」ごとに1本、初めて使った順に番号を振る
```

- 評価スタックの考え方は既存の `MethodTranslator`（C++ 出力）と同じ。C++ 出力では `st0_i4` という変数だったものが、ここではレジスタ番号になる
- 深さが同じでも種類が違えば別のレジスタ。例えば `Average` では深さ0に int（r3 = st0_i4）と float（r5 = st0_f4）の両方が出てくる。`conv.r4` は `CONV_R4_FROM_I4 r5, r3` のように別のレジスタへ書く
- IL では分岐の合流点でスタックの深さと種類が必ず一致するので、どの経路から来ても同じレジスタを指す。合流点で形が合わない時は ILConverter がエラーにする
- 引数を先頭に置くのは、後で `CALL` を足す時に「呼び出し側が引数を並べた場所から、呼ばれた側のレジスタが始まる」（計画書 4.2 の Lua 方式）にしやすくするため
- 今は `ldarg` / `ldloc` も1命令ずつ `MOV` にしているので、命令数は IL とほぼ同じ。`ADD_I4 r3, r1, r2` のように引数を直接使う最適化は後で足す（(f) を参照）

## (d) インタプリタのループの読み方

`Source/Private/ScriptVM/interpreter.cpp` の `Execute` が全て。

```cpp
for( ;; ){
    const std::uint16_t *ins = code + pc;          // 今の命令。ins[0] が命令番号
    switch( static_cast<Op>( ins[0] ) ){
      case Op::MOV:    RD = RA; pc += 3; break;                       // [op][rd][rs]
      case Op::ADD_I4: RD.i4 = wrapAdd( RA.i4, RB.i4 ); pc += 4; break; // [op][rd][ra][rb]
      case Op::BR:     pc = ins[1]; break;                            // [op][分岐先]
      case Op::RET:    *ret = RD; return true;                        // [op][rs]
      ...
    }
}
```

- `RD` `RA` `RB` は `regs[ins[1]]` `regs[ins[2]]` `regs[ins[3]]` の略（マクロ）。レジスタは `Slot`（8 バイトの共用体）で、型の印を持たない。`ADD_I4` なら `.i4`、`ADD_R4` なら `.r4` として読む。型は命令が知っている
- 命令ごとに「計算してレジスタに書く → `pc` を命令の長さだけ進める」。長さは `bytecode.h` の形式の表のとおり
- 整数の `+ - *` は C++ では符号付きのあふれが未定義動作なので、符号なしで計算して折り返す（C# と同じ結果になる）
- float は double に広げず float のまま計算する。`%` は `std::fmod`
- `(int)float` は C++ の `static_cast` だと範囲外が未定義動作なので、.NET 9 以降と同じく飽和させる（`Truncate(1e10)` = 2147483647 で確認）
- 範囲の検査（命令番号・レジスタ番号・分岐先・最後の命令の後ろへ流れ出さないか）は `loader.cpp` が読み込み時に済ませているので、ループでは調べない。実行してみないと分からない整数の 0 除算と `INT_MIN / -1` だけ調べ、エラーを表示して止める（C# の例外は M5 まで扱わない）
- 呼び出し側（`scriptvm.cpp` の `Invoke`）は、VM スタックの先頭に引数を写し、残りのレジスタを 0 にしてから `Execute` を呼ぶ。今は `CALL` がないのでフレームは常に1つ

## (e) サンプル: C++ から C# の四則演算を VM で呼ぶ

`Source/Private/ScriptVM/calcsample.cpp` が、C++ から C# を呼ぶ手順をいちばん素直に書いたもの。Debug ビルドで次のように起動する（2つの数は省略すると 7 と 3）。

```powershell
bin/x64/Debug/Marionette.exe --vmcalc 7 3
```

手順は4つだけ（`callInt` の中身）。

```cpp
scriptvm::Load( path );                                                   // 1. GameContent.mvm を読む
const MethodInfo *m = FindMethod( "GameContent.Calculator::AddI" );       // 2. 名前で探す
const Slot args[3] = { Slot::Ref( nullptr ), Slot::I4( a ), Slot::I4( b ) }; // 3. r0 = this, r1 = a, r2 = b
Slot ret{};  Invoke( m, args, 3, &ret );                                  // 4. VM で実行。結果は ret.i4
```

実際の出力（抜粋）:

```
int（7, 3）
  AddI        (7, 3) = 10
  DivI        (7, 3) = 2
  CombineLocal(7, 3) = 13

float（7, 3）
  DivF        (7, 3) = 2.33333325
  CombineF    (7, 3) = 13.333333

  GameContent.Calculator::AddI の命令列（レジスタ 5 本: r0=this, r1=a, r2=b, 残りは計算用）
    0000  MOV             r3, r1
    0003  MOV             r4, r2
    0006  ADD_I4          r3, r3, r4
    000A  RET             r3
```

`--vmcalc 10 0` のように 0 で割ると、VM が `scriptvm: 実行時エラー: 0 で割りました（GameContent.Calculator::DivI の位置 0006、DIV_I4）` と出してそのメソッドの実行を止める（float の方は C# と同じく Infinity になる）。

**C# で計算していることの確かめ方**（2026-12-06 に実際に行った手順）

calcsample.cpp には足し算の式は書いていない。C# の方だけを変えて、C++ を再ビルドせずに結果が変わることを見る。

1. `GameContent/Calculator.cs` の `AddI` を `=> a + b + 100;` に変える
2. `dotnet build GameContent -c Debug` と ILConverter の `--mvm`（(a) の手順）だけを実行する。Marionette はビルドしない
3. `Marionette.exe --vmcalc 7 3` を実行すると `AddI (7, 3) = 110` になり、命令列に `LDC_I4 r4, 0x00000064`（= 100）と `ADD_I4` が1つずつ増える。Marionette.exe の更新日時は変わっていない
4. 確かめたら `AddI` を元に戻し、同じく .mvm を作り直す

## (f) 次の一歩の候補

小さい順に並べた。どれも「C# の例を足す → .NET の結果を表に写す → VM で一致を見る」の同じやり方で確かめられる。

1. **条件分岐と比較**: `brtrue` / `brfalse` / `beq` などと `ceq` / `clt` / `cgt`。計画書 4.4 のとおり「比較して分岐」を1命令にする（`BLT_I4 ra, rb, @先` など）。`if` と `for` が書けるようになる
2. **メソッド呼び出し（CALL）**: Calculator の中で別のメソッドを呼ぶ。呼び出し側のレジスタの後ろにフレームを積む（Lua 方式）。フレームの頭に `{ method, pc, base }` を置き、エラー時に C# のスタックトレースを出す
3. **インスタンスフィールド（LDFLD / STFLD）**: Player を C++ 側で確保して `this` として渡す。ここで Player の2000フレーム比較（M1 の完了条件）に近づく。フィールドのオフセットを ILConverter が決めて .mvm に書く
4. **MOV を減らす**: `ldarg` / `ldloc` をすぐ `MOV` にせず、「スタックのこの段は今 r1 を指している」と覚えておき、使う命令で直接 r1 を読む。`AddI` が `ADD_I4 r3, r1, r2` + `RET r3` の2命令になる。ただし `stloc` で元の変数が書き換わる前と、分岐の合流点では `MOV` しておく必要がある
5. **int64 / double**: 命令を `_I8` / `_R8` に広げるだけなので、1〜3 の後でまとめて足せる
6. **.mvm の自動生成**: Marionette.vcxproj に Debug だけで動くカスタムターゲットを足し、`GameContent.dll` が新しい時だけ ILConverter を実行して `bin/x64/Debug` に置く（計画書 3章「ビルドと実行の流れ」2・3）
7. **命令番号の二重定義をなくす**: 今は `Bytecode.cs` と `bytecode.h` に手で同じ番号を書いている。ILConverter が `bytecode.h` の命令番号の部分を生成する形にすると、ずれる心配がなくなる
8. **M0（ILConverter の分割）**: 2〜3 で `BytecodeCompiler` と `MethodTranslator` の重なりが大きくなってきたら、計画書どおり IL 解析を共通の IR にまとめる
