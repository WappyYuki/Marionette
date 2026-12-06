# VM の第二歩: Player のロジックを C# で動かす

2026-12-06 · 前の段階: [vm-step1.md](vm-step1.md) · 設計の元: [vm-implementation-plan.md](vm-implementation-plan.md)

Debug ビルドで、プレイヤーの上昇・下降・移動のロジックを C++ ではなく `GameContent/Player.cs` で動かすようにした。C# は ILConverter で `.mvm` に変換し、ゲーム中に VM で実行する。C++ の `Player` は描画を担当し、C# が計算した結果（位置・向き・状態）を写し取るだけになった。Release ビルドは今までどおり C++ のロジックで動く。

## (a) 全体の形

```
BalloonGame（C++）
   │ player_->UpdateLift() / AddBalloons() / Move() / SetPosition()
   ▼
Player（C++、Source/Private/Actor/player.cpp）
   │ Debug: scriptvm::Invoke( "GameContent.Player::UpdateLift", this = C# のオブジェクト )
   ▼
VM（Source/Private/ScriptVM）── GameContent.mvm の命令を実行
   │ C# のオブジェクト（32 バイト。x y z yaw dia liftState balloonCount）を読み書きする
   ▼
Player（C++）が get_X・get_Y … を呼んで結果を x_ y_ z_ yaw_ … に写す → 描画はこれを使う
```

- C# のオブジェクトは `scriptvm::NewObject` で確保する。C# の `new Player()` と同じく、全て 0 で埋めた状態から始まる。GC がまだないので、C++ の `Player` のデストラクタで `DeleteObject` して返している
- BalloonGame は何も変えていない。`Player` の関数の中だけが「C# のオブジェクトがあれば VM、無ければ C++」に分かれる（`player.cpp`）
- `.mvm` に Player が無い時（作り忘れ・古い .mvm）は、メッセージを出して C++ のロジックで動く
- Debug で起動すると、コンソールに `Player: ロジックは C#（GameContent/Player.cs）を VM で動かします` と出る

## (b) VM に足したもの

Player の IL（Debug ビルド）に出てくる命令を扱えるようにした。

| C# / IL | VM 命令 | 例 |
| --- | --- | --- |
| フィールドを読む `ldfld` | `LDFLD_I4` / `LDFLD_R4 rd, robj, +位置` | `LDFLD_R4 r2, r1, +0`（x を読む） |
| フィールドに書く `stfld` | `STFLD_I4` / `STFLD_R4 rs, robj, +位置` | `STFLD_I4 r4, r2, +24`（balloonCount に書く） |
| 比較 `ceq` `clt` `cgt`（`.un` 付きも） | `CEQ` `CLT` `CGT` `CLT_UN` `CGT_UN`（`_I4` / `_R4`） | `CLT_R4 r10, r8, r11`（y < 10） |
| 条件分岐 `brtrue` `brfalse` | `BRTRUE` / `BRFALSE r, @先` | |
| 比べて分岐 `beq` `bne.un` `blt` `bge` … | 比較 + `BRTRUE` / `BRFALSE` の2命令 | `bne.un` → `CEQ_I4` + `BRFALSE` |
| `switch` | `SWITCH r, @先0, @先1, …` | `switch (liftState)` |
| `dup` / `pop` | `MOV` / 何も出さない | `x = y = z = 0` |
| `MathF.Sin` など | `MATHF rd, rs, 関数` | `MATHF r7, r7, Sin` |

**フィールドの置き場所**は ILConverter（`BytecodeWriter.AddType`）が宣言の順に 4 バイトずつ決め、`.mvm` の型表・フィールド表に書く。`GameContent.mvm.txt` の先頭に出る:

```
型 GameContent.Player  大きさ 32 バイト
  +0   x（R4）
  +4   y（R4）
  +8   z（R4）
  +12  yaw（R4）
  +16  dia（R4）
  +20  liftState（I4）
  +24  balloonCount（I4）
```

計画書 5.1 の「オブジェクトの頭（型情報・GC の印）」はまだ付けていない（M3 で足す）。

**変換の例**（`AddBalloons`: `balloonCount += count;`）

```
  IL_0001  ldarg.0              | 0000  MOV             r2, r0
  IL_0002  ldarg.0              | 0003  MOV             r3, r0
  IL_0003  ldfld balloonCount   | 0006  LDFLD_I4        r4, r3, +24
  IL_0008  ldarg.1              | 000A  MOV             r5, r1
  IL_0009  add                  | 000D  ADD_I4          r4, r4, r5
  IL_000A  stfld balloonCount   | 0011  STFLD_I4        r4, r2, +24
  IL_000F  ret                  | 0015  RET_VOID
```

