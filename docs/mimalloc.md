# mimalloc を Visual Studio のプロジェクトに導入する手順

Marionette に mimalloc を組み込んだ時の手順と設定です。ほかの Visual Studio（MSBuild / .vcxproj）のプロジェクトでも同じ手順で組み込めるように書いています。

関係するファイルは次のとおりです。

| ファイル | 役割 |
|---|---|
| `ThirdParty/mimalloc/` | mimalloc のソース（上流からそのまま写したもの） |
| `ThirdParty/mimalloc/VERSION.txt` | 同梱した版とコミット |
| `Marionette.vcxproj` | インクルードパス・`static.c` のコンパイル設定・`/Zc:__cplusplus` |
| `heapsys.h` / `heapsys.cpp` | 汎用ヒープ（mimalloc を包むアロケータ層）と、グローバルな new/delete の置き換え |
| `memsys.h` / `memsys.cpp` | アリーナ・プール。下回りに heapsys（mimalloc）を使う |

---

## 1. 前提と方針

### 前提

- Visual Studio 2026（プラットフォームツールセット `v145`）
- x64 のみ（Marionette は GameInput が 64bit 専用のため、構成は x64 Debug / Release の2つ）
- C++20（`<LanguageStandard>stdcpp20</LanguageStandard>`）、`/permissive-`（`ConformanceMode=true`）
- ソースは UTF-8 で、`/utf-8` を付けている
- CRT は既定の動的リンク（`/MD`・`/MDd`）

### vcpkg を使わず、ソースを同梱した理由

- **依存を増やさないため:** Marionette は以前のコミットで freeglut と vcpkg を外し、Win32 と WGL だけで動くようにしました。mimalloc のためだけに vcpkg を戻すのは避けました。
- **DLL を要らなくするため:** vcpkg の `x64-windows` トリプレットだと mimalloc は DLL になり、exe の隣に配る必要があります。ソースを同梱して `src/static.c` を1つコンパイルすれば、exe に静的リンクされて DLL は要りません。
- **ビルド時にネットワークが要らないため:** 版をリポジトリの中で固定でき、ソースを取得した後はオフラインでもビルドできます。

---

## 2. mimalloc のソースを取得して配置する

1. 上流のリポジトリから、使いたい版のタグを取得します。リリース直後の版は避け、出てから少し経った版を選びます。Marionette では、作業時点で1か月ほど前に出ていた **v3.6.1** を使いました。

   ```bash
   git clone --depth 1 --branch v3.6.1 https://github.com/microsoft/mimalloc.git mimalloc-src
   git -C mimalloc-src rev-parse HEAD   # コミットを控える
   ```

2. 次の3つだけを `ThirdParty/mimalloc/` にそのまま写します。中身には手を加えません。
   - `include/`（`mimalloc.h`、`mimalloc-new-delete.h`、`mimalloc-stats.h`、`mimalloc/` 以下など）
   - `src/`（`static.c` と、そこから `#include` される `.c` 一式）
   - `LICENSE`（MIT ライセンス。配布物に含める）

   `bin/`（`mimalloc-redirect.dll` など）、`test/`、`ide/`、`cmake/` は要りません。なお、Marionette の `.gitignore` は `*.dll`・`*.lib` を除外しています。

3. `ThirdParty/mimalloc/VERSION.txt` に、版・コミット・入れ方を書いておきます。Marionette では次の内容です。

   ```text
   mimalloc v3.6.1 (https://github.com/microsoft/mimalloc, commit 56dc5eb80145f9a3ba7ca23d47c6a248b9d8586c)

   上流のリポジトリから include/・src/・LICENSE だけをそのまま写したもの（手を加えていない）。
   src/static.c を Marionette.vcxproj で C++17 としてコンパイルし、静的リンクする。
   使い方は ../../heapsys.h を参照。版を上げる時は同じ3つを入れ替え、このファイルの版とコミットを書き換える。
   ```

---

## 3. .vcxproj の設定

### 3-1. 全体の設定（インクルードパスと `/Zc:__cplusplus`）

条件の付かない `ItemDefinitionGroup` の `ClCompile` に、次を足します。条件が付いていないので全構成に効き、後で足す `static.c` にもかかります。

