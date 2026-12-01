# mimalloc を Visual Studio のプロジェクトに導入する手順

Marionette に mimalloc を静的ライブラリとして組み込んだ時の手順と設定です。ほかの Visual Studio（MSBuild / .vcxproj）のプロジェクトでも同じ手順で組み込めるように書いています。

関係するファイルは次のとおりです。

| ファイル | 役割 |
|---|---|
| `ThirdParty/mimalloc/include/`・`src/`・`LICENSE` | mimalloc のソース（上流からそのまま写したもの） |
| `ThirdParty/mimalloc/mimalloc-static.vcxproj` | mimalloc の静的ライブラリ `mimalloc-static.lib` を作るプロジェクト |
| `ThirdParty/mimalloc/VERSION.txt` | 同梱した版とコミット |
| `Marionette.vcxproj` | インクルードパス・`/Zc:__cplusplus`・mimalloc-static への ProjectReference |
| `Marionette.sln` | Marionette と mimalloc-static をまとめるソリューション |
| `heapsys.h` / `heapsys.cpp` | 汎用ヒープ（mimalloc を包むアロケータ層）と、グローバルな new/delete の置き換え |
| `memsys.h` / `memsys.cpp` | アリーナ・プール。下回りに heapsys（mimalloc）を使う |

---

## 1. 前提と方針

### 前提

- Visual Studio 2026（プラットフォームツールセット `v145`）
- x64 のみ（Marionette は GameInput が 64bit 専用のため、構成は x64 Debug / Release の2つ）
- C++20（`<LanguageStandard>stdcpp20</LanguageStandard>`）、`/permissive-`（`ConformanceMode=true`）
- ソースは UTF-8 で、`/utf-8` を付けている
- CRT は既定の動的リンク（Debug は `/MDd`、Release は `/MD`）

### 組み込み方

mimalloc のソースをリポジトリに同梱し、専用のプロジェクトで**静的ライブラリ（.lib）**をビルドします。それをアプリのプロジェクトから ProjectReference でリンクします。

- **vcpkg を使わない理由:** Marionette は以前のコミットで freeglut と vcpkg を外し、Win32 と WGL だけで動くようにしました。mimalloc のためだけに vcpkg を戻すのは避けました。また vcpkg の `x64-windows` トリプレットだと mimalloc は DLL になり、exe の隣に配る必要があります。
- **ソースを同梱する理由:** 版をリポジトリの中で固定でき、ソースを取得した後はネットワークなしでビルドできます。
- **静的ライブラリにする理由:**
  - mimalloc のビルド設定（言語の版・定義・警告）を、アプリのプロジェクトから切り離して持てます。
  - 上流の Visual Studio 用プロジェクト（`ide/vs2022/mimalloc-lib.vcxproj`）と同じソース群でビルドできます。
  - 複数のアプリやツールのプロジェクトから、同じ .lib を参照できます。
  - exe に静的リンクされるので、DLL は要りません。

> 以前は `src/static.c`（全ソースを `#include` でまとめた単一翻訳単位）を、アプリのプロジェクトに直接入れてコンパイルしていました。今は静的ライブラリ方式に変えています。

---

## 2. mimalloc のソースを取得して配置する

1. 上流のリポジトリから、使いたい版のタグを取得します。リリース直後の版は避け、出てから少し経った版を選びます。Marionette では、作業時点で1か月ほど前に出ていた **v3.6.1** を使いました。

   ```bash
   git clone --depth 1 --branch v3.6.1 https://github.com/microsoft/mimalloc.git mimalloc-src
   git -C mimalloc-src rev-parse HEAD   # コミットを控える
   ```

2. 次の3つだけを `ThirdParty/mimalloc/` にそのまま写します。中身には手を加えません。
   - `include/`（`mimalloc.h`、`mimalloc-new-delete.h`、`mimalloc-stats.h`、`mimalloc/` 以下など）
   - `src/`（全部。下の3つは単独ではコンパイルしませんが、ほかのファイルから `#include` されるので必要です）
   - `LICENSE`（MIT ライセンス。配布物に含める）

   `bin/`（`mimalloc-redirect.dll` など）、`test/`、`ide/`、`cmake/` は要りません。なお、Marionette の `.gitignore` は `*.dll`・`*.lib` を除外しています。ソースの一覧を確かめる時は、取得したリポジトリの `ide/vs2022/mimalloc-lib.vcxproj` を見ます（3-1 を参照）。

