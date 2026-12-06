# Marionette GameContent VM 実装計画書

2026-12-06 · 原本: [Claude Docs](https://claude.ai/artifact/RHtCUWLVpZhPxb6R3J2fED)

## 1. 目的とスコープ

Debug ビルドでは GameContent の C# を C++ に変換せず、C++ で書いた VM(ローダー+インタプリタ)で実行する。Release ビルドは今の ILConverter による C++ 変換(AOT)のまま。C# を直したときに C++ の再ビルドなしで試せるようにするのが狙いで、方式は HybridCLR と同じ「Debug はインタプリタ、Release は AOT」。

**この計画書で決めること**

- ILConverter と VM の役割分担、VM が読むバイトコードの形式
- 値・スタック・オブジェクト・GC の設計(これまでの議論で決めた「自前 GC をC++側で持つ」方針に沿う)
- エンジン(C++)との呼び出し口。VM と AOT で同じ口を使う
- 段階的な実装順と、各段階の完了条件

**スコープ外(今回はやらない)**

- JIT(実行時の機械語生成)。分類上もインタプリタにとどめる
- Visual Studio からの C# ステップ実行などのデバッガ連携
- マルチスレッドでのスクリプト実行。スクリプトはメインスレッドだけで動かす
- 本物の .NET 標準ライブラリ(System.Private.CoreLib)の解釈

## 2. 現状(2026-12-06 時点のリポジトリ)

ILConverter はすでに「IL の評価スタックを、深さ×種類ごとの変数に割り当てる」処理を持っている。これはレジスタ型 VM の命令を作る処理そのものなので、VM の命令生成はこの部分を共有して作れる。

| 対象 | 今の状態 | VM への影響 |
| --- | --- | --- |
| `Tools/ILConverter`(C#, .NET 10) | `System.Reflection.Metadata` で `GameContent.dll` を読み、指定した型を C++ の構造体とメンバー関数に変換する。対応は数値型、インスタンスフィールド、四則演算・比較・分岐・switch、同じアセンブリ内の呼び出し、MathF/Math。static フィールド、.cctor、値型、配列、文字列、ジェネリック、例外、仮想関数、外部型は `NotSupportedException` で止まる | IL の解析(命令の読み取り、スタックの追跡、型の解決)を VM 用にも使い回す |
| `MethodTranslator.cs` | 評価スタックを `st{深さ}_{種類}`(種類は I4/I8/R4/R8/Ref)の変数で表し、分岐の合流点でも同じ変数になることを利用して goto とラベルに置き換える | この変数がそのまま VM のレジスタ番号になる。各メソッドのどのレジスタが参照(Ref)かも静的に分かるので、正確な GC のルート走査に使える |
| `Generated/GameContent.gen.*` | `GameContent_Player` 構造体(フィールドのみ、オブジェクトヘッダなし)と、全メソッドのメンバー関数。`get_X` などのプロパティも関数になる。float の計算は float のまま行う | AOT 側のオブジェクトにも、GC と仮想呼び出しのためのヘッダを足す必要がある |
| `GameContent/Player.cs` | C++ の `Player` と同じロジック。数値・フィールド・分岐・`MathF` だけで書かれ、C# 版と変換版を2000フレーム動かしてビットまで一致することを確認済み | VM の最初の合格基準にそのまま使える |
| `Source/Public/Memory` | `heapsys`(mimalloc を DLL の動的オーバーライドで使用。グローバル new/delete も mimalloc)と、`memsys`(mimalloc の上の Frame / Persistent / PoolHeap の3アリーナ、`Pool`、`ObjectPool<T>`) | VM のスタックは Persistent、GC ヒープは mimalloc から取る |
| `Source/Public/Actor`, `GamePlay` | `Actor`(仮想 DrawShape)、`Player`/`Balloon` は `ObjectPool` に置く。`InGamePlay` は OnStart/OnUpdate/OnDraw/OnFinish を持つ基底クラスで、`BalloonGame` が継承 | C# のゲームロジックは「InGamePlay を継承した C++ のクラスが VM を呼ぶ」形でつなぐ |
| ビルド | `Marionette.vcxproj` は C++20、x64 のみ(GameInput のため)、Debug/Release。生成 C++ はまだビルドに入っていない | Debug と Release で中身を切り替える設定が必要 |

**これまでに決めた方針(プロジェクトのチャットより)**

- VM 本体は C++、変換ツールは C# で作る
- C# のオブジェクトは、C# の GC ではなく C++ 側の自前 GC(マーク&スイープ)で管理し、解放は C++ のアロケーターに返す
- エンジンの物(Sphere など)は C++ が持ち、C# は世代番号付きのハンドルだけを持つ。破棄はフレーム末にまとめて行う
- 最終的には Engine / ScriptRuntime / ScriptVM / ScriptAOT を .lib に分ける構成を想定している

## 3. 全体構成と責務分担

推奨は「ILConverter がビルド時に VM 用のバイトコードファイルも書き出し、VM はそれを読んで実行するだけ」にする形。IL の解析とレジスタ割り当ては C# 側の1か所にまとまり、C++ 出力と VM 出力の挙動の差が出にくい。VM は C++ でメタデータを読む必要がなくなり、小さく保てる。

```
[ビルド時(C#)]
  GameContent(C#) → GameContent.dll → ILConverter(IL解析 → 型レイアウト → 型付きIR)
                                          ├→ GameContent.mvm   (Debug 用バイトコード)
                                          └→ Generated C++     (Release 用 .gen.cpp/h)
[実行時(Marionette.exe、C++)]
  Engine(ScriptGamePlay・Actor・memsys) ⇄ ScriptRuntime(IScriptBackend・関数登録表・ハンドル表)
                                              ├→ ScriptVM (Debug)   … .mvm を起動時に読む
                                              └→ ScriptAOT(Release) … 生成 C++ をコンパイル・リンク
```

エンジンは ScriptRuntime の口だけを使うので、Debug と Release で変わるのは ScriptVM / ScriptAOT の2つだけになる。

| 部品 | 言語・動く時 | 責務 |
| --- | --- | --- |
| ILConverter フロントエンド | C#・ビルド時 | DLL を読み、型レイアウト(フィールドのオフセット、参照フィールド表、vtable)を確定し、各メソッドの IL を型付きのレジスタ形式の中間表現(IR)に直す。非対応の機能はここでエラーにする |
| C++ バックエンド(既存を移す) | C#・ビルド時(Release) | IR から `Generated/*.gen.cpp/h` を出す |
| バイトコードバックエンド(新規) | C#・ビルド時(Debug) | IR から `GameContent.mvm` を出す。トークンは全て表の番号に解決済みにする |
| ScriptRuntime | C++・実行時(両構成) | エンジンとスクリプトの共通の口。`IScriptBackend`、ネイティブ関数の登録表、ネイティブオブジェクトのハンドル表、遅延破棄 |
| ScriptVM | C++・実行時(Debug) | `.mvm` のローダー、インタプリタ、GC ヒープ、例外の巻き戻し |
| ScriptAOT | C++・実行時(Release) | 生成 C++ をビルドに入れ、`IScriptBackend` を生成コードへの直接呼び出しで実装する |

**ビルドと実行の流れ**

1. `GameContent.csproj` をビルドして `GameContent.dll` を作る
2. ILConverter を MSBuild のカスタムターゲットで実行する。入力 DLL を `Inputs`、出力を `Outputs` に書き、C# が変わっていなければ飛ばす
3. Debug: `GameContent.mvm` を exe の隣にコピーし、起動時に VM が読む。C# だけ直した時は C++ の再ビルドが要らない
4. Release: `Generated/` の C++ をそのままコンパイル・リンクする

**別案(推奨しない)**: VM が C++ で DLL を直接読み、初回呼び出し時に変換する方式。ビルド手順は1つ減るが、メタデータの読み取りと IL の解析を C++ でもう一度書くことになり、C# 側と二重実装になる。

## 4. バイトコードと実行モデル

VM はレジスタ型にする。IL の `ldarg / ldfld / add / stfld` のような積み降ろしを、型の決まった3番地命令1つにまとめ、命令数と実行時の型判定を減らす。レジスタ番号は ILConverter の `st{深さ}_{種類}` とローカル・引数にそのまま番号を振ったもの。

### 4.1 値の表現

- レジスタ1本は 8 バイトの共用体 `Slot { int32_t i4; int64_t i8; float r4; double r8; Object* ref; }`。型タグは持たない。型は命令が知っている
- 各メソッドについて「どのレジスタが参照か」のビット表を ILConverter が出す。GC はこれでスタックを正確に走査する(タグなしでも正確な GC にできる)
- float は float のまま計算する(double に広げない)。AOT 側と結果をビットまで合わせるため。C++ 側は `/fp:precise` を前提にする
- 値型(struct)は M4 で扱う。案は「フレームごとの値型領域にバイト列で置き、レジスタにはその場所を持つ」

### 4.2 スタックとフレーム

- VM スタックは起動時に `memsys::Persistent()` から 1 MiB 程度を1回だけ確保する(大きさは Config で変えられるようにする)
- 呼び出しは Lua 方式のスライド窓にする。呼び出し側が引数を自分のレジスタの末尾に並べ、呼ばれた側のフレームはそこから始まるので引数のコピーが要らない
- フレームの頭に `{ const MethodInfo* method; uint32_t pc; Slot* base; }` を置き、例外の巻き戻しとスタックトレースに使う
- スタックあふれは呼び出し時に検査して、例外(M5 までは即停止)にする

### 4.3 命令の形式

- 16 ビット単位の可変長(Android の Dalvik に近い形)。先頭 16 ビットが命令番号、続く 16 ビットずつがレジスタ番号・即値・表の番号
- 分岐先は命令の位置(16 ビット単位の番号)に解決済みにする。トークンも型表・メソッド表・フィールドのオフセットに解決済みにする
- 実行ループは `switch` で始める。MSVC は GCC の computed goto(ラベルのアドレス)が使えないため、速度が足りなければ関数ポインタ表方式を後で試す

### 4.4 命令セット(初版)

| 分類 | 命令 | 備考 |
| --- | --- | --- |
| 移動・定数 | `MOV`, `LDC_I4`, `LDC_I8`, `LDC_R4`, `LDC_R8`, `LDNULL` | 定数は 32/64 ビットをそのまま命令に埋める |
| 算術 | `ADD/SUB/MUL_{I4,I8,R4,R8}`, `DIV/REM_{I4,I8,R4,R8}`, `DIV_UN/REM_UN_{I4,I8}`, `NEG_*`, `AND/OR/XOR/SHL/SHR/SHR_UN_{I4,I8}`, `NOT_*` | 整数の加算は2の補数で折り返す。整数の 0 除算と `INT_MIN / -1` は例外 |
| 変換 | `CONV_{I1,I2,I4,I8,U1,U2,U4,U8,R4,R8,R_UN}_from_{I4,I8,R4,R8}` | float→int の範囲外は C# と同じ結果になるよう関数で処理する |
| 比較 | `CEQ/CLT/CGT(_UN)_*` | NaN の扱いは IL の定義どおり |
| 分岐 | `BR`, `BRTRUE`, `BRFALSE`, `B{EQ,NE,LT,LE,GT,GE}(_UN)_*`, `SWITCH` | 比較と分岐をまとめた形にして命令数を減らす |
| フィールド | `LDFLD_*`, `STFLD_*`(オフセット直指定)、`LDSFLD_*`, `STSFLD_*` | null は LDFLD/STFLD の中で検査する |
| 呼び出し | `CALL`, `CALLVIRT`(vtable 番号)、`CALLIFACE`, `CALLNATIVE`(登録表の番号)、`CALLINTRINSIC`(MathF など)、`RET`, `RET_VOID` | `CALLVIRT` で `this` が null なら例外 |
| オブジェクト | `NEWOBJ`(確保だけ、.ctor は続く `CALL`)、`ISINST`, `CASTCLASS`, `BOX`, `UNBOX` | `.cctor` 未実行の型は初回アクセス時に実行する |
| 配列・文字列 | `NEWARR`, `LDLEN`, `LDELEM_*`, `STELEM_*`, `LDSTR` | 範囲外は例外 |
| 例外 | `THROW`, `RETHROW`, `LEAVE`, `ENDFINALLY` | M5 |

**変換の例**(`Player.UpdateLift` の `y += 0.05f`)

```
// IL (6命令)               // VM (3命令、r0 = this)
ldarg.0                     LDFLD_R4  r2, r0, +y
ldarg.0                     ADDK_R4   r2, r2, 0.05f
ldfld   float32 Player::y   STFLD_R4  r0, +y, r2
ldc.r4  0.05
add
stfld   float32 Player::y
```

`ADDK_R4` のような「定数との演算」はよく出る形だけ後から足す(最初は `LDC_R4` + `ADD_R4` でよい)。

### 4.5 バイトコードファイル `.mvm` の中身

| 部分 | 中身 |
| --- | --- |
| ヘッダ | 識別子 `MVMB`、形式の版、元 DLL の MVID(取り違え防止)、各表の位置 |
| 文字列表 | 型名・メソッド名(スタックトレースとネイティブ関数の名前解決用)と `ldstr` の文字列(UTF-16) |
| 型表 | 名前、基底型、インスタンスの大きさ、フィールド(名前・オフセット・種類)、参照フィールドのオフセット表、vtable、実装しているインターフェース、static 領域の大きさと参照表、.cctor |
| メソッド表 | 名前、所属の型、引数と戻り値の種類、レジスタ数、参照レジスタのビット表、コードの位置、例外ハンドラ表、IL 位置との対応表(PDB の行番号を付けられるように) |
| ネイティブ取り込み表 | `"Marionette.Native::Sphere_Create"` のような名前と引数の種類。ロード時に ScriptRuntime の登録表と突き合わせ、無ければロードを失敗させる |
| コード | 全メソッドの命令列(16 ビット単位) |

## 5. 型・オブジェクトとメモリ管理

オブジェクトの並び(レイアウト)は ILConverter が1回だけ計算し、VM と AOT の両方が同じものを使う。こうするとネイティブ関数や GC はどちらの構成でも同じコードで済む。メモリは C# の GC を使わず、mimalloc の上に自前のマーク&スイープ GC を置く。

### 5.1 オブジェクトの形

```cpp
struct ObjHeader {          // 16 バイト。全ての参照型の先頭
    const TypeInfo* type;   // 型情報(vtable・参照フィールド表を含む)
    uint32_t gcBits;        // マーク印など
    uint32_t extra;         // 配列なら要素数、それ以外は予備
};
// GameContent.Player = ObjHeader + x,y,z,yaw,dia(float) + liftState,balloonCount(int)
```

- フィールドは基底クラスの分が先、自分の分が後。並びは宣言順で、各型の境界に合わせる(`[StructLayout]` には M4 以降で対応)
- `TypeInfo` は .mvm の型表から VM が作る。AOT では ILConverter が同じ内容を C++ の定数として書き出す
- 今の `GameContent_Player` はヘッダを持たないので、M3 で AOT 側にもヘッダを足す。メンバー関数で呼ぶ今の形は、ヘッダを持つ構造体でもそのまま使える
- 文字列は `ObjHeader + 長さ + UTF-16 の文字`、配列は `ObjHeader(extra = 要素数) + 要素` にする(M4)

### 5.2 GC ヒープ

- 置き場所: mimalloc から確保する。既存の `heapsys` と同じく mimalloc の名前はヘッダに出さず、`Source/Private/ScriptVM` の中に閉じ込める
- 確保: `NEWOBJ` で型の大きさだけ確保し、0 で埋めてヘッダを書く。全オブジェクトを一覧にしてスイープで回る(mimalloc の専用ヒープ + ブロック走査で一覧を持たずに済ませる案もあるが、mimalloc 3.x の API を確かめてから決める)
- 回収: マーク&スイープ、止めて全部回す(Stop-the-world)、オブジェクトは動かさない。スクリプトはメインスレッドだけで動くので、ロックは不要
- 回収する時: (1) 確保量が前回の回収後の2倍を超えた次のフレーム末(`InGamePlay::Update` の後)、(2) 確保に失敗しそうな時はその場で。オブジェクトを動かさないので、その場で回しても安全
- ルート: VM スタックの参照レジスタ(メソッドごとのビット表で判定)、static フィールドの参照、C++ 側が保持している GC ハンドル表
- 解放: 印の付かないものを mimalloc に返す。ファイナライザ(`~T()`)は M3 では非対応にし、必要なら後で「キューに入れて次の回収で解放」する形を足す
- Debug 用の検査: 確保のたびに回収する「GC ストレスモード」と、解放した領域を 0xDD で埋めるモードを付ける

### 5.3 その他のメモリ

| 用途 | 置き場所 | 理由 |
| --- | --- | --- |
| VM スタック | `memsys::Persistent()` | 起動時に1回確保して終了まで使う |
| .mvm の中身・TypeInfo・MethodInfo | `memsys::Persistent()` | 読み込み後は変わらない。ホットリロード(M6)時は Mark/ResetTo で作り直す |
| static フィールド領域 | `memsys::Persistent()` | 型ごとに1つ。参照フィールドは GC のルートになる |
| GC ハンドル表・ネイティブハンドル表 | `memsys::PoolHeap()` の `Pool` | 同じ大きさの枠を使い回す |
| C# のオブジェクト | GC ヒープ(mimalloc) | 大きさも寿命もばらばら |

これまでのチャットで出した方針どおり、C# のオブジェクトの解放は C++ 側の GC が決め、C++ のアロケーターに返す。

## 6. C++ とのやり取りと例外

境界は「変換の要らない値(int・float・bool・ハンドル)だけを渡す細い口」にし、VM と AOT で同じ登録表を使う。これでマーシャリングはほぼ不要になり、AOT ではただの関数呼び出しになる。

### 6.1 C# から C++ を呼ぶ

C# 側は本体のない `static extern` メソッドとして宣言し、ILConverter が「本体がなく `InternalCall` が付いたメソッド」をネイティブ取り込み表に入れる。

```csharp
// GameContent/Native/Native.cs
namespace Marionette
{
    internal static class Native
    {
        [MethodImpl(MethodImplOptions.InternalCall)]
        public static extern uint Sphere_Create(float radius);
        [MethodImpl(MethodImplOptions.InternalCall)]
        public static extern void Actor_SetPosition(uint handle, float x, float y, float z);
        [MethodImpl(MethodImplOptions.InternalCall)]
        public static extern void Object_Destroy(uint handle);
    }
}
```

```cpp
// C++ 側(ScriptRuntime)。VM でも AOT でも同じ関数を使う
using NativeFn = void (*)( ScriptContext &ctx, const Slot *args, Slot *ret );
void RegisterNative( const char *name, NativeFn fn );   // 起動時に登録

static void Sphere_Create( ScriptContext &ctx, const Slot *args, Slot *ret )
{
    ret->i4 = ctx.Handles().Create<SphereActor>( args[0].r4 ).value;
}
// RegisterNative( "Marionette.Native::Sphere_Create", Sphere_Create );
```

- VM: ロード時に名前で登録表を引いて `CALLNATIVE n` の片付け先を決める。引数は呼び出し側のレジスタをそのまま `args` として渡すのでコピーは発生しない
- AOT: 同じ登録表を使うか、生成 C++ から対応する C++ 関数を直接呼ぶ(最初は登録表経由で共通化し、速度が必要になったら直接呼びに切り替える)
- 引数に使える型: `int / uint / long / float / double / bool`、ハンドル、フィールドがそれらだけの struct(M4)。`string` は M4 で UTF-16 → UTF-8 の一時コピーを `memsys::Frame()` に作って渡す
- ILConverter はこれ以外の型を持つネイティブ宣言をエラーにする

### 6.2 エンジンの物を C# から持つ(ハンドル)

- C++ のオブジェクトは今どおり `ObjectPool` に置き、ScriptRuntime のハンドル表に登録する。C# には `番号(24bit) + 世代(8bit)` の `uint` だけを返す
- `Object_Destroy` は破棄予約だけ行い、フレーム末にまとめて `ObjectPool::Destroy` する。その時に世代を進めるので、古いハンドルは無効と判定できる
- C# 側のラッパー(`class Sphere { uint handle; }`)は普通の C# オブジェクトとして GC が管理する。ファイナライザでの自動破棄はしない(シーンに置いた物は C# の参照がなくても生きるべきなので)

### 6.3 C++ から C# を呼ぶ

```cpp
class IScriptBackend {                       // ScriptRuntime
public:
    virtual bool Load( const char *module ) = 0;
    virtual MethodId FindMethod( const char *fullName ) = 0;   // "GameContent.MyGame::OnUpdate"
    virtual bool Invoke( MethodId m, ScriptRef self, const Slot *args, Slot *ret ) = 0;
    virtual ScriptRef New( const char *typeName ) = 0;         // .ctor まで呼ぶ
    virtual void Collect() = 0;                               // フレーム末に呼ぶ
};
std::unique_ptr<IScriptBackend> CreateScriptBackend();     // Debug は VM、Release は AOT
```

- ゲームの入口は `InGamePlay` を継承した C++ の `ScriptGamePlay` にする。OnStart で C# のゲームクラスを `New` し、OnUpdate / OnDraw / OnFinish でそれぞれ C# の同名メソッドを `Invoke` する
- C++ が C# のオブジェクトを持ち続ける時は、生ポインタではなく GC ハンドル表に登録した `ScriptRef` を持つ。ハンドル表が GC のルートになるので回収されない
- `#if MARIONETTE_VM` は `CreateScriptBackend()` の1か所だけにし、エンジンの他の場所には散らさない

### 6.4 制御フローと例外

- 分岐・ループ・switch は IL の分岐をそのまま命令位置へのジャンプにする(ILConverter の goto 出力と同じ考え方)
- M4 までは例外に対応せず、null 参照・範囲外・0 除算は「スクリプトを止め、C# のスタックトレースを出して Debug では `__debugbreak()`」にする。`throw` / `try` は ILConverter がエラーにする
- M5 で IL の例外ハンドラ表(try/catch/finally の範囲)を .mvm に入れる。`THROW` で例外オブジェクトを持ってフレームを外側へたどり、型が合う catch を探す。その前に finally を内側から実行する(IL の2段階の巻き戻しを簡略化し、フィルター節は非対応)
- 例外は C++ の例外で実装しない。インタプリタのループの中で「例外中」の状態として扱う。ネイティブ関数は `ctx.Throw(...)` で例外を予約して戻るだけ
- C# の例外が `Invoke` の外まで出たら、`Invoke` は false を返し、`ScriptGamePlay` はログを出して `EndPlay()` する

## 7. 対応する C# の範囲

VM と AOT は常に同じ範囲に対応させ、非対応のものは ILConverter がビルド時にエラーで止める(実行して初めて分かることをなくす)。標準ライブラリは中身を解釈せず、許可したメソッドだけを C++ の組み込み関数に置き換える(今の MathF と同じやり方)。

| 機能 | 対応段階 | メモ |
| --- | --- | --- |
| 数値型・enum・四則演算・比較・分岐・switch・ループ | M1 | 今の ILConverter の範囲 |
| インスタンスフィールド・プロパティ・メソッド呼び出し | M1 | |
| static フィールド・static メソッド・.cctor | M1 | 今の ILConverter では未対応なので、ここで足す |
| `MathF` / `Math` の主要関数 | M1 | 組み込み関数として C の関数を呼ぶ |
| `new`、クラスの継承、virtual / override、abstract、interface、`is` / `as` / キャスト | M3 | |
| ネイティブ関数(`InternalCall`)とハンドル | M2 | |
| struct(`Vector3` など)、`ref` / `out` 引数 | M4 | 値型領域と `&` 参照の命令を足す |
| 配列(1次元)、`string`(リテラル・連結・比較・長さ)、box / unbox | M4 | `string.Format` や数値の書式指定は組み込みで最小限だけ |
| `try` / `catch` / `finally` / `throw`、`using` | M5 | 例外フィルター(`when`)は非対応 |
| デリゲート・ラムダ(キャプチャあり)、`Action` / `Func` | M5 | クロージャはコンパイラが作る普通のクラスなので M3 があれば主に呼び出しの対応 |
| ジェネリック(自作の `List<T>` など) | M5 | 型引数ごとに実体化する(AOT と同じやり方) |
| BCL のコレクション(`System.Collections.Generic.List<T>` など) | 未定 | 未決事項 Q2 を参照 |
| リフレクション、`dynamic`、LINQ、`async` / `await`、イテレーター(`yield`)、スレッド、`unsafe` ポインタ、多次元配列、P/Invoke(`DllImport`) | 非対応 | `yield` と `async` はコルーチンが欲しくなったら別途検討 |

**書き方のルール(GameContent 側)**

- フィールドとネイティブ境界は変換の要らない型で持つ。毎フレームの `new` は避ける(GC の負担が減る)
- `Console.WriteLine` は組み込みでエンジンのログにつなぐ(`Program.Main` の Hello World を M1 の確認に使う)
- GameContent.csproj に、非対応 API を使ったら C# のコンパイル時に警告を出す Roslyn アナライザーを後で足すと、エラーがもっと早く分かる(任意)

## 8. フォルダ配置・進め方・テスト

### 8.1 フォルダ配置

今の `Source/Public`(他の機能から使うヘッダ)と `Source/Private`(実装)の機能別の分け方に合わせる。最初は `Marionette.vcxproj` の中に置き、Debug / Release の切り替えは `Condition` 付きの `ItemGroup` で行う。.lib への分割は両方の経路が動いてから(未決事項 Q3)。

```
Source/
  Public/Script/            ← エンジンから見える口(ScriptRuntime)
    scriptbackend.h         IScriptBackend, CreateScriptBackend()
    scriptvalue.h           Slot, ScriptRef, MethodId
    nativeregistry.h        RegisterNative(), NativeFn, ScriptContext
    handletable.h           ネイティブハンドル(番号+世代)と遅延破棄
  Private/Script/           ← 両構成共通の実装
    nativeregistry.cpp, handletable.cpp, nativebindings.cpp(Sphere_Create など)
  Public/GamePlay/scriptgameplay.h   InGamePlay を継承し C# のゲームを動かす
  Private/GamePlay/scriptgameplay.cpp
  Private/ScriptVM/         ← Debug だけビルドする
    bytecode.h              命令番号と .mvm の形式(ILConverter と共通の定義)
    loader.cpp/.h           .mvm を読み TypeInfo / MethodInfo を作る
    interpreter.cpp/.h      実行ループ、フレーム、例外の巻き戻し
    gcheap.cpp/.h           確保、マーク&スイープ、GC ハンドル表
    intrinsics.cpp          MathF / Console などの組み込み
    vmbackend.cpp           IScriptBackend の VM 実装
  Private/ScriptAOT/        ← Release だけビルドする
    aotbackend.cpp          IScriptBackend の AOT 実装(生成コードを呼ぶ)
    aotruntime.cpp/.h       生成コードが使う GC 確保・null 検査など
Generated/                  ← 今と同じ(Release 用の生成 C++)
Tools/ILConverter/
  Frontend/                 ILReader, TypeLayout, IrBuilder(今の MethodTranslator の解析部分)
  Ir/                       型付きレジスタ形式の中間表現
  Backends/CppBackend.cs    今の C++ 出力
  Backends/BytecodeBackend.cs  .mvm 出力
Tests/
  ScriptConformance/        C# のテスト用アセンブリ(小さなテストメソッドの集まり)
  ScriptRunner/             同じテストを VM / AOT で動かして結果を出す C++ の exe
```

`bytecode.h` の命令番号は、ILConverter が C# の enum としても書き出す(もしくは両方を同じ表から生成する)。番号のずれを防ぐため。

### 8.2 進め方(マイルストーン)

| 段階 | 作るもの | 完了の条件 |
| --- | --- | --- |
| M0 土台 | ILConverter を フロントエンド / IR / C++ バックエンドに分ける。型レイアウトの計算を独立させる | `GameContent.gen.*` の出力が分割前と一字一句同じ |
| M1 最小 VM | バイトコードバックエンド、ローダー、インタプリタ(数値・フィールド・呼び出し・分岐・static・MathF)。Player は C++ 側で確保して渡す | Player を2000フレーム動かし、.NET 実行・AOT・VM の3つがビットまで一致。Hello World が VM で出る |
| M2 エンジンと接続 | ScriptRuntime(IScriptBackend、ネイティブ登録表、ハンドル表)、`ScriptGamePlay`、vcxproj の Debug=VM / Release=AOT 切り替えと ILConverter の自動実行 | ゲーム中の Player の動きを C# が担い、Debug と Release で同じ動きをする。C# だけ直した時に Debug で C++ の再コンパイルが走らない |
| M3 オブジェクトと GC | `new`、継承、virtual、interface、キャスト、GC ヒープ、GC ハンドル表。AOT 側にもオブジェクトヘッダと GC を入れる | C# で Sphere を作って破棄できる。GC ストレスモードで1万フレーム落ちない。不要になったオブジェクトの分だけ使用量が戻る |
| M4 値と文字列 | struct、`ref`/`out`、配列、string、box | `Vector3` を使ったゲームコードと、文字列のログ出力が両構成で動く |
| M5 例外・デリゲート・ジェネリック | try/catch/finally、ラムダ、自作のジェネリック型 | テスト集の例外・デリゲート系が全て一致 |
| M6 使い勝手 | 例外時の C# の行番号付きスタックトレース(PDB)、.mvm のホットリロード、簡易プロファイラ、.lib 分割 | ゲームを止めずに C# の変更を反映できる |

M1 と M2 で「一通りつながった状態」を先に作り、その後は機能を足すたびに VM と AOT を同時に対応させる。

### 8.3 テスト方針

- **3者比較(中心)**: `Tests/ScriptConformance` の各テストメソッドを (1) 本物の .NET、(2) VM、(3) AOT で実行し、戻り値や出力を比べる。float はビット単位で比べる(Player を2000フレーム比べた今回のやり方を一般化する)
- **命令ごとの小テスト**: 整数の溢れ、符号なし比較、NaN との比較、float→int の範囲外、シフト量など、ずれやすい所を個別に置く
- **GC**: ストレスモード(確保のたびに回収)でテスト集を全て回す。循環参照、深いリスト、static からだけ辿れる物、ネイティブが保持中の物を確認する
- **.mvm の検査**: ローダーがレジスタ番号・分岐先・表の番号が範囲内かを読み込み時に確かめる(壊れたファイルで落ちない)
- **実機**: Debug と Release の両方でゲームを起動し、同じ入力を与えてプレイヤーの座標が一致することを見る
- テストはコマンドラインから一括で実行できるようにし、後で CI に載せられる形にする

## 9. リスクと未決事項

### 9.1 リスク

| リスク | 影響 | 対策 |
| --- | --- | --- |
| VM と AOT の挙動がずれる | Debug で直したのに Release で壊れる | 解析を ILConverter の1か所に集め、両方を同じテスト集で毎回比べる |
| C++ 側が C# のオブジェクトを生ポインタで持つ | GC 後に壊れたメモリを読む | `ScriptRef`(GC ハンドル)以外で持たないルール、GC ストレスモード、解放領域の 0xDD 埋め |
| 実行速度 | ネイティブのおよそ 1/10 〜 1/50(一般的なインタプリタの目安)。ロジックが重くなると Debug が 60fps を割る | レジスタ型と型付き命令、重い計算はネイティブ関数に出す、速度が欲しい時は Development 構成(最適化 + VM)を使う |
| 標準ライブラリへの依存が膨らむ | `Console.WriteLine($"...")` のような一行で string の書式化一式が必要になる | 許可した API だけを組み込みにし、それ以外はビルド時にエラーにする(Q2) |
| C# コンパイラの出す IL の形が版で変わる | 新しい C# で変換が止まる | .NET SDK の版を `global.json` で固定し、テスト集で検知する |
| mimalloc 3.x のヒープ API | 専用ヒープやブロック走査の使い方が 2.x と違う可能性 | M3 の頭で公式ドキュメントを確認し、だめなら「全オブジェクトの一覧 + `memsys::Malloc`」で作る |
| MSVC に computed goto がない | 実行ループの分岐が少し遅い | まず switch。計測してから関数ポインタ表や命令の融合を検討する |

### 9.2 ゆうきさんに決めてほしいこと

**Q1. VM の命令をどこで作るか**

- A(推奨): ILConverter(C#)がビルド時に `.mvm` を書き出し、VM は読むだけ。解析が1か所で、VM も小さい
- B: VM(C++)が DLL を直接読み、初回呼び出し時に変換。変換ツールを通さずに済むが、メタデータ読み取りと解析が C# と C++ で二重になる

**Q2. 標準ライブラリ(BCL)の扱い**

- A(推奨、当面): 許可したメソッドだけを組み込みに置き換え、`List<T>` などは GameContent の中に自作する
- B: Marionette 専用の小さな標準ライブラリ(C# で書いた `System.*` の一部)を用意し、それも変換対象にする。M5 以降に A から移るのが自然
- C(非推奨): 本物の System.Private.CoreLib を解釈する。規模が桁違いになる

**Q3. vcxproj の分け方**

- A(推奨): M2 までは `Marionette.vcxproj` の中で `Condition` で切り替え、M6 で Engine / ScriptRuntime / ScriptVM / ScriptAOT の .lib に分ける
- B: 最初から .lib に分ける。構成はきれいだが、今のエンジンコードを Engine.lib に切り出す作業が先に必要

**Q4. ビルド構成**

- A(推奨): Debug(VM) / Development(最適化 + VM) / Release(AOT) の3構成。Development は M2 で足す
- B: Debug(VM) / Release(AOT) の2構成のまま

**Q5. GC を走らせるタイミング**

- A(推奨): 基本はフレーム末。確保量が限界を超えた時だけその場でも回す
- B: フレーム末だけ。引っかかりは無いが、1フレームに大量に確保するとメモリが膨らむ

**Q6. Release(AOT)側の例外の実装**

- A(推奨): 生成 C++ でも C++ の例外は使わず、呼び出しの後に「例外中か」を確かめるコードを出す。VM と仕組みが揃い、エンジンを `/EHsc` なしでビルドする道も残る
- B: C++ の `throw` / `try` に置き換える。生成コードは素直だが、ネイティブ関数をまたぐ時の扱いが VM と変わる

特に指定がなければ、全て推奨案で M0 から進める。