```xml
<ItemDefinitionGroup>
  <ClCompile>
    ...
    <LanguageStandard>stdcpp20</LanguageStandard>
    <!-- ソースも文字列リテラルも UTF-8。__cplusplus を正しい値にする（mimalloc-new-delete.h の aligned 版が有効になる） -->
    <AdditionalOptions>/utf-8 /Zc:__cplusplus %(AdditionalOptions)</AdditionalOptions>
    <!-- mimalloc（ThirdParty/mimalloc を静的リンク。heapsys.h 参照） -->
    <AdditionalIncludeDirectories>$(MSBuildProjectDirectory)\ThirdParty\mimalloc\include;%(AdditionalIncludeDirectories)</AdditionalIncludeDirectories>
    ...
  </ClCompile>
</ItemDefinitionGroup>
```

#### `/Zc:__cplusplus` が必要な理由

MSVC は `/Zc:__cplusplus` を付けないと、`/std:c++20` でも `__cplusplus` を `199711L` にします。`mimalloc-new-delete.h` は、aligned 版の new/delete（`std::align_val_t` を取るもの）を次の `#if` で囲んでいます。

```cpp
#if (__cplusplus > 201402L && defined(__cpp_aligned_new))   // 50行目（v3.6.1）
  ... aligned 版の operator new / delete（52〜62行目）...
#endif
```

`/Zc:__cplusplus` がないとこの条件が偽になり、aligned 版は定義されません。その結果、`alignas(32)` を超える型の `new` / `delete` は CRT の aligned 確保（`_aligned_malloc` 系）のまま動きます。確保と解放の組は揃うので壊れはしませんが、mimalloc は使われません。Marionette も最初はこの状態で、後から気づいて直しました。

確認方法：プロジェクトと同じオプションで、次を `cl /EP /std:c++20 /permissive- [/Zc:__cplusplus]` にかけ、`__cplusplus` の値を見ます。

```cpp
CPLUS __cplusplus
```

### 3-2. 本体は `src/static.c` 1つだけをコンパイルする

mimalloc の `src/static.c` は、ほかの `.c` を全部 `#include` してまとめる「単一翻訳単位」のファイルです。ソースに足すのはこの1つだけで、`src/` のほかの `.c` は足しません（足すとシンボルが重複します）。

```xml
<ItemGroup>
  ...
  <!-- mimalloc 本体。上流の VS プロジェクトに合わせて C++ としてコンパイルする。
       C++20 だと mi_likely の [[likely]] が三項演算子の中で構文エラーになるため C++17 にする -->
  <ClCompile Include="ThirdParty\mimalloc\src\static.c">
    <CompileAs>CompileAsCpp</CompileAs>
    <LanguageStandard>stdcpp17</LanguageStandard>
    <SDLCheck>false</SDLCheck>
    <ConformanceMode>false</ConformanceMode>
    <ObjectFileName>$(IntDir)mimalloc\</ObjectFileName>
  </ClCompile>
</ItemGroup>
```

各設定の理由は次のとおりです。

| 設定 | 理由 |
|---|---|
| `CompileAs=CompileAsCpp` | 上流の Visual Studio 用プロジェクト（`ide/vs2022/mimalloc-lib.vcxproj`）も C++ としてコンパイルしているため、それに合わせる |
| `LanguageStandard=stdcpp17` | 下の「C++17 にする理由」を参照 |
| `SDLCheck=false` / `ConformanceMode=false` | 第三者のソースに、プロジェクトの厳しめの検査をかけないため |
| `ObjectFileName=$(IntDir)mimalloc\` | `.obj` を別のフォルダーに出し、プロジェクト側のファイル名との衝突を防ぐ |

#### `static.c` を C++17 にする理由（`[[likely]]` 問題）

`include/mimalloc/decl.h` は、C++20 の時に次の定義を選びます。

```cpp
#elif (defined(__cplusplus) && (__cplusplus >= 202002L)) || (defined(_MSVC_LANG) && _MSVC_LANG >= 202002L)
#define mi_likely(x)            (x) [[likely]]
```

`src/prim/os.c` の43行目で、これが三項演算子の中で使われています（`return (mi_likely(config->page_size != 0) ? ... : ...);`）。MSVC はここを `error C2059: 構文エラー: 'attribute specifier'` にします。

同梱したソースには手を入れず、`static.c` だけを C++17 でコンパイルして避けました。プロジェクト本体は C++20 のままです。`static.c` の個別設定にも `/Zc:__cplusplus` はかかりますが、C++17 では `__cplusplus` が `201703L` になるだけなので、`mi_likely` の分岐には影響しません。

### 3-3. Visual Studio での見え方（任意）

`.vcxproj.filters` に `ThirdParty` というフィルターを作り、`static.c` をそこに入れました。ビルドには影響しません。

---

## 4. グローバルな new / delete を置き換える

`heapsys.cpp`（1つの翻訳単位）でだけ、次のように include します。

```cpp
#include <mimalloc.h>
#include <mimalloc-stats.h>