3. `ThirdParty/mimalloc/VERSION.txt` に、版・コミット・組み込み方を書いておきます。

   ```text
   mimalloc v3.6.1 (https://github.com/microsoft/mimalloc, commit 56dc5eb80145f9a3ba7ca23d47c6a248b9d8586c)

   上流のリポジトリから include/・src/・LICENSE だけをそのまま写したもの（手を加えていない）。
   mimalloc-static.vcxproj（このフォルダー）が src/ のソース群から静的ライブラリ mimalloc-static.lib を作り、
   Marionette.vcxproj が ProjectReference でリンクする。ソースの一覧は上流の ide/vs2022/mimalloc-lib.vcxproj と同じ。
   使い方は ../../heapsys.h、導入と更新の手順は ../../docs/mimalloc.md を参照。
   版を上げる時は include/・src/・LICENSE を入れ替え、このファイルの版とコミットを書き換える。
   ```

---

## 3. プロジェクトの設定

### 3-1. 静的ライブラリのプロジェクト（`ThirdParty/mimalloc/mimalloc-static.vcxproj`）

上流の `ide/vs2022/mimalloc-lib.vcxproj` を基にして、構成と CRT をアプリに合わせたプロジェクトを、`ThirdParty/mimalloc/` に新しく作りました。要点は次のとおりです（全体は実ファイルを見てください）。

```xml
<PropertyGroup Label="Configuration">
  <ConfigurationType>StaticLibrary</ConfigurationType>
  <PlatformToolset>v145</PlatformToolset>
  <CharacterSet>Unicode</CharacterSet>
</PropertyGroup>
<PropertyGroup Condition="'$(Configuration)'=='Debug'" Label="Configuration">
  <UseDebugLibraries>true</UseDebugLibraries>    <!-- /MDd（アプリと同じ） -->
</PropertyGroup>
<PropertyGroup Condition="'$(Configuration)'=='Release'" Label="Configuration">
  <UseDebugLibraries>false</UseDebugLibraries>   <!-- /MD（アプリと同じ） -->
</PropertyGroup>
...
<PropertyGroup>
  <!-- 生成物は Marionette の obj/ の下に置く（.gitignore 済み） -->
  <OutDir>$(MSBuildThisFileDirectory)..\..\obj\$(Platform)\$(Configuration)\mimalloc-static\lib\</OutDir>
  <IntDir>$(MSBuildThisFileDirectory)..\..\obj\$(Platform)\$(Configuration)\mimalloc-static\</IntDir>
  <TargetName>mimalloc-static</TargetName>
</PropertyGroup>
<ItemDefinitionGroup>
  <ClCompile>
    <PrecompiledHeader>NotUsing</PrecompiledHeader>
    <!-- 上流と同じく C++ としてコンパイルする。上流は C++20 だが、v145 では decl.h の
         mi_likely（[[likely]]）が src/prim/os.c の三項演算子の中で C2059 になるため C++17 にする -->
    <CompileAs>CompileAsCpp</CompileAs>
    <LanguageStandard>stdcpp17</LanguageStandard>
    <AdditionalOptions>/Zc:__cplusplus %(AdditionalOptions)</AdditionalOptions>
    <ConformanceMode>Default</ConformanceMode>
    <WarningLevel>Level3</WarningLevel>
    <AdditionalIncludeDirectories>$(MSBuildThisFileDirectory)include;%(AdditionalIncludeDirectories)</AdditionalIncludeDirectories>
    <PreprocessorDefinitions>MI_OPT_FREE=1;%(PreprocessorDefinitions)</PreprocessorDefinitions>
  </ClCompile>
</ItemDefinitionGroup>
<ItemDefinitionGroup Condition="'$(Configuration)'=='Debug'">
  <ClCompile>
    <Optimization>Disabled</Optimization>
    <!-- MI_DEBUG は指定しない（_DEBUG なので mimalloc の既定の 2）。上流の Debug は 3 -->
    <PreprocessorDefinitions>_DEBUG;%(PreprocessorDefinitions)</PreprocessorDefinitions>
  </ClCompile>
</ItemDefinitionGroup>
<ItemDefinitionGroup Condition="'$(Configuration)'=='Release'">
  <ClCompile>
    <Optimization>MaxSpeed</Optimization>
    <FunctionLevelLinking>true</FunctionLevelLinking>
    <IntrinsicFunctions>true</IntrinsicFunctions>
    <BufferSecurityCheck>false</BufferSecurityCheck>
    <!-- 上流と同じく /GL は付けない（.lib を LTCG 用の中間形式にしない） -->
    <WholeProgramOptimization>false</WholeProgramOptimization>
    <PreprocessorDefinitions>NDEBUG;%(PreprocessorDefinitions)</PreprocessorDefinitions>
  </ClCompile>
</ItemDefinitionGroup>
```

