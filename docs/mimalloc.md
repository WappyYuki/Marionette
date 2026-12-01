# mimalloc を Visual Studio のプロジェクトに導入する手順（vcpkg 方式）

Marionette に mimalloc を **vcpkg のマニフェストモード**で組み込んだ時の手順と設定です。ほかの Visual Studio（MSBuild / .vcxproj）のプロジェクトでも同じ手順で組み込めるように書いています。

関係するファイルは次のとおりです。

| ファイル | 役割 |
|---|---|
| `vcpkg.json` | 使うパッケージ（mimalloc）と、ポートの版を固定する `builtin-baseline` |
| `Marionette.vcxproj` | vcpkg の有効化・トリプレット・`/Zc:__cplusplus` |
| `heapsys.h` / `heapsys.cpp` | 汎用ヒープ（mimalloc を包むアロケータ層）と、グローバルな new/delete の置き換え |
| `memsys.h` / `memsys.cpp` | アリーナ・プール。下回りに heapsys（mimalloc）を使う |
| `vcpkg_installed/`（生成物・`.gitignore` 済み） | ビルド時に vcpkg が入れた mimalloc のヘッダーと .lib |

---

## 1. 前提と方針

### 前提

- Visual Studio 2026（プラットフォームツールセット `v145`）と、**VS に同梱の vcpkg**（`<VS のインストール先>\VC\vcpkg\vcpkg.exe`）。Visual Studio Installer の「C++ によるデスクトップ開発」に含まれる「vcpkg パッケージ マネージャー」です。
- x64 のみ（Marionette は GameInput が 64bit 専用のため、構成は x64 Debug / Release の2つ）
- C++20（`<LanguageStandard>stdcpp20</LanguageStandard>`）、`/permissive-`（`ConformanceMode=true`）
- ソースは UTF-8 で、`/utf-8` を付けている
- CRT は既定の動的リンク（Debug は `/MDd`、Release は `/MD`）
- 初めてビルドする時はネットワークが要ります（vcpkg のレジストリと mimalloc のソースを取得するため）。2回目からは、vcpkg のキャッシュ（`%LOCALAPPDATA%\vcpkg`）と `vcpkg_installed/` が使われます。

### 組み込み方

- `vcpkg.json` に `mimalloc` を書き、ビルドの時に vcpkg が mimalloc をソースからビルドして `vcpkg_installed/` に入れます（マニフェストモード）。
- トリプレットは `x64-windows-static-md` を使います。mimalloc は**静的ライブラリ**としてリンクされ、CRT は `/MD` のままです。exe の隣に配る DLL はありません。
- インクルードパスとリンクするライブラリは、vcpkg の MSBuild 連携が自動で足します。

### これまでの経緯

1. **以前の vcpkg（ecf0c88 で外した）:** Marionette はもともと vcpkg で freeglut を入れていました。ecf0c88 でウィンドウを Win32 と WGL で作るようにして freeglut が要らなくなったため、そのとき vcpkg も外しました。vcpkg そのものに問題があったわけではありません。今回は mimalloc のために、同じ形の設定で戻しています。
2. **mimalloc のソース同梱:** その後しばらくは、mimalloc のソースを `ThirdParty/mimalloc/` に同梱していました。最初は `src/static.c` を直接コンパイルし、次に専用の静的ライブラリのプロジェクトでビルドしていました。
3. **vcpkg 方式（今）:** ソース同梱をやめて vcpkg 方式にしました。理由は次のとおりです。
   - サードパーティのソースやビルド設定（ソースの一覧、C++17 にする回避策など）を、リポジトリで持たなくてよくなります。
   - 版は `builtin-baseline` で固定されます。上げる時は、その1行を変えるだけで済みます。
   - mimalloc の上流と同じ CMake のビルド（vcpkg のポート）が使われます。

---

## 2. vcpkg.json を作る

プロジェクトのルート（`.vcxproj` と同じフォルダー）に `vcpkg.json` を置きます。

```json
{
  "name": "marionette",
  "version-string": "0.1.0",
  "dependencies": [
    "mimalloc"
  ],
  "builtin-baseline": "4702e381dbbd9b54d3f7e1eb565cd8981c1814cd"
}
```