// グローバルな operator new / delete を全て mimalloc に置き換える。
// 定義が重複しないよう、このファイル（1つの翻訳単位）だけで include する。
#include <mimalloc-new-delete.h>
```

`mimalloc-new-delete.h` は、置き換え用の `operator new` / `operator delete` の**定義**を含んでいます。2つ以上の `.cpp` で include すると、リンク時に定義が重複します。

`/Zc:__cplusplus` を付けた状態で有効になる20種類は、次のとおりです（行番号は v3.6.1）。

| 行 | 定義 | 呼ぶ関数 |
|---|---|---|
| 34 / 35 | `delete(void*)` / `delete[](void*)` | `mi_free` |
| 37 / 38 | `delete` / `delete[]`（`nothrow_t`） | `mi_free` |
| 40 / 41 | `new(size_t)` / `new[](size_t)` | `mi_new` |
| 43 / 44 | `new` / `new[]`（`nothrow_t`） | `mi_new_nothrow` |
| 47 / 48 | `delete` / `delete[]`（`size_t`） | `mi_free_size` |
| 52 / 53 | `delete` / `delete[]`（`align_val_t`） | `mi_free_aligned` |
| 54 / 55 | `delete` / `delete[]`（`size_t, align_val_t`） | `mi_free_size_aligned` |
| 56 / 57 | `delete` / `delete[]`（`align_val_t, nothrow_t`） | `mi_free_aligned` |
| 59 / 60 | `new` / `new[]`（`align_val_t`） | `mi_new_aligned` |
| 61 / 62 | `new` / `new[]`（`align_val_t, nothrow_t`） | `mi_new_aligned_nothrow` |

- 47〜48行目は `#if (__cplusplus >= 201402L || _MSC_VER >= 1916)` の中にあります。`_MSC_VER` の条件があるので、`/Zc:__cplusplus` がなくても有効です。
- 52〜62行目は、`/Zc:__cplusplus` がないと無効になります（3-1 を参照）。

### CRT の malloc / free は置き換わらない

- 静的リンクした mimalloc は、`malloc` / `free` / `realloc` などの CRT の関数を置き換えません。CRT の DLL（ucrtbase.dll）の中の呼び出しまで差し替えるには、mimalloc を DLL としてリンクしたうえで、`mimalloc-redirect.dll` をプロセスに読み込ませる仕組みが要ります。
- Marionette ではそこまでせず、C 形式の確保は `memsys::Malloc` などの heapsys の関数を使う、と決めました。既存コードの `malloc` 直呼び（`ezUtil.cpp` の1箇所）も置き換えています。
- `new` / `delete` が mimalloc を使うので、STL コンテナも既定のアロケータのまま mimalloc から確保されます。
- `strdup` など、CRT が中で `malloc` するものは CRT のヒープのままです。その戻り値は `free` で解放し、`memsys::Free` に渡さないでください。

---

## 5. アロケータ層 heapsys

`heapsys.h` は mimalloc の名前を外に出さない、薄い層です。名前空間は `memsys` です。