#### ソースの一覧

上流の `mimalloc-lib.vcxproj` で x64 の時にコンパイルするものと同じ、27ファイルです。

```xml
<ItemGroup>
  <ClCompile Include="src\alloc\alloc-aligned.c" />
  <ClCompile Include="src\alloc\alloc-posix.c" />
  <ClCompile Include="src\alloc\alloc.c" />
  <ClCompile Include="src\alloc\alloc-generic.c" />
  <ClCompile Include="src\alloc\page-queue.c" />
  <ClCompile Include="src\alloc\page.c" />
  <ClCompile Include="src\arena\arena.c" />
  <ClCompile Include="src\arena\arena-alloc.c" />
  <ClCompile Include="src\arena\arena-page.c" />
  <ClCompile Include="src\arena\bitmap.c" />
  <ClCompile Include="src\arena\bitmap-chunk.c" />
  <ClCompile Include="src\heap\heap.c" />
  <ClCompile Include="src\heap\page-map.c" />
  <ClCompile Include="src\heap\process.c" />
  <ClCompile Include="src\heap\subproc.c" />
  <ClCompile Include="src\heap\theap.c" />
  <ClCompile Include="src\prim\os.c" />
  <ClCompile Include="src\prim\prim.c" />
  <ClCompile Include="src\prim\prim-tls.c" />
  <ClCompile Include="src\profile\pprof.c" />
  <ClCompile Include="src\profile\sample-guarded.c" />
  <ClCompile Include="src\profile\sample-profile.c" />
  <ClCompile Include="src\util\libc.c" />
  <ClCompile Include="src\util\options.c" />
  <ClCompile Include="src\util\random.c" />
  <ClCompile Include="src\util\stats.c" />
  <ClCompile Include="src\util\threadlocal.c" />
</ItemGroup>
<ItemGroup>
  <!-- ほかのファイルから #include されるので、単独ではコンパイルしない（上流と同じ） -->
  <ClCompile Include="src\alloc\free.c"><ExcludedFromBuild>true</ExcludedFromBuild></ClCompile>
  <ClCompile Include="src\alloc\alloc-override.c"><ExcludedFromBuild>true</ExcludedFromBuild></ClCompile>
  <ClCompile Include="src\prim\windows\prim.c"><ExcludedFromBuild>true</ExcludedFromBuild></ClCompile>
</ItemGroup>
```

- `src/static.c` は一覧に**入れません**。入れると、すべての関数が二重に定義されます。
- `free.c` は `alloc.c` から、`windows/prim.c` は `prim.c` から `#include` されます。単独でもコンパイルすると、定義が重複します。

#### 上流の構成から変えた点