r2・r3 は「スタックの深さ 0・1 にある参照（this）」、r4・r5 は「深さ 1・2 の int」。第一歩と同じ「深さ × 種類」の割り当てに、参照（`st0_o` など）が加わった。

**「以上」「以下」の分岐**は、「より小さい」「より大きい」の否定で作る。float では NaN の扱いが変わるので注意（`BytecodeCompiler.CompareBranch` のコメント）:

| IL | float の時 | int の時 |
| --- | --- | --- |
| `bge a, b`（NaN なら分岐しない） | `CLT_UN_R4` が偽なら分岐 | `CLT_I4` が偽なら分岐 |
| `bge.un a, b`（NaN でも分岐する） | `CLT_R4` が偽なら分岐 | `CLT_UN_I4`（符号なし）が偽なら分岐 |

## (c) 確かめたこと

1. **.NET と VM の 2000 フレーム比較**: `Program.Main` の `RunPlayer` と `selftest.cpp` の `runPlayerFrames` が、同じ入力（50 フレームごとに風船 1 個、移動量と回転は frame から計算）で Player を 2000 フレーム動かす。毎フレームの lift・X・Y・Z・Yaw・状態・風船の数を FNV-1a のハッシュにまとめて比べる。地面 797 / 上昇 600 / 下降 603 フレームで、3つの状態を全て通る

   ```
   .NET: Player ハッシュ: 0x069333D5（地面 797 / 上昇 600 / 下降 603）
   VM  : Player 2000 フレーム: X [0x40E9B074] Z [0xC26DA14B] 地面 797 / 上昇 600 / 下降 603 ハッシュ 0x069333D5 … 一致
   ---- VM 動作確認: 32 件中 32 件が .NET と一致
   ```

   float はビットまで一致した（`MathF.Sin` / `Cos` と C の `sinf` / `cosf` も同じ結果）

2. **ゲームとして起動**: Debug の Marionette.exe を起動し、`Player: ロジックは C#（GameContent/Player.cs）を VM で動かします` が出て、エラーなく動くこと
3. **Release**: ビルドが通ること（VM のファイルは入らず、Player は C++ のロジック）。ILConverter の C++ 出力（`Generated/`）が変わらないこと

## (d) 手順

```powershell
dotnet build GameContent -c Debug
```

```powershell
dotnet run --project Tools/ILConverter -- GameContent/bin/Debug/net10.0/GameContent.dll bin/x64/Debug --mvm GameContent.Calculator GameContent.Player
```

```powershell
.\bin\x64\Debug\Marionette.exe --vmtest
```

最後のコマンドで「32 件中 32 件が .NET と一致」と出れば OK。引数なしで起動するとゲームが始まる。

C# だけ直した時（例えば `Player.cs` の上昇の速さ 0.05f を変える）は、上の2つのコマンドだけで反映される。Marionette の再ビルドは要らない。ただし `selftest.cpp` の期待値は .NET の結果を写したものなので、`--vmtest` は「不一致」になる（`dotnet GameContent/bin/Debug/net10.0/GameContent.dll` の最後の3行を見て直す）。

**注意**: ildasm で `GameContent.dll` を開いたままだと、ファイルがロックされて `dotnet build GameContent` が失敗する。ビルドの前に ildasm を閉じること。

## (e) 今の制限と次の一歩

- **呼び出しのたびに状態を全部写している**: C++ の `Player` は C# のメソッドを呼ぶたびに、7 つの get を VM で呼んで写し取る（1 フレームで 30 回ほど）。今の規模なら問題ないが、C++ 側がフィールドの位置（型表にある）を使って直接読む形にすると減らせる
- **C# から C# を呼べない（CALL がない）**: Player は自分のメソッドを呼ばないので今は困らない。次に足す候補の筆頭
- **コンストラクタを実行していない**: `.ctor` は飛ばし、0 で埋めた状態から始めている。フィールドに初期値（`float speed = 0.05f;` など）を書くと `.ctor` に入るので、CALL と合わせて対応が要る
- **比べて分岐が2命令**: `CEQ_I4` + `BRFALSE` を1つの `BNE_I4` にまとめると命令数が減る（計画書 4.4）
- **ゲーム全体（BalloonGame）はまだ C++**: 計画書 M2 の `ScriptGamePlay`（OnStart / OnUpdate / OnDraw を C# で書く）に進むと、風船やカメラも C# に移せる