```cpp
namespace memsys {
    void *Malloc( std::size_t size );
    void *Calloc( std::size_t count, std::size_t size );  // 0 で埋める。count * size のあふれは nullptr
    void *Realloc( void *p, std::size_t newSize );        // 失敗した時は p をそのまま残して nullptr
    void Free( void *p );                                 // nullptr は何もしない

    // align は2のべき乗。ここで確保したものも Free で解放する
    void *MallocAligned( std::size_t size, std::size_t align );
    void *ReallocAligned( void *p, std::size_t newSize, std::size_t align );
    void *CallocAligned( std::size_t count, std::size_t size, std::size_t align ); // 0 で埋める

    std::size_t UsableSize( const void *p );  // 実際に使える大きさ（要求以上）
    int HeapVersion();                        // mimalloc の版（例: 30601 → 3.6.1）
    void PrintHeapStats();                    // 版・確保量・プロセスのコミット量を標準出力に出す

    template<class T> struct HeapAllocator;   // STL コンテナ用
}
```

- 対応する mimalloc の関数は `mi_malloc` / `mi_calloc` / `mi_realloc` / `mi_free` / `mi_malloc_aligned` / `mi_realloc_aligned` / `mi_calloc_aligned` / `mi_usable_size` / `mi_version` です。
- どれも失敗すると `nullptr` を返し、例外は投げません。
- mimalloc の `mi_free` は aligned 確保も解放できるので、`FreeAligned` はありません。

### 使い方の例

```cpp
#include "heapsys.h"

// C 形式の確保
auto *pixels = static_cast<unsigned char *>( memsys::Malloc( width * height * 4 ) );
...
memsys::Free( pixels );

// 境界を指定した確保（SIMD 用など）
float *v = static_cast<float *>( memsys::MallocAligned( 1024 * sizeof( float ), 64 ) );
memsys::Free( v );

// STL コンテナ（既定のアロケータでも new 経由で mimalloc になるが、型で明示したい時）
std::vector<int, memsys::HeapAllocator<int>> values;
values.push_back( 42 );
```

`HeapAllocator<T>` の動きは次のとおりです。

- `alignof(T)` が `alignof(std::max_align_t)` を超える型は `MallocAligned` で、それ以外は `Malloc` で確保します。
- 確保に失敗すると `std::bad_alloc` を投げ、要素数のあふれには `std::bad_array_new_length` を投げます。
- 状態を持たないので、インスタンス同士は常に等しくなります。

`heapsys.h` は Windows.h より後に include されることがあります。そのため `std::numeric_limits<...>::max` は `( std::numeric_limits<std::size_t>::max )()` と括弧で囲み、`max` マクロとの衝突を避けています。

---

## 6. memsys のアリーナとプールを mimalloc の上に載せる

もともとの memsys は、起動時に `VirtualAlloc( MEM_RESERVE )` で 1 GiB のアドレス空間を予約し、使った分だけ `MEM_COMMIT` するアリーナでした。これを heapsys（mimalloc）の上に載せ替えました。公開 API（`Allocate` / `Mark` / `ResetTo` / `New` / `NewArray` / `Pool` / `ObjectPool`）の意味は変えていません。

### 予約してから少しずつコミットする使い方はできない

mimalloc は、確保した領域を必ず使える状態（Windows ではコミット済み）で返します。そのため、1 GiB を1回で確保すると、その場で 1 GiB がコミットされてしまいます。「アドレス空間だけ予約して、後から少しずつコミットする」使い方はできません。

### 塊（チャンク）方式

そこで各アリーナは、必要になった時だけ mimalloc から塊を確保して足す形にしました。

```text
  frame      : [塊 16 MiB]                              … 起動時に1塊で確保
  pool       : [塊 1 MiB] → [塊 1 MiB] → ...            … 上限 poolSize まで、commitStep 単位で足す
  persistent : [塊 64 MiB] → [塊 1 MiB] → ...           … initialCommit を起動時に確保し、以降は同じく足す
```