| 項目 | 上流（`mimalloc-lib.vcxproj`） | Marionette | 理由 |
|---|---|---|---|
| ツールセット | v143 | v145 | アプリに合わせる |
| 構成 | Win32 / x64 / ARM64 / ARM64EC | x64 Debug / Release | アプリに合わせる |
| 言語 | C++20 | **C++17** | 下の「C++17 にする理由」を参照 |
| `MI_DEBUG`（Debug） | 3 | 指定しない（既定の 2） | 3 は内部の検査がとても重く、ゲームの Debug 実行には向かないため |
| `EnableEnhancedInstructionSet`（Release） | AVX2 | 指定しない | AVX2 のない CPU でも動かすため |
| 警告レベル | Level4 | Level3 | 第三者のソースの警告でアプリのビルド結果を汚さないため（Level3 で警告0件） |
| 出力先 | `out/msvc-x64/...`、`mimalloc.lib` | `obj/x64/<構成>/mimalloc-static/lib/mimalloc-static.lib` | 生成物をアプリの `obj/` の下にまとめるため |

`MI_OPT_FREE=1`・`CompileAsCpp`・`/Zc:__cplusplus`・`BufferSecurityCheck=false`・`/GL` なしは、上流と同じです。

#### C++17 にする理由（`[[likely]]` 問題）

`include/mimalloc/decl.h` は、C++20 の時に次の定義を選びます。

```cpp
#elif (defined(__cplusplus) && (__cplusplus >= 202002L)) || (defined(_MSVC_LANG) && _MSVC_LANG >= 202002L)
#define mi_likely(x)            (x) [[likely]]
```

`src/prim/os.c` の43行目に `return (mi_likely(config->page_size != 0) ? config : &mi_os_mem_config_default);` があります。v145 の MSVC はここを `error C2059: 構文エラー: 'attribute specifier'` にします。上流と同じ C++20 の設定でビルドしても出ます。

同梱したソースには手を入れず、ライブラリ全体を C++17 でコンパイルして避けました。アプリ側は C++20 のままで問題ありません（`mimalloc.h` などの公開ヘッダーは、C++20 でも問題なくコンパイルできます）。

#### 静的ライブラリでも起動・終了処理が動く理由

mimalloc の起動・終了処理は、`src/prim/windows/prim.c` の TLS コールバックで動きます。このファイルには `#pragma comment(linker, "/INCLUDE:_mi_tls_callback_pre")` などが書かれていて、.lib からリンクした時にもコールバックが外れないようになっています。アプリ側で何かを追加する必要はありません。

### 3-2. アプリのプロジェクト（`Marionette.vcxproj`）

#### 全体の設定（インクルードパスと `/Zc:__cplusplus`）

条件の付かない `ItemDefinitionGroup` の `ClCompile` に、次を足します。

```xml
<ItemDefinitionGroup>
  <ClCompile>
    ...
    <LanguageStandard>stdcpp20</LanguageStandard>
    <!-- ソースも文字列リテラルも UTF-8。__cplusplus を正しい値にする（mimalloc-new-delete.h の aligned 版が有効になる） -->
    <AdditionalOptions>/utf-8 /Zc:__cplusplus %(AdditionalOptions)</AdditionalOptions>
    <!-- mimalloc のヘッダー。本体は ThirdParty/mimalloc/mimalloc-static.vcxproj の静的ライブラリをリンクする（heapsys.h 参照） -->
    <AdditionalIncludeDirectories>$(MSBuildProjectDirectory)\ThirdParty\mimalloc\include;%(AdditionalIncludeDirectories)</AdditionalIncludeDirectories>
    ...
  </ClCompile>
</ItemDefinitionGroup>
```

#### 静的ライブラリをリンクする（ProjectReference）

```xml
<ItemGroup>
  <!-- mimalloc の静的ライブラリ。先にビルドされ、mimalloc-static.lib が自動でリンクされる -->
  <ProjectReference Include="ThirdParty\mimalloc\mimalloc-static.vcxproj">
    <Project>{8E3F5A21-6C4D-4B7E-A1F2-3D9C0B5E7A14}</Project>
  </ProjectReference>
</ItemGroup>
```

- ProjectReference にしておくと、アプリをビルドした時に mimalloc-static が先にビルドされます。`.lib` は `AdditionalDependencies` に書かなくても自動でリンクされます（`LinkLibraryDependencies` の既定が true のため）。
- `<Project>` の GUID は、`mimalloc-static.vcxproj` の `ProjectGuid` と同じにします。
- `.lib` のパスを `AdditionalDependencies` に直接書く方法もあります。ただしその場合は、mimalloc-static を先にビルドする順番を、ソリューションの依存関係などで別に保証する必要があります。