- **`builtin-baseline`:** ポートの版を決める、[microsoft/vcpkg](https://github.com/microsoft/vcpkg) のコミットです。これで固定しないと、ビルドする時期や環境によって入る版が変わります。Marionette では、作業時点で2週間ほど前（2026-11-14）の master のコミットを選びました。この時点の mimalloc のポートは **3.6.1** です。
- **フィーチャー:** 何も付けません。mimalloc のポートには、`override` と `secure` の2つのフィーチャーがあります。
  - `override` は CRT の `malloc` / `free` まで置き換えるものです。Windows では DLL（`mimalloc-override.dll` と `mimalloc-redirect.dll`）が前提で、静的リンクのトリプレットでは使えません（ポートの `supports` が `!windows | !static`）。
  - `secure` はガードページなどの安全策を全部入れるもので、遅くなるので付けていません。
- **`vcpkg-configuration.json`:** 既定のレジストリだけを使うので要りません。

ポートの中身（版・パッチ・CMake のオプション）は、`https://github.com/microsoft/vcpkg/tree/<baseline>/ports/mimalloc` で確かめられます。3.6.1 のポートでは、次のようになっています。

- CMake のオプションは `-DMI_USE_CXX=ON -DMI_BUILD_TESTS=OFF -DMI_BUILD_STATIC=<静的なら ON>` です。
- Debug は `-DMI_DEBUG=FULL`、Release は `-DMI_DEBUG=OFF` です（7章の注意を参照）。
- インストールされるのは、`mimalloc.h`・`mimalloc-new-delete.h`・`mimalloc-override.h`・`mimalloc-stats.h`・`mimalloc-profile.h` と、静的ライブラリ（Release は `lib\mimalloc.lib`、Debug は `debug\lib\mimalloc-debug.lib`）です。

---

## 3. プロジェクトの設定

### 3-1. vcpkg を有効にする（`Marionette.vcxproj`）

`PropertySheets` の `ImportGroup` の後、`UserMacros` の前に次を入れます。

```xml
<!-- mimalloc は vcpkg.json（マニフェストモード）で入れる。vcpkg integrate install 済みならその設定を、
     未設定なら VS 同梱の vcpkg を使う。トリプレットは「ライブラリは静的・CRT は /MD」の x64-windows-static-md -->
<PropertyGroup Label="Vcpkg">
  <VcpkgEnableManifest>true</VcpkgEnableManifest>
  <VcpkgTriplet>x64-windows-static-md</VcpkgTriplet>
  <_MarionetteVcpkgDir>$(VsInstallRoot)\VC\vcpkg\scripts\buildsystems\msbuild\</_MarionetteVcpkgDir>
  <_MarionetteImportVcpkg Condition="'$(VcpkgPropsImported)' != 'true' And Exists('$(_MarionetteVcpkgDir)vcpkg.props')">true</_MarionetteImportVcpkg>
</PropertyGroup>
<Import Project="$(_MarionetteVcpkgDir)vcpkg.props" Condition="'$(_MarionetteImportVcpkg)' == 'true'" />
<PropertyGroup Label="UserMacros" />
```

ファイルのいちばん最後（`ExtensionTargets` の後）に、targets を取り込みます。

```xml
  <ImportGroup Label="ExtensionTargets">
  </ImportGroup>
  <Import Project="$(_MarionetteVcpkgDir)vcpkg.targets" Condition="'$(_MarionetteImportVcpkg)' == 'true'" />
</Project>
```

`vcpkg.json` は、ソリューション エクスプローラーに出るように `None` 項目として足しておきます（ビルドには影響しません）。

```xml
<ItemGroup>
  <None Include="vcpkg.json" />
</ItemGroup>
```

それぞれの設定の意味は次のとおりです。

- **`VcpkgEnableManifest=true`:** マニフェストモードにします。ビルドの前に vcpkg が `vcpkg.json` を読み、足りないパッケージを `vcpkg_installed\<トリプレット>\` に入れます。
- **`VcpkgTriplet`:** トリプレットを指定します（3-2 を参照）。Debug / Release で同じものを使います（Debug 用のライブラリは同じトリプレットの `debug\lib` に入ります）。
- **`_MarionetteVcpkgDir` / `_MarionetteImportVcpkg`:**
  - `vcpkg integrate install` をしたマシンでは、vcpkg の props/targets がユーザー全体の設定から自動で取り込まれます（`VcpkgPropsImported` が true になります）。その場合は二重に取り込みません。
  - していないマシンでは、VS 同梱の vcpkg の props/targets を取り込みます。どちらのマシンでも、同じ `.vcxproj` でビルドできます。
- **インクルードパスとリンク:** vcpkg の targets が自動で足します。
  - インクルードパス：`vcpkg_installed\x64-windows-static-md\x64-windows-static-md\include`
  - リンク：`...\lib\*.lib`（Debug は `...\debug\lib\*.lib`）
  - `AdditionalIncludeDirectories` や `AdditionalDependencies` に、mimalloc を書く必要はありません。

`.gitignore` には `vcpkg_installed/` を入れておきます（Marionette は入れてあります）。

### 3-2. トリプレットに `x64-windows-static-md` を選ぶ理由

| トリプレット | mimalloc | CRT | 結果 |
|---|---|---|---|
| `x64-windows`（既定） | DLL | `/MD` | `mimalloc.dll` を exe の隣に配る必要がある。new/delete の置き換えは DLL 越しになる |
| `x64-windows-static` | 静的 | `/MT`（静的 CRT） | アプリは `/MD` なので CRT が合わない。合わせるにはアプリ側も `/MT` にする必要がある |
| **`x64-windows-static-md`** | **静的** | **`/MD`** | **アプリの CRT（`/MD`・`/MDd`）のまま、mimalloc だけを静的リンクできる** |

`x64-windows-static-md` は VS 同梱の vcpkg に入っています（`VC\vcpkg\triplets\x64-windows-static-md.cmake`：`VCPKG_CRT_LINKAGE dynamic`・`VCPKG_LIBRARY_LINKAGE static`）。

### 3-3. `/Zc:__cplusplus` を付ける（必須）

条件の付かない `ItemDefinitionGroup` の `ClCompile` に付けます。

```xml
<ItemDefinitionGroup>
  <ClCompile>
    ...
    <LanguageStandard>stdcpp20</LanguageStandard>
    <!-- ソースも文字列リテラルも UTF-8。__cplusplus を正しい値にする（mimalloc-new-delete.h の aligned 版が有効になる） -->
    <AdditionalOptions>/utf-8 /Zc:__cplusplus %(AdditionalOptions)</AdditionalOptions>
    ...
  </ClCompile>
</ItemDefinitionGroup>
```

MSVC は `/Zc:__cplusplus` を付けないと、`/std:c++20` でも `__cplusplus` を `199711L` にします。`mimalloc-new-delete.h` は、aligned 版の new/delete（`std::align_val_t` を取るもの）を次の `#if` で囲んでいます。

```cpp
#if (__cplusplus > 201402L && defined(__cpp_aligned_new))   // 50行目（v3.6.1）
  ... aligned 版の operator new / delete（52〜62行目）...
#endif
```

`/Zc:__cplusplus` がないとこの条件が偽になり、aligned 版は定義されません。その結果、`alignas(32)` を超える型の `new` / `delete` は CRT の aligned 確保（`_aligned_malloc` 系）のまま動きます。確保と解放の組は揃うので壊れはしませんが、mimalloc は使われません。エラーも警告も出ないので気づきにくい点です。

確認方法：プロジェクトと同じオプションで、次の1行を `cl /EP /std:c++20 /permissive- [/Zc:__cplusplus]` にかけ、`__cplusplus` の値を見ます。

```cpp
CPLUS __cplusplus
```

### 3-4. ビルド

- **Visual Studio:** そのままビルドします。初回のビルドでは、出力ウィンドウに `Installing vcpkg dependencies to ...\vcpkg_installed\x64-windows-static-md\` と出て、mimalloc のビルドが走ります（数十秒〜数分）。
- **コマンドライン:** MSBuild でも同じように動きます。ソリューションに mimalloc のためのプロジェクトはありません。

```powershell
msbuild Marionette.vcxproj -p:Configuration=Release -p:Platform=x64
msbuild Marionette.sln -t:Marionette -p:Configuration=Release -p:Platform=x64   # ソリューション経由で C++ だけ
```

- **作り直したい時:** `vcpkg_installed/` を消してからビルドすれば、vcpkg がもう一度入れ直します（vcpkg のバイナリキャッシュにあれば、すぐに終わります）。
- **heapsys.cpp の include:** `#include <mimalloc.h>`・`<mimalloc-stats.h>`・`<mimalloc-new-delete.h>` は、vcpkg が足したインクルードパスから見つかります。ソース側の変更は要りません。

### 3-5. 静的ライブラリでも起動・終了処理が動く理由

mimalloc の起動・終了処理は、mimalloc の `src/prim/windows/prim.c` の TLS コールバックで動きます。このファイルには `#pragma comment(linker, "/INCLUDE:_mi_tls_callback_pre")` などが書かれていて、.lib からリンクした時にもコールバックが外れないようになっています。アプリ側で何かを追加する必要はありません（8章の `MIMALLOC_SHOW_STATS` で、終了処理が動いていることを確かめられます）。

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

`mimalloc-new-delete.h` は、置き換え用の `operator new` / `operator delete` の**定義**を含んでいます。2つ以上の `.cpp` で include すると、リンク時に定義が重複します。このヘッダーはアプリ側の `.cpp` で include します（vcpkg の mimalloc.lib には new/delete の定義は入っていません）。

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
- 52〜62行目は、`/Zc:__cplusplus` がないと無効になります（3-3 を参照）。

### CRT の malloc / free は置き換わらない

- 静的リンクした mimalloc は、`malloc` / `free` / `realloc` などの CRT の関数を置き換えません。CRT の DLL（ucrtbase.dll）の中の呼び出しまで差し替えるには、mimalloc を DLL としてリンクしたうえで、`mimalloc-redirect.dll` をプロセスに読み込ませる仕組みが要ります。
- Marionette ではそこまでせず、C 形式の確保は `memsys::Malloc` などの heapsys の関数を使う、と決めました。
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

`HeapAllocator<T>` の動きは次のとおりです。

- `alignof(T)` が `alignof(std::max_align_t)` を超える型は `MallocAligned` で、それ以外は `Malloc` で確保します。
- 確保に失敗すると `std::bad_alloc` を投げ、要素数のあふれには `std::bad_array_new_length` を投げます。
- 状態を持たないので、インスタンス同士は常に等しくなります。

`heapsys.h` は Windows.h より後に include されることがあります。そのため `std::numeric_limits<...>::max` は `( std::numeric_limits<std::size_t>::max )()` と括弧で囲み、`max` マクロとの衝突を避けています。

具体的な使い方は 7章のプログラム例を見てください。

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

## 7. プログラム例：この方式でオブジェクトを確保する

この章の例は、すべて Marionette の `heapsys.h` / `memsys.h` と vcpkg で入れた mimalloc（`mimalloc.lib` / `mimalloc-debug.lib`）を使ってビルドし、x64 Debug / Release で動くことを確かめたものです（`/std:c++20 /permissive- /utf-8 /Zc:__cplusplus`）。例2・4で使う `Particle` は、例2で定義しています。

### 例1：普通のクラスの new / delete、new[] / delete[]

特別なことは何も要りません。グローバルな new/delete が置き換わっているので、普段どおりに書いたコードが mimalloc を通ります。

```cpp
class Enemy {
public:
    Enemy( int hp ) : hp_( hp ) {}
    int Hp() const { return hp_; }
private:
    int hp_;
};

void Example1()
{
    Enemy *enemy = new Enemy( 100 );       // operator new(size_t)   → mi_new
    delete enemy;                          // operator delete        → mi_free / mi_free_size

    Enemy *enemies = new Enemy[3]{ 10, 20, 30 };  // operator new[](size_t) → mi_new
    delete[] enemies;                             // operator delete[]      → mi_free / mi_free_size

    auto boss = std::make_unique<Enemy>( 5000 );  // unique_ptr / make_unique も new / delete を使う
    std::string name = "a long string that does not fit in SSO"; // std::string の確保も mimalloc
}
```

### 例2：alignas(64) などの型の new

`/Zc:__cplusplus` が付いていれば、aligned 版の new/delete も mimalloc を通ります（3-3 を参照）。

```cpp
struct alignas( 64 ) Particle {   // キャッシュライン境界に置きたい型
    float pos[3];
    float vel[3];
};

void Example2()
{
    Particle *p = new Particle{};          // operator new(size_t, align_val_t)   → mi_new_aligned
    Particle *ps = new Particle[256];      // operator new[](size_t, align_val_t) → mi_new_aligned
    // ...
    delete[] ps;                           // operator delete[](..., align_val_t) → mi_free_size_aligned など
    delete p;                              // operator delete(..., align_val_t)   → mi_free_size_aligned など

    std::vector<Particle> list( 100 );     // 既定のアロケータでも aligned 版の new を通る
}
```

### 例3：nothrow の new と nullptr の確認

```cpp
bool Example3( std::size_t count )
{
    int *table = new( std::nothrow ) int[count];   // 確保できなければ例外ではなく nullptr → mi_new_nothrow
    if( table == nullptr ){
        std::fprintf( stderr, "テーブルを確保できませんでした（%zu 要素）\n", count );
        return false;
    }
    // ...
    delete[] table;

    Particle *p = new( std::nothrow ) Particle;    // aligned + nothrow → mi_new_aligned_nothrow
    if( p == nullptr ) return false;
    delete p;
    return true;
}
```

### 例4：STL コンテナに `memsys::HeapAllocator<T>` を使う

既定のアロケータでも mimalloc から確保されます。アロケータを型で明示したい時（ほかのヒープと区別したい、型だけ見て分かるようにしたい、など）に使います。

```cpp
void Example4()
{
    std::vector<int, memsys::HeapAllocator<int>> scores;
    scores.reserve( 1024 );
    scores.push_back( 42 );

    using Key = int;
    using Value = std::string;
    std::unordered_map<Key, Value, std::hash<Key>, std::equal_to<Key>,
                       memsys::HeapAllocator<std::pair<const Key, Value>>> names;
    names[1] = "player";
    names[2] = "boss";

    // 64 バイト境界の型は HeapAllocator が MallocAligned で確保する
    std::vector<Particle, memsys::HeapAllocator<Particle>> particles( 64 );
}
```

`HeapAllocator` は確保に失敗すると `std::bad_alloc` を投げます（STL の既定のアロケータと同じです）。

### 例5：C 形式の確保（`memsys::Malloc` / `Free` / `MallocAligned`）

`malloc` / `free` / `realloc` / `calloc` の代わりに使います。CRT の `malloc` と混ぜないでください（4章を参照）。

```cpp
bool Example5( std::size_t width, std::size_t height )
{
    // malloc / free の代わり
    auto *pixels = static_cast<unsigned char *>( memsys::Malloc( width * height * 4 ) );
    if( pixels == nullptr ) return false;

    // realloc の代わり（失敗した時は pixels が残るので、別の変数で受ける）
    void *bigger = memsys::Realloc( pixels, width * height * 8 );
    if( bigger == nullptr ){ memsys::Free( pixels ); return false; }
    pixels = static_cast<unsigned char *>( bigger );
    memsys::Free( pixels );

    // 0 で埋めた配列（calloc の代わり）
    int *counts = static_cast<int *>( memsys::Calloc( 256, sizeof( int ) ) );
    memsys::Free( counts );

    // 境界を指定した確保（SIMD 用など）。解放は Free でよい
    float *v = static_cast<float *>( memsys::MallocAligned( 1024 * sizeof( float ), 32 ) );
    std::printf( "usable %zu bytes\n", memsys::UsableSize( v ) );
    memsys::Free( v );
    return true;
}
```

### 例6：アリーナの New / NewArray と Mark / ResetTo（フレームの一時確保）

アリーナは個別に解放せず、まとめて捨てる確保に使います。デストラクタは呼ばれないので、置けるのはデストラクタの要らない型（trivially destructible）だけです（`static_assert` で弾かれます）。`memsys::Init()` の後で使います。

```cpp
struct Vec3 { float x, y, z; };         // デストラクタの要らない型だけをアリーナに置ける

void Example6()
{
    // 毎フレームの始めに BeginFrame() で Frame() が空になるので、そのフレームの中だけで使う
    memsys::BeginFrame();

    Vec3 *center = memsys::New<Vec3>( memsys::Frame(), Vec3{ 0.0f, 1.0f, 0.0f } );
    Vec3 *points = memsys::NewArray<Vec3>( memsys::Frame(), 1000 );   // 値初期化（0）される
    if( center == nullptr || points == nullptr ) return;               // 上限を超えると nullptr

    // 一部だけ先に捨てたい時は Mark / ResetTo（または ScopedMark）
    const std::size_t mark = memsys::Frame().Mark();
    char *scratch = static_cast<char *>( memsys::Frame().Allocate( 64 * 1024, 16 ) );
    if( scratch != nullptr ) std::memset( scratch, 0, 64 * 1024 );
    memsys::Frame().ResetTo( mark );                                   // scratch 以降を捨てる

    {
        memsys::ScopedMark scope( memsys::Frame() );                   // スコープを抜けると戻る
        float *temp = memsys::NewArray<float>( memsys::Frame(), 4096 );
        (void)temp;
    }
}
```

- Marionette では、メインループの始めに `memsys::BeginFrame()` を呼んでいます（`main.cpp`）。
- プログラム終了まで使うデータは `memsys::Persistent()` に置きます。
- 個別に削除したいオブジェクトは、`memsys::PoolHeap()` から作った `memsys::ObjectPool<T>` に置きます（`Create` / `Destroy`）。

### 例7：mimalloc から確保されたかを確かめる（デバッグ用）

`mi_is_in_heap_region` は、ポインターが mimalloc の管理する領域にあるかを返します。`<mimalloc.h>` を include したデバッグ用のコードでだけ使い、普段のコードは heapsys だけに依存させます。

```cpp
#include <mimalloc.h>

template<class T>
bool IsFromMimalloc( const T *p )
{
    return p != nullptr && mi_is_in_heap_region( p );
}

void Example7()
{
    Particle *p = new Particle;
    int *n = new int( 1 );
    void *c = std::malloc( 16 );            // CRT の malloc は置き換わらない
    std::printf( "new Particle: %d, new int: %d, std::malloc: %d\n",
                 IsFromMimalloc( p ), IsFromMimalloc( n ), IsFromMimalloc( static_cast<char *>( c ) ) );
    std::free( c );
    delete n;
    delete p;
}
```

実行すると `new Particle: 1, new int: 1, std::malloc: 0` と出ます。アリーナから確保したもの（例6）も mimalloc の塊の中にあるので、`1` になります。

---

## 8. 動作確認の方法

### vcpkg で入ったか

- ビルドすると、`vcpkg_installed\x64-windows-static-md\x64-windows-static-md\` の下に次ができます。
  - `include\mimalloc*.h`
  - `lib\mimalloc.lib`（Release）
  - `debug\lib\mimalloc-debug.lib`（Debug）
- 入った版は、ビルドの出力に出る `mimalloc:x64-windows-static-md@3.6.1` で分かります。
- リンクされたかは、`obj\x64\<構成>\Marionette.tlog\link.command.1.tlog`（UTF-16）に `...\X64-WINDOWS-STATIC-MD\LIB\*.LIB` があるかで分かります。

### 起動ログ

`memsys::PrintStats()` は、起動時と終了時に `heapsys::PrintHeapStats()` も呼びます。

```text
memsys: limit 1024 MiB, allocated from mimalloc 81920 KiB
memsys:   frame      used 0 KiB (peak 0 KiB) / from mimalloc 16384 KiB in 1 chunks / limit 16384 KiB
memsys:   pool       used 0 KiB (peak 0 KiB) / from mimalloc 0 KiB in 0 chunks / limit 65536 KiB
memsys:   persistent used 0 KiB (peak 0 KiB) / from mimalloc 65536 KiB in 1 chunks / limit 966656 KiB
heapsys: mimalloc 3.6.1 allocated 81920 KiB (peak 81920 KiB), process commit 126840 KiB (peak 126840 KiB)
```

- `heapsys: mimalloc 3.6.1` の版は、vcpkg のポートの版（`builtin-baseline` で決まる）です。`builtin-baseline` を上げると、ここの表示も変わります。
- `allocated` は `mi_stats_get` の値で、memsys の塊も含みます。Release では、memsys の `allocated from mimalloc` の値とちょうど一致します。Debug では、mimalloc のデバッグ用パディングの分（数 MiB）多く出ます。

### `MIMALLOC_SHOW_STATS=1`

環境変数 `MIMALLOC_SHOW_STATS=1` を付けて起動すると、終了時に mimalloc の統計が標準エラー出力に出ます（PowerShell では `$env:MIMALLOC_SHOW_STATS = '1'`）。Marionette の Release では、次のように出ます。

```text
  bin H   73  :    81.0 MiB    81.0 MiB     0                       3        ok
  allocated   :    81.0 MiB    81.0 MiB     0
```

- `bin H` は大きなブロックの行で、memsys の塊3つ（frame・persistent・pool）です。
- 小さなビン（`bin S`）は、new/delete 経由の確保です。
- この統計は mimalloc の終了処理から出るので、出ていれば、静的ライブラリでも終了処理が動いていることも分かります。

9章に書くとおり、この設定は終了時に落ちることがあるので、確認の時だけ使ってください。

### aligned new/delete が mimalloc を通るか

7章の例7と同じ方法で、一時的なテストで確かめます（リポジトリには入れません）。プロジェクトと同じオプションで、`heapsys.cpp` と vcpkg の .lib と一緒にビルドします。

```powershell
$vi = 'vcpkg_installed\x64-windows-static-md\x64-windows-static-md'
cl /EHsc /MD /O2 /std:c++20 /permissive- /utf-8 /Zc:__cplusplus /I. /I"$vi\include" test.cpp heapsys.cpp "$vi\lib\mimalloc.lib" advapi32.lib
# Debug なら /MDd /D_DEBUG と "$vi\debug\lib\mimalloc-debug.lib"
```

Marionette では、`alignas(64)` と `alignas(256)` の型を `new`・`new[]`・nothrow で確保し、`operator new( 1000, std::align_val_t{ 128 } )` も呼びました。`/Zc:__cplusplus` ありでは6件すべてが `mi_is_in_heap_region` = `true` になり、なしではすべて `false` でした。

ビルド済みの `.obj` に定義があるかは、次で確かめられます（Debug。Release のアプリ側は LTCG なので見えません）。

```powershell
dumpbin /symbols obj\x64\Debug\heapsys.obj | Select-String 'align_val_t' | Where-Object { $_ -notmatch 'UNDEF' }
```

### DLL に依存していないか

```powershell
dumpbin /dependents bin\x64\Release\Marionette.exe
```

一覧に mimalloc の DLL（`mimalloc.dll`・`mimalloc-override.dll`・`mimalloc-redirect.dll`）が無ければ、静的リンクできています。exe の隣にコピーする DLL もありません。mimalloc が乱数のために使う `ADVAPI32.dll` は、Windows に標準で入っています。

---

## 9. 注意点・既知の問題・版の上げ方

### 注意点

- `mimalloc-new-delete.h` は、必ずアプリ側の1つの翻訳単位でだけ include します。
- `/Zc:__cplusplus` を外すと、aligned 版の new/delete が黙って CRT に戻ります。エラーも警告も出ません。
- CRT の `malloc` で確保したものを `memsys::Free` に渡したり、その逆をしたりしないでください。
- トリプレットを `x64-windows`（DLL）に変えると、`mimalloc.dll` を exe の隣に配る必要が出ます。`x64-windows-static`（`/MT`）に変えると、アプリの CRT と合わなくなります。`x64-windows-static-md` のままにしてください。
- **Debug は遅くなります:** vcpkg の mimalloc のポートは、Debug を `MI_DEBUG=FULL`（内部の検査を全部入れる）でビルドします。Debug 版の確保・解放は Release よりかなり遅くなります。気になる時は、オーバーレイポートで変えます（ポートを写して `OPTIONS_DEBUG` を `-DMI_DEBUG=ON` などにし、`vcpkg-configuration.json` の `overlay-ports` で指定する）。
- mimalloc の起動・終了処理は、TLS コールバックで自動的に動きます（3-5 を参照）。`main` の前後で `new` しても大丈夫です。ただし `memsys::Shutdown()` は `main` の中で呼び、アリーナの塊を返してから終わってください。

### 既知の問題（原因は未特定）

1. **`MIMALLOC_SHOW_STATS=1` の時に、終了時に落ちることがある（2回、未再現）**
   - ソース同梱方式の時の動作確認で、約35回起動したうち2回、どちらも Release で `MIMALLOC_SHOW_STATS=1` を付けて出力をファイルにリダイレクトしていた時です。
   - 1回目は `gameinputredist.dll` の中でのアクセス違反でした。落ちたのは GameInput のワーカースレッドで、そのスタックに Marionette や mimalloc のコードはありませんでした。GameInput の終了処理とそのスレッドとの競合だと推測しています（確かめてはいません）。
   - 2回目は mimalloc の `mi_process_unwind_once`（`src/heap/process.c:674`）の中でした。`MIMALLOC_SHOW_STATS` を付けた時だけ動く終了時の統計出力（`mi_subproc_stats_print_out`）の中で、上流のソースのコメントにも、解放済みの thread_locals に触る可能性があると書かれています。普段の起動では、このコードは通りません。
   - その後、同じ条件で20回ずつ起動した時は再現しませんでした。クラッシュダンプは `%LOCALAPPDATA%\CrashDumps\Marionette.exe.*.dmp` に残っています。調べる時は、Release の PDB と一緒に WinDbg で開いてください。
2. **標準出力をリダイレクトして起動すると、まれに出力が全部消える（mimalloc を入れる前からある）**
   - 終了コードは 0 で、クラッシュの記録もありません。それなのに、標準出力が空になります（起動時のログも含めて全部）。
   - 同じ条件で15回ずつ起動すると、mimalloc を入れる前のコミット（6cacb72）でも4回起きました。mimalloc とは関係なく、以前からある問題です。
   - 終了処理の途中でプロセスが終わり、CRT が最後にバッファーを書き出す処理が動いていないように見えます。原因は調べていません。
   - コンソールに直接出す時（リダイレクトしない時）は、出力が行ごとに書き出されるので影響は小さいはずです。

### mimalloc の版を上げる手順

1. microsoft/vcpkg の新しいコミット（リリースのタグ、または少し前の master）を選びます。そのコミットの `ports/mimalloc/vcpkg.json` で、mimalloc の版を確かめます。
2. 同じコミットの `ports/mimalloc/portfile.cmake` も見て、次が変わっていないか確かめます。
   - CMake のオプション（`MI_DEBUG` など）
   - フィーチャー（`override` の `supports` など）
   - インストールされるヘッダー
3. `vcpkg.json` の `builtin-baseline` を、そのコミットのハッシュに書き換えます。VS 同梱の vcpkg なら、`vcpkg x-update-baseline` でも書き換えられます（最新の master になるので、版を確かめてから使ってください）。
4. x64 Debug / Release をビルドします。vcpkg が新しい版を入れ直します（`vcpkg_installed/` は消さなくても入れ替わります）。エラーが無いこと、警告が増えていないことを確かめます。特に次を見ます。
   - `mimalloc-new-delete.h` の `#if` の条件と、定義されている new/delete の種類が変わっていないか
   - `mimalloc-stats.h` の `mi_stats_t` が変わっていないか（`heapsys.cpp` は `mi_stats_init` と `mi_stats_get` を使っています）
5. 8章の方法で動作を確かめます（起動ログの版、`MIMALLOC_SHOW_STATS`、aligned 版のテスト、`dumpbin /dependents`）。7章のプログラム例も一度ビルドして動かすと確実です。