- **塊の構造:** 各塊の先頭 64 バイトに管理情報（`struct alignas( 64 ) Chunk { next, size, start }`）を置き、つないで連結リストにします。塊は `memsys::CallocAligned( 1, total, 64 )` で確保します。
- **塊の大きさ:** `commitStep`（要求がそれより大きければその分）で、管理情報を含みます。上限の近くでは、残り全部を1つの塊にします。mimalloc が切り上げて渡した分（`UsableSize`）も、上限を超えない範囲で使います。
- **中身は 0:** 確保したての中身は 0 です。従来の、コミットしたばかりのページと同じです。
- **上限:** 各アリーナの上限は、従来の予約量（`Config::reserveSize` の配分）のままです。上限を超える要求は `nullptr` になります。
- **アドレスの連続性:** 塊どうしのアドレスは連続しません。ただし1回の `Allocate` で返す領域は、必ず1つの塊に収まります。今の塊に入らない時は、残りを捨てて次の塊に移ります。
- **アライメント:** 塊の先頭の位置ではなく実際のアドレスで揃えるので、64 バイトを超える境界も扱えます。

### Mark / ResetTo

- `Mark()` が返す位置は、塊を並べた「通しの位置」です（塊の管理情報や、使い残した末尾も含みます）。
- `ResetTo( mark )` は、`mark` を含む塊を今の塊に戻します。それより後ろの塊は**解放せず**、次の確保で使い回します。毎フレーム `Reset` するフレーム領域でも、mimalloc とのやり取りは起きません。
- 戻した後に、次の塊に入らない大きな要求が来た場合は、その先の塊を返して、入る大きさの塊を作り直します。
- Debug では、捨てた範囲を従来どおり `0xDD` で埋めます。
- 塊は `Arena::Release()`（`memsys::Shutdown()` から呼ばれる）で、すべて mimalloc に返します。

### API の変化

- `Arena::Init( name, reserveSize, initialCommit, commitStep )` から、`base` 引数をなくしました。
- `Arena::Release()` と `Arena::ChunkCount()` を足しました。`Arena` はコピー禁止にしました。
- `Pool` / `ObjectPool<T>` は、アリーナから枠を1回で切り出すので変わりません。そのまま mimalloc の上に乗ります。

---

## 7. 動作確認の方法

### 起動ログ

`memsys::PrintStats()` は、起動時と終了時に `heapsys::PrintHeapStats()` も呼びます。

```text
memsys: limit 1024 MiB, allocated from mimalloc 81920 KiB
memsys:   frame      used 0 KiB (peak 0 KiB) / from mimalloc 16384 KiB in 1 chunks / limit 16384 KiB
memsys:   pool       used 0 KiB (peak 0 KiB) / from mimalloc 0 KiB in 0 chunks / limit 65536 KiB
memsys:   persistent used 0 KiB (peak 0 KiB) / from mimalloc 65536 KiB in 1 chunks / limit 966656 KiB
heapsys: mimalloc 3.6.1 allocated 81920 KiB (peak 81920 KiB), process commit 126884 KiB (peak 126884 KiB)
```

- `heapsys: mimalloc 3.6.1` が出ていれば、mimalloc がリンクされて動いています。
- `allocated` は `mi_stats_get` の値で、memsys の塊も含みます。Release では、memsys の `allocated from mimalloc` の値とちょうど一致します。Debug では、mimalloc のデバッグ用パディングの分（数 MiB）多く出ます。

### `MIMALLOC_SHOW_STATS=1`

環境変数 `MIMALLOC_SHOW_STATS=1` を付けて起動すると、終了時に mimalloc の統計が標準エラー出力に出ます（PowerShell では `$env:MIMALLOC_SHOW_STATS = '1'`）。Marionette の Release では、次のように出ます。

```text
  bin H   73  :    81.0 MiB    81.0 MiB     0                       3        ok
  allocated   :    81.0 MiB    81.0 MiB     0
```

- `bin H` は大きなブロックの行で、memsys の塊3つ（frame・persistent・pool）です。
- 小さなビン（`bin S`）は、new/delete 経由の確保です。

8章に書くとおり、この設定は終了時に落ちることがあるので、確認の時だけ使ってください。

### aligned new/delete が mimalloc を通るか

一時的なテストで確かめます（リポジトリには入れません）。プロジェクトと同じオプション（`/std:c++20 /permissive- /utf-8 /Zc:__cplusplus`）で `heapsys.cpp` と一緒にビルドし、mimalloc の `static.obj` とリンクします。

```cpp
#include <mimalloc.h>
struct alignas(64) A64 { char b[64]; };
A64 *a = new A64;
bool inMimalloc = mi_is_in_heap_region( a );   // /Zc:__cplusplus ありなら true、なしなら false
delete a;
```