#### `/Zc:__cplusplus` が必要な理由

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

### 3-3. ソリューション（`Marionette.sln`）

mimalloc-static をソリューションに追加し、x64 Debug / Release の構成を対応させます。Visual Studio では「ソリューションに既存のプロジェクトを追加」で `ThirdParty\mimalloc\mimalloc-static.vcxproj` を選べば、次の行が足されます。

```text
Project("{8BC9CEB8-8B4A-11D0-8D11-00A0C91BC942}") = "mimalloc-static", "ThirdParty\mimalloc\mimalloc-static.vcxproj", "{8E3F5A21-6C4D-4B7E-A1F2-3D9C0B5E7A14}"
EndProject
...
	GlobalSection(ProjectConfigurationPlatforms) = postSolution
		{8E3F5A21-6C4D-4B7E-A1F2-3D9C0B5E7A14}.Debug|x64.ActiveCfg = Debug|x64
		{8E3F5A21-6C4D-4B7E-A1F2-3D9C0B5E7A14}.Debug|x64.Build.0 = Debug|x64
		{8E3F5A21-6C4D-4B7E-A1F2-3D9C0B5E7A14}.Release|x64.ActiveCfg = Release|x64
		{8E3F5A21-6C4D-4B7E-A1F2-3D9C0B5E7A14}.Release|x64.Build.0 = Release|x64
```

ビルドの順番は、ProjectReference から決まります。ソリューションの「プロジェクトの依存関係」を別に設定する必要はありません。

コマンドラインで C++ の部分だけビルドする時は、次のようにします。

```powershell
msbuild Marionette.sln -t:Marionette -p:Configuration=Release -p:Platform=x64   # ソリューション経由（mimalloc-static も先にビルドされる）
msbuild Marionette.vcxproj -p:Configuration=Release -p:Platform=x64             # プロジェクト単体でも同じ
```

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

`mimalloc-new-delete.h` は、置き換え用の `operator new` / `operator delete` の**定義**を含んでいます。2つ以上の `.cpp` で include すると、リンク時に定義が重複します。このヘッダーはアプリ側の `.cpp` で include します。静的ライブラリの中には入れません。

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
- 52〜62行目は、`/Zc:__cplusplus` がないと無効になります（3-2 を参照）。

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

この章の例は、すべて Marionette の `heapsys.h` / `memsys.h` と `mimalloc-static.lib` を使ってビルドし、x64 Debug / Release で動くことを確かめたものです（`/std:c++20 /permissive- /utf-8 /Zc:__cplusplus`）。例2・4で使う `Particle` は、例2で定義しています。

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

`/Zc:__cplusplus` が付いていれば、aligned 版の new/delete も mimalloc を通ります（3-2 を参照）。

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

### ビルド

- アプリをビルドすると、`obj\x64\<構成>\mimalloc-static\lib\mimalloc-static.lib` ができ、リンクされます。
- 実際にリンクされたかは、`obj\x64\<構成>\Marionette.tlog\link.command.1.tlog`（UTF-16）に `mimalloc-static.lib` があるかで分かります。
- ソリューション経由（`-t:Marionette`）でも、プロジェクト単体でも、同じようにビルドできます。

### 起動ログ

`memsys::PrintStats()` は、起動時と終了時に `heapsys::PrintHeapStats()` も呼びます。

```text
memsys: limit 1024 MiB, allocated from mimalloc 81920 KiB
memsys:   frame      used 0 KiB (peak 0 KiB) / from mimalloc 16384 KiB in 1 chunks / limit 16384 KiB
memsys:   pool       used 0 KiB (peak 0 KiB) / from mimalloc 0 KiB in 0 chunks / limit 65536 KiB
memsys:   persistent used 0 KiB (peak 0 KiB) / from mimalloc 65536 KiB in 1 chunks / limit 966656 KiB
heapsys: mimalloc 3.6.1 allocated 81920 KiB (peak 81920 KiB), process commit 126756 KiB (peak 126756 KiB)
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
- この統計は mimalloc の終了処理から出るので、出ていれば、静的ライブラリでも終了処理のコールバックが動いていることも分かります。

9章に書くとおり、この設定は終了時に落ちることがあるので、確認の時だけ使ってください。

### aligned new/delete が mimalloc を通るか

7章の例7と同じ方法で、一時的なテストで確かめます（リポジトリには入れません）。プロジェクトと同じオプションで、`heapsys.cpp` と `mimalloc-static.lib` と一緒にビルドします。

```powershell
cl /EHsc /MD /O2 /std:c++20 /permissive- /utf-8 /Zc:__cplusplus /I. /IThirdParty\mimalloc\include test.cpp heapsys.cpp obj\x64\Release\mimalloc-static\lib\mimalloc-static.lib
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

一覧に mimalloc の DLL（`mimalloc.dll`・`mimalloc-redirect.dll`）が無ければ、静的リンクできています。exe の隣にコピーする DLL もありません。mimalloc が乱数のために使う `ADVAPI32.dll` は、Windows に標準で入っています。

---

## 9. 注意点・既知の問題・更新手順

### 注意点

- `mimalloc-new-delete.h` は、必ずアプリ側の1つの翻訳単位でだけ include します。
- `/Zc:__cplusplus` を外すと、aligned 版の new/delete が黙って CRT に戻ります。エラーも警告も出ません。
- CRT の `malloc` で確保したものを `memsys::Free` に渡したり、その逆をしたりしないでください。
- mimalloc-static とアプリの CRT（`/MD`・`/MDd`）は揃えてください。揃っていないと、リンク時に `LNK2038`（RuntimeLibrary の不一致）や `LNK4098`（既定のライブラリの衝突）が出たり、CRT が2つ混ざって正しく動かなかったりします。`UseDebugLibraries` を構成ごとにアプリと同じにしておけば揃います。
- mimalloc の起動・終了処理は、TLS コールバックで自動的に動きます（3-1 を参照）。`main` の前後で `new` しても大丈夫です。ただし `memsys::Shutdown()` は `main` の中で呼び、アリーナの塊を返してから終わってください。

### 既知の問題（原因は未特定）

1. **`MIMALLOC_SHOW_STATS=1` の時に、終了時に落ちることがある（2回、未再現）**
   - 動作確認で約35回起動したうち2回、どちらも Release で `MIMALLOC_SHOW_STATS=1` を付けて出力をファイルにリダイレクトしていた時です。
   - 1回目は `gameinputredist.dll` の中でのアクセス違反でした。落ちたのは GameInput のワーカースレッドで、そのスタックに Marionette や mimalloc のコードはありませんでした。GameInput の終了処理とそのスレッドとの競合だと推測しています（確かめてはいません）。
   - 2回目は mimalloc の `mi_process_unwind_once`（`src/heap/process.c:674`）の中でした。`MIMALLOC_SHOW_STATS` を付けた時だけ動く終了時の統計出力（`mi_subproc_stats_print_out`）の中で、上流のソースのコメントにも、解放済みの thread_locals に触る可能性があると書かれています。普段の起動では、このコードは通りません。
   - 変更前（`/Zc:__cplusplus` なし）と変更後のビルドを同じ条件で20回ずつ起動した時は、どちらも0回でした。クラッシュダンプは `%LOCALAPPDATA%\CrashDumps\Marionette.exe.*.dmp` に残っています。調べる時は、Release の PDB と一緒に WinDbg で開いてください。
2. **標準出力をリダイレクトして起動すると、まれに出力が全部消える（mimalloc を入れる前からある）**
   - 終了コードは 0 で、クラッシュの記録もありません。それなのに、標準出力が空になります（起動時のログも含めて全部）。
   - 同じ条件で15回ずつ起動すると、次のとおりでした。
     - mimalloc を入れる前のコミット（6cacb72）：4回
     - `static.c` 方式：6回
     - 静的ライブラリ方式：3〜5回
   - mimalloc とは関係なく、以前からある問題です。
   - 終了処理の途中でプロセスが終わり、CRT が最後にバッファーを書き出す処理が動いていないように見えます。原因は調べていません。
   - コンソールに直接出す時（リダイレクトしない時）は、出力が行ごとに書き出されるので影響は小さいはずです。