Marionette では、`alignas(64)` と `alignas(256)` の型を `new`・`new[]`・nothrow で確保し、`operator new( 1000, std::align_val_t{ 128 } )` も呼びました。`/Zc:__cplusplus` ありでは6件すべてが `true` になり、なしではすべて `false` でした。

ビルド済みの `.obj` に定義があるかは、次で確かめられます（Debug。Release は LTCG なので見えません）。

```powershell
dumpbin /symbols obj\x64\Debug\heapsys.obj | Select-String 'align_val_t' | Where-Object { $_ -notmatch 'UNDEF' }
```

### DLL に依存していないか

```powershell
dumpbin /dependents bin\x64\Release\Marionette.exe
```

一覧に mimalloc の DLL（`mimalloc.dll`・`mimalloc-redirect.dll`）が無ければ、静的リンクできています。exe の隣にコピーする DLL もありません。

---

## 8. 注意点・既知の問題・更新手順

### 注意点

- `mimalloc-new-delete.h` は、必ず1つの翻訳単位でだけ include します。
- `/Zc:__cplusplus` を外すと、aligned 版の new/delete が黙って CRT に戻ります。エラーも警告も出ません。
- CRT の `malloc` で確保したものを `memsys::Free` に渡したり、その逆をしたりしないでください。
- mimalloc の起動・終了処理は、TLS コールバックと `atexit` で自動的に動きます（`src/prim/windows/prim.c`）。`main` の前後で `new` しても大丈夫です。ただし `memsys::Shutdown()` は `main` の中で呼び、アリーナの塊を返してから終わってください。

### 既知の問題（原因は未特定、再現していない）

動作確認のため約35回起動したうち、2回プロセスが落ちました。どちらも Release で、`MIMALLOC_SHOW_STATS=1` を付けて、出力をファイルにリダイレクトしていた時です。

1. **`gameinputredist.dll` の中でのアクセス違反（0xC0000005）**
   - 落ちたのは GameInput のワーカースレッドで、そのスタックに Marionette や mimalloc のコードはありませんでした。
   - メインスレッドは終了処理（`main.cpp` の `gamePool.DestroyAll()` 付近）にいたようです。
   - GameInput の終了処理と、そのスレッドとの競合だと推測しています（確かめてはいません）。
2. **mimalloc の `mi_process_unwind_once`（`src/heap/process.c:674`）の中でのアクセス違反**
   - `MIMALLOC_SHOW_STATS` を付けた時だけ動く、終了時の統計出力（`mi_subproc_stats_print_out`）の中です。
   - 上流のソースのコメントにも、解放済みの thread_locals に触る可能性があると書かれています。
   - 普段の起動（統計を出さない時）は、このコードを通りません。

変更前（`/Zc:__cplusplus` なし）と変更後のビルドを同じ条件で20回ずつ起動したところ、どちらも0回で再現していません。クラッシュダンプは `%LOCALAPPDATA%\CrashDumps\Marionette.exe.*.dmp` に残っています。調べる時は、Release の PDB と一緒に WinDbg で開いてください。

### mimalloc の版を上げる手順

1. 新しい版のタグを取得し、`ThirdParty/mimalloc/` の `include/`・`src/`・`LICENSE` を丸ごと入れ替えます。古いファイルが残らないよう、先に3つとも消してから写します。
2. `ThirdParty/mimalloc/VERSION.txt` の版とコミットを書き換えます。
3. x64 Debug / Release をリビルドし、エラーが無いこと、警告が増えていないことを確かめます。特に次を見ます。
   - `static.c` が C++17 でまだ通るか（`decl.h` の `mi_likely` の定義が変わっていないか）
   - `mimalloc-new-delete.h` の `#if` の条件と、定義されている new/delete の種類が変わっていないか
   - `mimalloc-stats.h` の `mi_stats_t` が変わっていないか（`heapsys.cpp` は `mi_stats_init` と `mi_stats_get` を使っています）
4. 7章の方法で動作を確かめます（起動ログの版、`MIMALLOC_SHOW_STATS`、aligned 版のテスト、`dumpbin /dependents`）。