### mimalloc の版を上げる手順

1. 新しい版のタグを取得し、`ThirdParty/mimalloc/` の `include/`・`src/`・`LICENSE` を丸ごと入れ替えます。古いファイルが残らないよう、先に3つとも消してから写します。`mimalloc-static.vcxproj` と `VERSION.txt` は消しません。
2. `ThirdParty/mimalloc/VERSION.txt` の版とコミットを書き換えます。
3. 取得したリポジトリの `ide/vs2022/mimalloc-lib.vcxproj` と、`mimalloc-static.vcxproj` のソース一覧を比べます。
   - x64 でコンパイルする `.c` が増えたり減ったりしていないか
   - `ExcludedFromBuild` のファイルが変わっていないか
   - 定義（`MI_OPT_FREE` など）が変わっていないか
4. x64 Debug / Release をリビルドし、エラーが無いこと、警告が増えていないことを確かめます。特に次を見ます。
   - C++20 にしても `os.c` などがコンパイルできるようになっていないか（できるなら `stdcpp20` に戻せます）
   - `mimalloc-new-delete.h` の `#if` の条件と、定義されている new/delete の種類が変わっていないか
   - `mimalloc-stats.h` の `mi_stats_t` が変わっていないか（`heapsys.cpp` は `mi_stats_init` と `mi_stats_get` を使っています）
5. 8章の方法で動作を確かめます（起動ログの版、`MIMALLOC_SHOW_STATS`、aligned 版のテスト、`dumpbin /dependents`）。7章のプログラム例も一度ビルドして動かすと確実です。

---

## 付録：vcpkg で入れる方法（代わりの手段）

Marionette では使っていませんが、vcpkg のマニフェストモードでも同じ構成（mimalloc を静的リンク、CRT は `/MD`）にできます。一度この方式に変えて（コミット 3510946）、動くことを確かめたうえで、静的ライブラリ方式に戻しました。

1. プロジェクトのルートに `vcpkg.json` を置きます。

   ```json
   {
     "name": "marionette",
     "version-string": "0.1.0",
     "dependencies": [ "mimalloc" ],
     "builtin-baseline": "4702e381dbbd9b54d3f7e1eb565cd8981c1814cd"
   }
   ```

   - `builtin-baseline` は、2026-11-14 の microsoft/vcpkg のコミットです。この時点の mimalloc のポートは 3.6.1 です。
   - フィーチャーは付けません。`override` は DLL が前提なので、静的リンクでは使えません。

2. `.vcxproj` で vcpkg を有効にし、トリプレットを `x64-windows-static-md`（ライブラリは静的・CRT は `/MD`）にします。VS 同梱の vcpkg の props/targets を取り込みます。

   ```xml
   <PropertyGroup Label="Vcpkg">
     <VcpkgEnableManifest>true</VcpkgEnableManifest>
     <VcpkgTriplet>x64-windows-static-md</VcpkgTriplet>
   </PropertyGroup>
   <!-- vcpkg integrate install をしていなければ、$(VsInstallRoot)\VC\vcpkg\scripts\buildsystems\msbuild\ の
        vcpkg.props（UserMacros の前）と vcpkg.targets（ファイルの最後）を Import する -->
   ```

3. インクルードパスとリンクは、vcpkg が自動で足します。`ThirdParty/mimalloc`・`mimalloc-static.vcxproj`・ProjectReference は要りません。`/Zc:__cplusplus` と、`heapsys.cpp` の `#include <mimalloc-new-delete.h>` はそのまま必要です。

この方式との違いは次のとおりです。

- **ソースの持ち方:** ソースをリポジトリに持たなくて済みます。版は `builtin-baseline` の1行で決まります。
- **ネットワーク:** 初回のビルドで、ネットワークと vcpkg が要ります。
- **Debug の速さ:** vcpkg の mimalloc のポートは、Debug を `MI_DEBUG=FULL` でビルドします。この方式（既定の 2）より、Debug の確保・解放が遅くなります。
- **ビルドの細かい設定:** C++ の版、`MI_DEBUG`、警告などは、ポート側の CMake の設定になります。変えるにはオーバーレイポートが要ります。
