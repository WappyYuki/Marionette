# mimalloc を DLL（動的リンク）で使う方法（Visual Studio / MSBuild）

mimalloc を **DLL（`mimalloc.dll`）**としてビルドし、Visual Studio の C++ プロジェクトから動的リンクで使う方法をまとめました。公式が推奨する「動的オーバーライド」（`mimalloc-redirect.dll` と組んで、CRT の `malloc` / `free` も mimalloc に置き換える）を使います。Marionette での実際の設定（`ThirdParty/mimalloc/mimalloc-dll.vcxproj` をビルドし、exe からリンクする形）を例にしています。公式の資料を読んで確かめた内容と、Marionette で決めたことを分けて書いています。

静的ライブラリ（.lib）で使う方法は、付録 A に残しています（`ThirdParty/mimalloc/mimalloc-static.vcxproj` もリポジトリに残っています）。

関係するファイルは次のとおりです。

| ファイル | 役割 |
|---|---|
| `ThirdParty/mimalloc/include/`・`src/`・`LICENSE` | mimalloc v3.6.1 のソース（上流からそのまま写したもの） |
| `ThirdParty/mimalloc/bin/mimalloc-redirect.dll`・`.lib`・`readme.md` | 上流 v3.6.1 の `bin/` から写した、CRT の malloc を向け直すモジュール（ビルド済みのバイナリ）とその説明 |
| `ThirdParty/mimalloc/mimalloc-dll.vcxproj` | `mimalloc.dll` とインポートライブラリ `mimalloc.dll.lib` を作るプロジェクト（**今の方式**） |
| `ThirdParty/mimalloc/mimalloc-static.vcxproj` | 静的ライブラリ `mimalloc-static.lib` を作るプロジェクト（付録 A。今はソリューションに入れていない） |
| `ThirdParty/mimalloc/VERSION.txt` | 同梱した版とコミット |
| `Marionette.vcxproj` | インクルードパス・`/Zc:__cplusplus`・`mimalloc.dll.lib` をリンクの先頭に置く設定・mimalloc-dll への ProjectReference |
| `Marionette.sln` | Marionette と mimalloc-dll をまとめるソリューション |
| `heapsys.h` / `heapsys.cpp` | 汎用ヒープ（mimalloc を包むアロケータ層）、グローバルな new/delete の置き換え、`mi_version` の参照 |
| `memsys.h` / `memsys.cpp` | アリーナ・プール。下回りに heapsys（mimalloc）を使う |
| `.gitignore` | `ThirdParty/mimalloc/bin/` の `.dll`・`.lib` だけはリポジトリに入れる例外 |

---

## 0. この文書について

### 記述の根拠の示し方

各項目の頭に、何を根拠にしたかを付けています。

| 印 | 意味 |
|---|---|
| **【公式】** | mimalloc の公式資料（README・公式サイト・`bin/readme.md`）に書かれていることを確かめた。出典の URL と節名を付ける |
| **【ソース】** | 公式の文章にはないが、mimalloc v3.6.1 のソース・`CMakeLists.txt`・上流の VS プロジェクトで確かめた |
| **【実測】** | Marionette で実際にビルド・実行して確かめた |
| **【判断】** | 公式資料では確かめられず、自分の判断・事前知識・推測で決めた |

### 読んだ資料（2026-12-01 に取得）

| 資料 | URL | 版 | 読んだ範囲 |
|---|---|---|---|
| README | https://github.com/microsoft/mimalloc/blob/v3.6.1/readme.md | タグ v3.6.1 | Building・Using the Library・Environment Options・Secure/Debug/Guarded Mode・Overriding Standard Malloc・Getting the best performance（1〜710行目） |
| README（新しい版） | https://github.com/microsoft/mimalloc/blob/main3/readme.md （既定ブランチ main3）と dev3 | v3.7.2 時点 | Static override・Dynamic override の節を v3.6.1 と比べた |
| README（古い版） | https://github.com/microsoft/mimalloc/blob/main/readme.md （`master` を指定しても同じ内容が返る） | v3.4.5 時点 | Static override・Dynamic Override on Windows の節を比べた |
| 公式サイト | https://microsoft.github.io/mimalloc/ の `index.html`・`using.html`・`overrides.html`・`build.html`・`environment.html`・`bench.html`・`group__arenas.html`・`group__build__options.html`・`group__cpp.html` | 表示は「3.7/2.5/1.15」（**v3.7 系の内容**） | 全文 |
| redirect の説明 | https://github.com/microsoft/mimalloc/blob/v3.6.1/bin/readme.md | タグ v3.6.1 | 全文（Windows Override・Other Platforms・Minject） |
| CMake の設定 | https://github.com/microsoft/mimalloc/blob/v3.6.1/CMakeLists.txt | タグ v3.6.1 | オプション・ソース一覧・`MI_DEBUG`・`MI_OVERRIDE`・ライブラリのターゲットのあたり |
| 上流の VS プロジェクト | v3.6.1 の `ide/vs2022/mimalloc-lib.vcxproj`・`mimalloc-override-dll.vcxproj`・`mimalloc-override-test.vcxproj` | タグ v3.6.1 | ソース一覧・構成ごとの設定・リンク設定・ビルド後のコピー |
| 公式のテスト | v3.6.1 の `test/main-override.cpp` | タグ v3.6.1 | 先頭の include（`mimalloc.h` と `mimalloc-new-delete.h`） |
| redirect との連携のソース | v3.6.1 の `src/prim/windows/prim.c`（1232〜1268行目）・`src/heap/process.c`（540〜556行目） | タグ v3.6.1 | `_mi_redirect_entry`・`mi_is_redirected`・「malloc is redirected.」のメッセージ |
| vcpkg のポート | https://github.com/microsoft/vcpkg/tree/4702e381dbbd9b54d3f7e1eb565cd8981c1814cd/ports/mimalloc | 2026-11-14 | `vcpkg.json`・`portfile.cmake`（付録 B のみ） |

- 公式サイトは v3.7 系の内容です。Marionette が使う v3.6.1 と違うところがあるかもしれないので、v3.6.1 の README・ソースで確かめられたものを優先して書いています。
- ソースの取得元は https://github.com/microsoft/mimalloc.git のタグ `v3.6.1`（commit `56dc5eb80145f9a3ba7ca23d47c6a248b9d8586c`）です。`mimalloc-redirect.dll` / `.lib` も同じタグの `bin/` から写しました。

---

## 1. 要点

### DLL で使う時に、何がどうなるか

| 項目 | DLL（今の方式） | 根拠 |
|---|---|---|
| `mi_malloc` などの API | 使える。`mimalloc.dll.lib` をリンクする | 【公式】README「Using the Library」 |
| C++ の `new` / `delete` | mimalloc になる。`mimalloc-new-delete.h` を1つのソースファイルでだけ include する（動的オーバーライドでも推奨） | 【公式】README「Dynamic Override on Windows」の末尾、bin/readme.md |
| CRT の `malloc` / `free`（`/MD`・`/MDd`） | **mimalloc に置き換わる**（動的オーバーライド）。exe・ほかの DLL・CRT の中からの呼び出しも含む | 【公式】README「Dynamic Override on Windows」、bin/readme.md「Windows Override」 【実測】`malloc`・`calloc`・`realloc`・`_aligned_malloc`・`_strdup` が mimalloc から確保された |
| 実行時に要るファイル | exe の隣に `mimalloc.dll` と `mimalloc-redirect.dll` | 【公式】同上の 3. |
| Debug / Release | どちらも動的オーバーライドが効く（`/MD` と `/MDd` の両方が対象） | 【公式】同上の 1. 【実測】両方で「malloc is redirected.」 |

### 公式の4つの要件と、Marionette での対応

【公式】README「Dynamic Override on Windows」（bin/readme.md「Windows Override」も同じ）は、動的オーバーライドの要件を4つ挙げています。

| 公式の要件 | Marionette での対応 |
|---|---|
| 1. CRT を DLL で使う（`/MD` か `/MDd`） | もともと Debug は `/MDd`、Release は `/MD`（変えていない） |
| 2. `mimalloc.dll`（`MI_OVERRIDE=ON` でビルド）のインポートライブラリ `mimalloc.dll.lib` を明示的にリンクする。実行時に確実に読み込まれるよう、`main` で `mi_version()` を呼ぶか、`/include:mi_version` を使う | `mimalloc-dll.vcxproj` を `MI_MALLOC_OVERRIDE` 付きでビルドし、`mimalloc.dll.lib` をリンクする。`heapsys.cpp` に `#pragma comment( linker, "/include:mi_version" )` を書いた（起動時にも `PrintHeapStats` が `mi_version()` を呼ぶ） |
| 3. `mimalloc-redirect.dll` を、実行時に `mimalloc.dll` と同じフォルダーに置く | `mimalloc-dll.vcxproj` の出力先を exe と同じ `bin\x64\<構成>\` にし、ビルド後に `mimalloc-redirect.dll` をそこへコピーする |
| 4. `mimalloc.dll` を、exe のインポート一覧のできるだけ前に置く（`minject -l <exe>` で確かめられる） | `mimalloc.dll.lib` を `AdditionalDependencies` の**先頭**に置いた。【実測】置かないと `opengl32.dll` などが先に `ucrtbase.dll` を読み込み、置き換えに失敗した（3-2 を参照） |

### 公式が示す方法と、Marionette の実装の対応

| 公式が示す方法 | 根拠 | Marionette の実装 |
|---|---|---|
| `ide/vs2022/mimalloc.sln` の `mimalloc-override-dll` プロジェクトで、置き換え用の DLL をビルドする | 【公式】README「Building › Windows」、build.html「Windows」 | `mimalloc-override-dll.vcxproj` と同じソース一覧・定義で、`ThirdParty/mimalloc/mimalloc-dll.vcxproj` を作った（3-1） |
| CMake でビルドする場合は `-DMI_OVERRIDE=ON`（既定で ON） | 【公式】README「Cmake with Visual Studio」・「Dynamic Override on Windows」の 2. | CMake は使わない |
| `mimalloc-test-override` プロジェクトが使い方の例 | 【公式】README「Dynamic Override on Windows」の 2. | 【ソース】`mimalloc-override-test.vcxproj` は `mimalloc-override-dll.vcxproj` を ProjectReference で参照し、`test/main-override.cpp` は `mimalloc.h` と `mimalloc-new-delete.h` を include している。Marionette も同じ形 |

---

## 1-2. 前提と方針

### 前提

- Visual Studio 2026（プラットフォームツールセット `v145`）
- x64 のみ（Marionette は GameInput が 64bit 専用のため、構成は x64 Debug / Release の2つ）
- C++20（`<LanguageStandard>stdcpp20</LanguageStandard>`）、`/permissive-`（`ConformanceMode=true`）
- ソースは UTF-8 で、`/utf-8` を付けている
- CRT は既定の動的リンク（Debug は `/MDd`、Release は `/MD`）

### 動的オーバーライドにした理由

- **【公式】** 公式は、標準の `malloc` を置き換えるなら動的オーバーライドを推奨しています（README「Dynamic override」：「This is the recommended way to override the standard malloc interface.」）。Windows では、`/MD` の CRT を使うプログラムで、ほかの DLL やライブラリからの呼び出しも含めて置き換えられます（「Dynamic Override on Windows」）。
- **【判断】** Marionette は CRT が `/MD`・`/MDd` なので、公式の4つの要件をそのまま満たせます。静的な置き換え（`/MT` と `.obj`）は `/MTd` に対応しておらず（【公式】README「Static override」）、Debug でも DLL にするという依頼に合いません。
- **【判断】** 「new/delete だけを mimalloc にして、DLL は普通にリンクする」こと（`MI_MALLOC_OVERRIDE` を付けずにビルドした DLL）もできます。ただし CRT の `malloc` は置き換わらず、DLL にする利点が少ないので採りませんでした。

---

## 2. mimalloc のソースと redirect モジュールを配置する

**根拠:** 【公式】ソースは GitHub から取得する（公式サイト build.html「Building」）。`mimalloc-redirect.dll` は上流の `bin/` にあり、x64 用は `mimalloc-redirect.dll`（bin/readme.md「Other Platforms」）。【判断】版の選び方（リリースから少し経った版）と、写すファイルの範囲は自分で決めた。

1. 上流のリポジトリから、使いたい版のタグを取得します。リリース直後の版は避け、出てから少し経った版を選びます。Marionette では、作業時点で1か月ほど前に出ていた **v3.6.1** を使いました。

   ```bash
   git clone --depth 1 --branch v3.6.1 https://github.com/microsoft/mimalloc.git mimalloc-src
   git -C mimalloc-src rev-parse HEAD   # コミットを控える
   ```

2. 次を `ThirdParty/mimalloc/` にそのまま写します。中身には手を加えません。
   - `include/`（`mimalloc.h`、`mimalloc-new-delete.h`、`mimalloc-stats.h`、`mimalloc/` 以下など）
   - `src/`（全部。単独ではコンパイルしないファイルも、ほかのファイルから `#include` されるので必要です）
   - `LICENSE`（MIT ライセンス。配布物に含める）
   - `bin/mimalloc-redirect.dll`・`bin/mimalloc-redirect.lib`・`bin/readme.md`（x64 用だけ。32bit 用・arm64 用・`minject` は写していません）

   `test/`・`ide/`・`cmake/` は要りません。ソースの一覧を確かめる時は、取得したリポジトリの `ide/vs2022/mimalloc-override-dll.vcxproj` を見ます（3-1 を参照）。

3. Marionette の `.gitignore` は `bin/`・`*.dll`・`*.lib` を除外しているので、redirect のファイルだけ例外にします。

   ```text
   # mimalloc-redirect（上流 v3.6.1 の bin/ から同梱。動的オーバーライドに必要）
   !ThirdParty/mimalloc/bin/
   !ThirdParty/mimalloc/bin/*.dll
   !ThirdParty/mimalloc/bin/*.lib
   ```

4. **ライセンス（【判断】）:** `mimalloc-redirect.dll` はソースが公開されていない、ビルド済みのバイナリです。`bin/readme.md` には、別のライセンスの記載はありません。リポジトリ全体に付いている `LICENSE`（MIT）の対象と判断して同梱しています。配布する時は `LICENSE` も一緒に置いてください。

5. `ThirdParty/mimalloc/VERSION.txt` に、版・コミット・組み込み方を書いておきます。

---

## 3. プロジェクトの設定

### 3-1. DLL のプロジェクト（`ThirdParty/mimalloc/mimalloc-dll.vcxproj`）

**根拠:**
- 【公式】Windows では `ide/vs2022/mimalloc.sln` の `mimalloc-override-dll` プロジェクトが、malloc を置き換える DLL を作る（README「Building › Windows」、build.html「Windows」）。
- 【ソース】下の設定は、v3.6.1 の `ide/vs2022/mimalloc-override-dll.vcxproj` の x64 の設定に合わせた。
  - ソース一覧：`mimalloc-lib.vcxproj` と同じ
  - 定義：`MI_OPT_FREE=1;MI_SHARED_LIB;MI_SHARED_LIB_EXPORT;MI_MALLOC_OVERRIDE`
  - リンク：`..\..\bin\mimalloc-redirect.lib`
  - インポートライブラリ：`$(OutDir)$(TargetName).dll.lib`
  - ビルド後：`COPY /Y ...\bin\mimalloc-redirect.dll "$(OutputPath)"`
  - 名前：Debug / Release とも `mimalloc`
- 【判断】上流のプロジェクトをそのまま使わずに自分のプロジェクトを作ったのは、ツールセット（v145）・構成（x64 だけ）・出力先をアプリに合わせるため。

要点は次のとおりです（全体は実ファイルを見てください）。

```xml
<PropertyGroup Label="Configuration">
  <ConfigurationType>DynamicLibrary</ConfigurationType>
  <PlatformToolset>v145</PlatformToolset>
  <CharacterSet>Unicode</CharacterSet>
</PropertyGroup>
<!-- UseDebugLibraries：Debug は true（/MDd）、Release は false（/MD）。アプリと同じ -->
...
<PropertyGroup>
  <!-- DLL は Marionette.exe と同じフォルダーに出す（実行時に exe の隣に必要なため）。
       上流と同じく、Debug / Release とも名前は mimalloc.dll、インポートライブラリは mimalloc.dll.lib -->
  <OutDir>$(MSBuildThisFileDirectory)..\..\bin\$(Platform)\$(Configuration)\</OutDir>
  <IntDir>$(MSBuildThisFileDirectory)..\..\obj\$(Platform)\$(Configuration)\mimalloc-dll\</IntDir>
  <TargetName>mimalloc</TargetName>
  <TargetExt>.dll</TargetExt>
</PropertyGroup>
<ItemDefinitionGroup>
  <ClCompile>
    <CompileAs>CompileAsCpp</CompileAs>
    <LanguageStandard>stdcpp17</LanguageStandard>
    <AdditionalOptions>/Zc:__cplusplus %(AdditionalOptions)</AdditionalOptions>
    <ConformanceMode>Default</ConformanceMode>
    <WarningLevel>Level3</WarningLevel>
    <AdditionalIncludeDirectories>$(MSBuildThisFileDirectory)include;%(AdditionalIncludeDirectories)</AdditionalIncludeDirectories>
    <!-- 上流の mimalloc-override-dll と同じ。MI_MALLOC_OVERRIDE で CRT の malloc 系を置き換える入口を作る -->
    <PreprocessorDefinitions>MI_OPT_FREE=1;MI_SHARED_LIB;MI_SHARED_LIB_EXPORT;MI_MALLOC_OVERRIDE;%(PreprocessorDefinitions)</PreprocessorDefinitions>
  </ClCompile>
  <Link>
    <SubSystem>Windows</SubSystem>
    <GenerateDebugInformation>true</GenerateDebugInformation>
    <!-- CRT の malloc を mimalloc に向け直す mimalloc-redirect.dll のインポートライブラリ（上流の bin/ から同梱） -->
    <AdditionalDependencies>$(MSBuildThisFileDirectory)bin\mimalloc-redirect.lib;%(AdditionalDependencies)</AdditionalDependencies>
    <ImportLibrary>$(OutDir)$(TargetName).dll.lib</ImportLibrary>
    <ProgramDatabaseFile>$(OutDir)$(TargetName).dll.pdb</ProgramDatabaseFile>
  </Link>
  <PostBuildEvent>
    <!-- mimalloc-redirect.dll は実行時に mimalloc.dll と同じフォルダーに必要 -->
    <Command>COPY /Y "$(MSBuildThisFileDirectory)bin\mimalloc-redirect.dll" "$(OutDir)"</Command>
  </PostBuildEvent>
</ItemDefinitionGroup>
<!-- Debug：Optimization=Disabled、_DEBUG（MI_DEBUG は指定しない＝既定の 2）
     Release：MaxSpeed・FunctionLevelLinking・IntrinsicFunctions・BufferSecurityCheck=false・/GL なし、NDEBUG -->
```

ソースの一覧は、付録 A の静的ライブラリと同じ27ファイルです（`free.c`・`alloc-override.c`・`prim/windows/prim.c` は単独ではコンパイルしない）。

各定義の意味は次のとおりです。

- **`MI_SHARED_LIB` と `MI_SHARED_LIB_EXPORT`:** 【ソース】`mimalloc.h` 40〜46行目で、`mi_` の API が `__declspec(dllexport)` になります。
- **`MI_MALLOC_OVERRIDE`:** 【ソース】`alloc-override.c`（`alloc.c` から `#include`）で、`malloc` などの置き換えの入口が作られます。
- **redirect との連携:** 【ソース】`MI_SHARED_LIB` があり `MI_WIN_NOREDIRECT` がない時、`src/prim/windows/prim.c` に redirect モジュールと連携する関数ができます（1234〜1268行目）。`_mi_redirect_entry` と、`mimalloc-redirect.dll` の `mi_allocator_init` の呼び出しです。

#### 上流の構成から変えた点

| 項目 | 上流（`mimalloc-override-dll.vcxproj`） | Marionette | 理由 |
|---|---|---|---|
| ツールセット | v143 | v145 | アプリに合わせる |
| 構成 | Win32 / x64 / ARM64 / ARM64EC | x64 Debug / Release | アプリに合わせる |
| 言語 | C++20 | **C++17** | 上流の CMake ビルドも C++17（【ソース】`CMakeLists.txt` 5行目）。v145 では C++20 だと `src/prim/os.c` 43行目でエラーになる（【実測】付録 A の「C++17 にする理由」） |
| `MI_DEBUG`（Debug） | 4 | 指定しない（既定の 2） | 公式の既定（CMake のデバッグビルド）が 2（【公式】group__build__options.html）。重い検査はゲームの Debug 実行に向かない |
| 出力先 | `out/msvc-x64/<構成>/` | `bin/x64/<構成>/`（exe と同じ） | 実行時に exe の隣に要るので、コピーせずに済むように |
| redirect のコピー先 | `$(OutputPath)` | `$(OutDir)`（同じフォルダー） | 同じ |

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
    <!-- mimalloc のヘッダー。本体は ThirdParty/mimalloc/mimalloc-dll.vcxproj の DLL をリンクする（heapsys.h 参照） -->
    <AdditionalIncludeDirectories>$(MSBuildProjectDirectory)\ThirdParty\mimalloc\include;%(AdditionalIncludeDirectories)</AdditionalIncludeDirectories>
    ...
  </ClCompile>
</ItemDefinitionGroup>
```

- **`MI_SHARED_LIB` は定義しない（【ソース】【判断】）:** アプリ側では `MI_SHARED_LIB` を定義していません。定義しないと `mi_` の関数は `__declspec(dllimport)` なしで宣言されますが、インポートライブラリ経由で呼べます。公式のテストの `mimalloc-override-test.vcxproj` も定義していません。

#### `mimalloc.dll.lib` をリンクの先頭に置く（重要）

```xml
<Link>
  ...
  <!-- mimalloc.dll.lib をいちばん先に渡し、mimalloc.dll を exe のインポートの先頭にする。
       後ろにすると opengl32.dll などが先に ucrtbase.dll を読み込み、mimalloc-redirect が
       「initialized after ucrtbase.dll」となって CRT の malloc を置き換えられない
       （公式 README「Dynamic Override on Windows」の 4.）。.lib は mimalloc-dll の出力先にできる -->
  <AdditionalDependencies>$(MSBuildProjectDirectory)\bin\$(Platform)\$(Configuration)\mimalloc.dll.lib;opengl32.lib;glu32.lib;%(AdditionalDependencies)</AdditionalDependencies>
</Link>
...
<ItemGroup>
  <!-- mimalloc の DLL。ビルドの順番を決めるためだけに参照する（Marionette より先にビルドされる）。
       インポートライブラリは自動リンクせず（LinkLibraryDependencies=false）、上の AdditionalDependencies の
       先頭で渡す。mimalloc.dll と mimalloc-redirect.dll は exe と同じフォルダー（bin/x64/構成名）に出る -->
  <ProjectReference Include="ThirdParty\mimalloc\mimalloc-dll.vcxproj">
    <Project>{2D7B9C64-5E13-4A8F-B0C2-71E4F6A3D985}</Project>
    <LinkLibraryDependencies>false</LinkLibraryDependencies>
  </ProjectReference>
</ItemGroup>
```

- **【公式】** `mimalloc.dll` は、exe のインポート一覧のできるだけ前に置く必要があります（README「Dynamic Override on Windows」の 4.）。
- **【実測】** 最初は ProjectReference の自動リンク（既定）に任せていました。その場合、`mimalloc.dll.lib` は `opengl32.lib`・`glu32.lib` などより後ろに渡されます。
  - `dumpbin /dependents` で見ると、インポートの順は `OPENGL32.dll, GLU32.dll, KERNEL32.dll, USER32.dll, GDI32.dll, mimalloc.dll, ...` で、`mimalloc.dll` は6番目でした。
  - この状態で `MIMALLOC_VERBOSE=1` を付けて起動すると、次のように出て、CRT の `malloc` は置き換わりませんでした。

  ```text
  mimalloc-redirect: error: mimalloc-redirect.dll seems to be initialized after ucrtbase.dll
    (hint: try to link with the mimalloc library earlier on the command line?)
  mimalloc-redirect: warning: standard malloc is _not_ redirected! -- using regular malloc/free. (v1.3.3)
  ```

- **【実測】** そこで ProjectReference の自動リンクを止めて（`LinkLibraryDependencies=false`）、`mimalloc.dll.lib` を `AdditionalDependencies` の先頭で渡しました。インポートの先頭が `mimalloc.dll` になり、「malloc is redirected.」と出るようになりました。
- **【実測】** インクリメンタルリンク（Debug）は、前のインポートの順を引き継ぐことがあります。この設定を変えた後は、一度リビルド（`-t:Rebuild`）してください。リビルドするまで、Debug だけ順番が直りませんでした。
- **【公式】** 実行時に `mimalloc.dll` を確実に読み込ませるため、`main` で `mi_version()` などを呼ぶか、`/include:mi_version` を使います（同じ節の 2.）。Marionette は `heapsys.cpp` に `#pragma comment( linker, "/include:mi_version" )` を書いています（起動ログでも `mi_version()` を呼んでいます）。

#### `/Zc:__cplusplus` が必要な理由

MSVC は `/Zc:__cplusplus` を付けないと、`/std:c++20` でも `__cplusplus` を `199711L` にします。`mimalloc-new-delete.h` は、aligned 版の new/delete（`std::align_val_t` を取るもの）を次の `#if` で囲んでいます。

```cpp
#if (__cplusplus > 201402L && defined(__cpp_aligned_new))   // 50行目（v3.6.1）
  ... aligned 版の operator new / delete（52〜62行目）...
#endif
```

`/Zc:__cplusplus` がないとこの条件が偽になり、aligned 版は `mimalloc-new-delete.h` からは定義されません（【ソース】【実測】）。

確認方法：プロジェクトと同じオプションで、次の1行を `cl /EP /std:c++20 /permissive- [/Zc:__cplusplus]` にかけ、`__cplusplus` の値を見ます。

```cpp
CPLUS __cplusplus
```

### 3-3. ソリューション（`Marionette.sln`）

mimalloc-dll をソリューションに追加し、x64 Debug / Release の構成を対応させます。

```text
Project("{8BC9CEB8-8B4A-11D0-8D11-00A0C91BC942}") = "mimalloc-dll", "ThirdParty\mimalloc\mimalloc-dll.vcxproj", "{2D7B9C64-5E13-4A8F-B0C2-71E4F6A3D985}"
EndProject
...
	GlobalSection(ProjectConfigurationPlatforms) = postSolution
		{2D7B9C64-5E13-4A8F-B0C2-71E4F6A3D985}.Debug|x64.ActiveCfg = Debug|x64
		{2D7B9C64-5E13-4A8F-B0C2-71E4F6A3D985}.Debug|x64.Build.0 = Debug|x64
		{2D7B9C64-5E13-4A8F-B0C2-71E4F6A3D985}.Release|x64.ActiveCfg = Release|x64
		{2D7B9C64-5E13-4A8F-B0C2-71E4F6A3D985}.Release|x64.Build.0 = Release|x64
```

ビルドの順番は ProjectReference から決まります（`LinkLibraryDependencies=false` でも、先にビルドされます）。

```powershell
msbuild Marionette.sln -t:Marionette -p:Configuration=Release -p:Platform=x64   # ソリューション経由（mimalloc-dll も先にビルドされる）
msbuild Marionette.vcxproj -p:Configuration=Release -p:Platform=x64             # プロジェクト単体でも同じ
```

ビルドすると、`bin\x64\<構成>\` に次ができます。

| ファイル | 作られ方 |
|---|---|
| `Marionette.exe` | アプリ本体 |
| `mimalloc.dll` | mimalloc-dll のビルド |
| `mimalloc.dll.lib` | mimalloc-dll のビルド（インポートライブラリ） |
| `mimalloc.dll.pdb` | mimalloc-dll のビルド |
| `mimalloc-redirect.dll` | mimalloc-dll のビルド後処理でコピー |

配布する時は、`Marionette.exe`・`mimalloc.dll`・`mimalloc-redirect.dll` を同じフォルダーに置きます。

---

## 4. グローバルな new / delete を置き換える

### 公式の説明

- **【公式】** C++ では、グローバルな `new` / `delete` も mimalloc にすることが推奨されています。`mimalloc-new-delete.h` を、プロジェクトの**1つのソースファイルでだけ** include します（README「Using the Library」、公式サイト using.html「C++」）。
- **【公式】** Windows で動的な置き換え（DLL）を使う場合も、C++ では同じく `mimalloc-new-delete.h` を1つのソースファイルで include することが推奨されています（README「Dynamic Override on Windows」の末尾、bin/readme.md）。【ソース】公式のテスト `test/main-override.cpp` も、`mimalloc.h` と `mimalloc-new-delete.h` の両方を include しています。Marionette の DLL 方式もこの形です。
- **【公式】** 公式サイト（v3.7）は、静的な置き換え（`mimalloc.o` をリンクする方法）の時は、すでに演算子が定義されるので `mimalloc-new-delete.h` を include しないように、と書いています（`-DMI_OVERRIDE_CXX=OFF` でビルドした時を除く。using.html「C++」）。v3.7 の README にも同じ趣旨の注記があります（「Static override」）。**v3.6.1 の README にはこの注記はありません。** Marionette は静的な置き換え（`.obj`）を使っていないので、`mimalloc-new-delete.h` の include は今のままで公式の説明と矛盾しません。

### Marionette での書き方

`heapsys.cpp`（1つの翻訳単位）でだけ、次のように include しています。

```cpp
#include <mimalloc.h>
#include <mimalloc-stats.h>

// グローバルな operator new / delete を全て mimalloc に置き換える。
// 定義が重複しないよう、このファイル（1つの翻訳単位）だけで include する。
#include <mimalloc-new-delete.h>
```

- **【ソース】** `mimalloc-new-delete.h` は、置き換え用の `operator new` / `operator delete` の**定義**を含んでいます。2つ以上の `.cpp` で include すると、リンク時に定義が重複します。
- **【ソース】** v3.6.1 の `mimalloc.dll`（`MI_MALLOC_OVERRIDE` 付き）も静的ライブラリも、C++ の new/delete は `mimalloc-new-delete.h` で定義します（`alloc-override.c` の C++ の部分は Windows の DLL では使われない）。【実測】DLL 方式で `heapsys.cpp` に include したまま、二重定義のエラーなくリンクでき、`new` が mimalloc を通った。

### 有効になる20種類

`/Zc:__cplusplus` を付けた状態では、次の20種類が有効になります（**【ソース】** v3.6.1 の `include/mimalloc-new-delete.h`。行番号もこの版のもの）。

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
- 52〜62行目は `#if (__cplusplus > 201402L && defined(__cpp_aligned_new))` の中にあるので、`/Zc:__cplusplus` がないと無効になります（3-2 を参照）。**【実測】** 静的リンクの時、`/Zc:__cplusplus` なしでは aligned の `new` が mimalloc を通りませんでした。
- **【公式】** 公式サイトの「List of Overrides」（overrides.html）にも、置き換わる C++ の演算子として、通常版・nothrow 版・aligned 版の `new` と `delete` が並んでいます。

### CRT の malloc / free の扱い

- **【公式】** Windows で CRT の `malloc` / `free` まで置き換える方法は、2つあります。
  1. **動的な置き換え（Marionette の今の方式）**（README「Dynamic Override on Windows」、bin/readme.md「Windows Override」）：CRT を DLL（`/MD` か `/MDd`）で使い、`mimalloc.dll`（`MI_OVERRIDE=ON`）の `mimalloc.dll.lib` をリンクし、`mimalloc-redirect.dll` を `mimalloc.dll` と同じフォルダーに置き、`mimalloc.dll` をインポートの前の方に置きます。redirect のモジュールが、(動的な) C ランタイムを通る `malloc` / `free` の呼び出しを、ほかの DLL やライブラリからのものも含めて mimalloc に向け直します。公式はこちらを推奨の方法としています（「Dynamic override」）。
  2. **静的な置き換え**（README「Static override」の Note、overrides.html「Static override」）：静的 CRT の Release（`/MT`）と、静的な `mimalloc(-debug).obj` をリンクします。`/MTd` には対応していません。
- **【公式】** 置き換えを実行時に止めるには `MIMALLOC_DISABLE_REDIRECT=1`、置き換えが効いたかを確かめるには `MIMALLOC_VERBOSE=1` を使います（README「Dynamic Override on Windows」）。
- **【実測】** Marionette（Debug / Release）では、次が mimalloc から確保されることを、`mi_is_in_heap_region` で確かめました。
  - `std::malloc`・`std::calloc`・`std::realloc`
  - `_aligned_malloc`・`_strdup`
  - `std::string`・`std::vector` の中身
- **【判断】** CRT の `malloc` も mimalloc になったので、`malloc` で確保したものを `memsys::Free` で解放しても、今は動きます。ただし、静的ライブラリ方式（付録 A）に戻すと CRT の `malloc` は置き換わらず、動かなくなります。どちらでも動くように、C 形式の確保は今までどおり heapsys の関数（`memsys::Malloc` など）を使い、`malloc` と `memsys::Free` を混ぜないでください。
- **【公式】** 公式の推奨の使い方は「`<mimalloc.h>` を include し、ライブラリをリンクして、確保には `mi_malloc` の API を使う」ことです（README「Using the Library」）。heapsys はこの使い方に当たります。

---

## 5. アロケータ層 heapsys

**根拠:** 【公式】公式の推奨の使い方は、`<mimalloc.h>` を include し、確保に `mi_malloc` の API を使うこと（README「Using the Library」）。STL 用には公式の `mi_stl_allocator<T>` もある（同じ節、group__cpp.html）。【判断】mimalloc の名前をアプリのコードに出さないよう、薄い層（heapsys）で包み、STL 用のアロケータも自前（`memsys::HeapAllocator<T>`）にした。DLL 方式では CRT の `malloc` も mimalloc になるが、静的ライブラリ方式に戻しても同じコードで動くよう、heapsys は今までどおり使う。`mi_stl_allocator<T>` をそのまま使ってもかまわない。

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

**根拠:** この章の設計（塊方式）は【判断】です。mimalloc のアリーナについての記述だけ【公式】で確かめています。

もともとの memsys は、起動時に `VirtualAlloc( MEM_RESERVE )` で 1 GiB のアドレス空間を予約し、使った分だけ `MEM_COMMIT` するアリーナでした。これを heapsys（mimalloc）の上に載せ替えました。公開 API（`Allocate` / `Mark` / `ResetTo` / `New` / `NewArray` / `Pool` / `ObjectPool`）の意味は変えていません。

### なぜ塊方式にしたか

- **【公式】** mimalloc 自身も、大きな領域（ふつう 1 GiB 以上の「アリーナ」）を OS から予約し、その中から確保しています（公式サイト group__arenas.html「Detailed Description」、README「Environment Options」の `MIMALLOC_ARENA_EAGER_COMMIT`）。Windows では、アリーナは既定では最初にまとめてコミットせず、必要な分だけコミットします（`MIMALLOC_ARENA_EAGER_COMMIT=2` が既定で、オーバーコミットのある OS でだけ最初にコミットする。同じ節）。
- **【公式】** アプリから、OS のメモリを予約して専用のアリーナにする API もあります。`mi_reserve_os_memory_ex(size, commit, allow_large, exclusive, &arena_id)` で予約し、`mi_heap_new_in_arena(arena_id)` で、そのアリーナからだけ確保するヒープを作れます（group__arenas.html）。**【ソース】** v3.6.1 の `mimalloc.h` にも、この2つは宣言されています。
- **【判断】** 一方で、`mi_malloc` などで 1 GiB を1回で確保すると、返ってきた領域はすぐ使える必要があるので、その分はコミットされると考えています（公式の資料では確かめていません）。従来の memsys は「1 GiB を1回で予約し、先頭から詰めて使った分だけコミットする」作りでした。これを `mi_malloc` の1回の確保に置き換えるとコミットが増えてしまうので、必要な時だけ塊を足す方式にしました。
- **【判断】** 上の専用のアリーナ（`mi_reserve_os_memory_ex` を `commit=false` で予約し、`mi_heap_new_in_arena` で確保する）を使えば、mimalloc の中で予約とコミットを分けられる可能性があります。ただし、memsys の「通しの位置で Mark / ResetTo する」使い方にそのまま合うかは確かめていません。今の塊方式は動いているので、変えていません。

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

**根拠:** 【実測】この章の例は、すべて実際にビルドして動かした。new/delete を `mimalloc-new-delete.h` で置き換えることと、`mi_is_in_heap_region` は【公式】の機能（README「Using the Library」、公式サイトの API 一覧）。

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
    void *c = std::malloc( 16 );            // DLL の動的オーバーライドが効いていれば mimalloc から確保される
    std::printf( "new Particle: %d, new int: %d, std::malloc: %d (malloc redirected: %d)\n",
                 IsFromMimalloc( p ), IsFromMimalloc( n ), IsFromMimalloc( static_cast<char *>( c ) ),
                 static_cast<int>( mi_is_redirected() ) );
    std::free( c );
    delete n;
    delete p;
}
```

【実測】DLL 方式（動的オーバーライドが効いている時）では、実行すると `new Particle: 1, new int: 1, std::malloc: 1 (malloc redirected: 1)` と出ます。静的ライブラリ方式では `std::malloc: 0 (malloc redirected: 0)` になります。`mi_is_redirected()` は、CRT の `malloc` が mimalloc に置き換わっているかを返す公開 API です（【ソース】`mimalloc.h` 338行目）。アリーナから確保したもの（例6）も mimalloc の塊の中にあるので、`1` になります。

---

## 8. 動作確認の方法

**根拠:** 【公式】`MIMALLOC_VERBOSE=1` で置き換えが効いたかを確かめられる（README「Dynamic Override on Windows」）。`MIMALLOC_SHOW_STATS=1` で終了時に統計が出る（README「Environment Options」、公式サイト environment.html）。インポートの順は `minject -l <exe>` で確かめられる（README 同上の 4.）。この章の方法は、すべて【実測】で試している。

### ビルド

`bin\x64\<構成>\` に、`Marionette.exe`・`mimalloc.dll`・`mimalloc.dll.lib`・`mimalloc-redirect.dll` ができていることを確かめます（3-3 の表）。

### インポートの順（いちばん大事）

```powershell
dumpbin /dependents bin\x64\Release\Marionette.exe
```

`Image has the following dependencies:` の**先頭**が `mimalloc.dll` になっていることを確かめます。【実測】今の設定では、次のようになります。

```text
Release : mimalloc.dll, OPENGL32.dll, GLU32.dll, KERNEL32.dll, USER32.dll, GDI32.dll, MSVCP140.dll, GameInput.dll, ...
Debug   : mimalloc.dll, OPENGL32.dll, GLU32.dll, KERNEL32.dll, USER32.dll, GDI32.dll, MSVCP140D.dll, GameInput.dll, ...
```

`mimalloc.dll` 自身の依存（`dumpbin /dependents bin\x64\Release\mimalloc.dll`）の先頭は、`mimalloc-redirect.dll` です。

### 置き換えが効いているか（`MIMALLOC_VERBOSE=1`）

```powershell
$env:MIMALLOC_VERBOSE = '1'; .\bin\x64\Release\Marionette.exe
```

【実測】効いている時は、標準エラー出力に次の行が出ます。

```text
mimalloc: malloc is redirected.
```

効いていない時は、次のように出ます（3-2 を参照）。

```text
mimalloc-redirect: error: mimalloc-redirect.dll seems to be initialized after ucrtbase.dll
mimalloc-redirect: warning: standard malloc is _not_ redirected! -- using regular malloc/free. (v1.3.3)
```

【ソース】このメッセージは `src/heap/process.c` の552行目（`if (_mi_is_redirected()) _mi_verbose_message("malloc is redirected.\n");`）と、redirect のモジュールが出します。

### 起動ログ

`memsys::PrintStats()` は、起動時と終了時に `heapsys::PrintHeapStats()` も呼びます。`PrintHeapStats` は、置き換えが効いているか（`mi_is_redirected()`）も出します。

```text
memsys: limit 1024 MiB, allocated from mimalloc 81920 KiB
memsys:   frame      used 0 KiB (peak 0 KiB) / from mimalloc 16384 KiB in 1 chunks / limit 16384 KiB
memsys:   pool       used 0 KiB (peak 0 KiB) / from mimalloc 0 KiB in 0 chunks / limit 65536 KiB
memsys:   persistent used 0 KiB (peak 0 KiB) / from mimalloc 65536 KiB in 1 chunks / limit 966656 KiB
heapsys: mimalloc 3.6.1 allocated 99639 KiB (peak 99639 KiB), process commit 132484 KiB (peak 132484 KiB), malloc redirected: yes
```

- **`malloc redirected: yes`:** 動的オーバーライドが効いています（`no` なら効いていません）。
- **`allocated`（【実測】）:** 静的ライブラリの時より増えます（Release で約 81.0 MiB → 約 97 MiB）。CRT の `malloc` を使うもの（OpenGL のドライバーや GameInput など、プロセスの中のほかのモジュール）も、mimalloc から確保するようになったためです（【判断】内訳は調べていません）。

### `MIMALLOC_SHOW_STATS=1`

環境変数 `MIMALLOC_SHOW_STATS=1` を付けて起動すると、終了時に mimalloc の統計が標準エラー出力に出ます（PowerShell では `$env:MIMALLOC_SHOW_STATS = '1'`）。

- `bin H` は大きなブロックの行で、memsys の塊3つ（frame・persistent・pool）です。
- 小さなビン（`bin S`）は、new/delete と、置き換わった `malloc` 経由の確保です。

### new / CRT の malloc が mimalloc を通るか

7章の例7と同じ方法で、一時的なテストで確かめます（リポジトリには入れません）。テストの exe の隣に `mimalloc.dll` と `mimalloc-redirect.dll` を置き、リンクでは `mimalloc.dll.lib` を最初に渡します。

```powershell
cl /EHsc /MD /O2 /std:c++20 /permissive- /utf-8 /Zc:__cplusplus /I. /IThirdParty\mimalloc\include test.cpp heapsys.cpp /link bin\x64\Release\mimalloc.dll.lib
# Debug なら /MDd /D_DEBUG と bin\x64\Debug\mimalloc.dll.lib
```

【実測】Debug / Release とも、次の12件すべてが `mi_is_in_heap_region` = `true` で、`mi_is_redirected()` も `true` でした。
- `new int`・`new int[100]`
- aligned の `new`（64 バイト境界・256 バイト境界の配列）・nothrow の aligned `new`
- `std::malloc`・`std::calloc`・`std::realloc`
- `_aligned_malloc( 1000, 128 )`・`_strdup`
- `std::string`・`std::vector<int>`

### 何度も起動して、終了まで問題がないか

【実測】Debug / Release を、`MIMALLOC_VERBOSE=1` を付けて30回起動しました（うち14回は `MIMALLOC_SHOW_STATS=1` も付けた）。

- 30回すべてで、置き換えが効いていました（「malloc is redirected.」）。
- 終了コードは 0 で、終了時の統計まで出力されました。
- Windows のイベントログに、クラッシュの記録はありませんでした。

---

## 9. 注意点・既知の問題・版の上げ方

### 注意点

- **【公式】** `mimalloc.dll` は、exe のインポートのできるだけ前に置きます（3-2）。リンクするライブラリを足す時は、`mimalloc.dll.lib` が先頭のままか確かめてください。【実測】インクリメンタルリンクは前の順を引き継ぐことがあるので、順番に関わる変更の後はリビルドしてください。
- **【公式】** `mimalloc-redirect.dll` は、実行時に `mimalloc.dll` と同じフォルダーに必要です。exe を別の場所にコピーして動かす時も、3つ（exe・`mimalloc.dll`・`mimalloc-redirect.dll`）を一緒に置きます。
  - **【判断】** `mimalloc.dll` が見つからなければ、exe は起動しません。
  - **【判断】** `mimalloc-redirect.dll` だけが無い場合も、`mimalloc.dll` が読み込めず起動しないはずです（確かめてはいません）。
- **【公式】** 置き換えだけを止めて試したい時は、`MIMALLOC_DISABLE_REDIRECT=1` を付けて起動します（README「Dynamic Override on Windows」）。
- **【公式】** `mimalloc-new-delete.h` は、必ず1つのソースファイルでだけ include します（README「Using the Library」「Dynamic Override on Windows」）。
- **【ソース】【実測】** `/Zc:__cplusplus` を外すと、aligned 版の new/delete は `mimalloc-new-delete.h` から定義されなくなります。
  - **【判断】** 動的オーバーライドの時は、CRT の aligned 確保も mimalloc に向け直されるので、結果としては mimalloc を通るかもしれません（確かめていません）。それでも付けておいてください。
- **【判断】** CRT の `malloc` と heapsys の関数を混ぜないでください（4章）。
- **【判断】** mimalloc-dll とアプリの CRT（`/MDd`・`/MD`）は揃えてください。`UseDebugLibraries` を構成ごとにアプリと同じにしておけば揃います。
- **【公式】** Windows での初期化方法の既定は `CRT_TLS` です（公式サイト group__build__options.html の `MI_WIN_INIT`）。DLL の場合は、DLL の読み込み・切り離しの時に初期化・終了処理が動きます（【ソース】`src/prim/windows/prim.c`）。

### 既知の問題

1. **`MIMALLOC_SHOW_STATS=1` の時に、終了時に落ちることがあった（静的リンクの時に2回。DLL 方式では未発生）**
   - 静的リンク（`static.c`・静的ライブラリ）だった時の動作確認で、約35回起動したうち2回、どちらも Release で起きました。
   - 1回目は `gameinputredist.dll` の中、2回目は mimalloc の `mi_process_unwind_once`（`src/heap/process.c:674`）の中でした。2回目は、終了時の統計出力（`MIMALLOC_SHOW_STATS` の時だけ動く）の中です。**【ソース】** 上流のソースのコメントにも、ここは解放済みの thread_locals に触る可能性があると書かれています。
   - DLL 方式では、`MIMALLOC_SHOW_STATS=1` を付けた14回を含む30回で起きていません。クラッシュダンプは `%LOCALAPPDATA%\CrashDumps\Marionette.exe.*.dmp` に残っています。
2. **標準出力をリダイレクトして起動すると、まれに出力が全部消える（mimalloc を入れる前からある）**
   - 静的リンクの時と、mimalloc を入れる前のコミット（6cacb72）では、15回中3〜6回起きていました。終了コードは 0 で、クラッシュの記録もありません。
   - 【実測】DLL 方式の30回では起きていませんが、出力の受け取り方を変えた（別スレッドで最後まで読む）ので、比べられません。原因は調べていません。

### mimalloc の版を上げる手順

1. 新しい版のタグを取得し、`ThirdParty/mimalloc/` の `include/`・`src/`・`LICENSE` と、`bin/mimalloc-redirect.dll`・`bin/mimalloc-redirect.lib`・`bin/readme.md` を入れ替えます。古いファイルが残らないよう、先に消してから写します。`mimalloc-dll.vcxproj`・`mimalloc-static.vcxproj`・`VERSION.txt` は消しません。
   - 【判断】redirect のモジュールは mimalloc 本体と組で使うので、同じタグのものに揃えてください（今のものは「v1.3.3」と名乗ります）。
2. `ThirdParty/mimalloc/VERSION.txt` の版とコミットを書き換えます。
3. 新しい版の README・公式サイト・`bin/readme.md` で、次の節が変わっていないか読みます。
   - 「Dynamic Override on Windows」（4つの要件）
   - 「Using the Library」と using.html「C++」（`mimalloc-new-delete.h` の使い方）
   - group__build__options.html（`MI_OVERRIDE`・`MI_OVERRIDE_CXX`・`MI_WIN_REDIRECT`・`MI_WIN_INIT`・`MI_DEBUG` の既定値）
4. 新しい版の `ide/vs2022/mimalloc-override-dll.vcxproj` と、`mimalloc-dll.vcxproj` を比べます。
   - ソースの一覧
   - 単独でコンパイルしないファイル
   - 定義（`MI_SHARED_LIB`・`MI_MALLOC_OVERRIDE`・`MI_OPT_FREE` など）
   - リンクする redirect の `.lib`
   - ビルド後のコピー
5. x64 Debug / Release をリビルドし、エラーが無いこと、警告が増えていないことを確かめます。
6. 8章の方法で動作を確かめます。特に、インポートの順と「malloc is redirected.」を見ます。7章のプログラム例も一度ビルドして動かすと確実です。

**v3.7 系に上げる時の注意（【公式】v3.7.2 時点の README「Static override」、公式サイト using.html「C++」・group__build__options.html）:**
- `MI_OVERRIDE_CXX`（既定 ON）ができ、置き換え用のビルドが C++ の `new` / `delete` も置き換えるようになりました。プログラムが自分で定義するなら、`-DMI_OVERRIDE_CXX=OFF`（C の定義では `MI_NO_OVERRIDE_CXX`）でビルドします。
- 静的な置き換え（`mimalloc.o` / `.obj`）の時は、`mimalloc-new-delete.h` を include しない、とあります。
- **【判断】** DLL の置き換え（`MI_MALLOC_OVERRIDE` 付きの `mimalloc.dll`）で、`heapsys.cpp` の `mimalloc-new-delete.h` と定義がぶつからないかは、v3.7 の `mimalloc-override-dll.vcxproj` の定義と、公式のテスト（`test/main-override.cpp`）が `mimalloc-new-delete.h` を include しているかを見て決めてください（v3.7 では確かめていません）。

---

## 10. 以前の説明との食い違い（公式資料を読んで分かったこと）

この文書の以前の版（とその時の説明）には、公式資料と合わない、または言い過ぎの記述がありました。この版で直しています。

| 以前の説明 | 公式資料・ソースで分かったこと | 実装の変更 |
|---|---|---|
| 「CRT の `malloc` / `free` を置き換えるには、mimalloc を DLL にして `mimalloc-redirect.dll` を使う必要がある」 | `/MD` ならそのとおり（動的な置き換え）。ただし `/MT`（Release）なら、`mimalloc(-debug).obj` を静的にリンクして置き換えられる（`/MTd` は不可）（【公式】README「Static override」の Note、overrides.html） | **不要。** Marionette は `/MD` なので、CRT の `malloc` を置き換えない今の設計のまま |
| 「mimalloc は確保した領域をコミット済みで返すので、予約してから少しずつコミットする使い方はできない」 | mimalloc 自身は、アリーナを予約して必要な分だけコミットする。アプリから専用のアリーナを予約する API（`mi_reserve_os_memory_ex`・`mi_heap_new_in_arena`）もある（【公式】group__arenas.html、README「Environment Options」）。できないのは「`mi_malloc` の1回の確保の中で、少しずつコミットする」ことで、以前の書き方は言い過ぎだった | **不要。** 塊方式で動いている。専用のアリーナを使う作り方は、今後の選択肢（6章） |
| 「上流は C++20 だが、`[[likely]]` の問題で C++17 にした」 | 上流の VS プロジェクト（`mimalloc-lib.vcxproj`）は C++20 だが、上流の `CMakeLists.txt` は `CMAKE_CXX_STANDARD 17`（【ソース】5行目）。C++17 は公式の CMake ビルドと同じ | **不要** |
| 「上流の Debug は `MI_DEBUG=3`。Marionette は既定の 2」 | 3 は上流の VS プロジェクトの設定。公式の既定（CMake）は、デバッグビルドで INTERNAL（2）（【公式】group__build__options.html の `MI_DEBUG`、【ソース】`CMakeLists.txt` 438〜441行目）。Marionette の 2 は公式の既定と同じ。vcpkg のポートは FULL（3） | **不要** |
| 「Debug で統計が数 MiB 多く出るのは、デバッグ用のパディングのため（推測）」 | デバッグモードでは、すべてのオブジェクトの末尾にパディングが付く（【公式】README「Debug Mode」、group__build__options.html の `MI_PADDING`） | なし（説明だけ直した） |
| 「`src/static.c` はすべてをまとめた単一翻訳単位で、1つだけコンパイルすればよい」 | そのとおり（【公式】README「Single Source」、build.html）。上流の `CMakeLists.txt` も、Release の静的ライブラリは `src/static.c` からビルドする（【ソース】1061行目） | なし |
| （以前は触れていなかった）CMake は静的ライブラリのターゲットに `MI_STATIC_LIB` を定義する | 【ソース】`CMakeLists.txt` 1142行目。ただし v3.6.1 の `include/`・`src/` に `MI_STATIC_LIB` を参照する箇所はなかった | **不要**（揃えたい時は `mimalloc-static.vcxproj` に足してもよい） |
| （以前は触れていなかった）CMake の既定は `MI_OVERRIDE=ON` で、静的ライブラリにも `MI_MALLOC_OVERRIDE` が付く | 【ソース】`CMakeLists.txt` 10行目・1331〜1336行目。ただし `/MD`（`_DLL`）では静的な置き換えのコードは無効（`alloc-override.c` 48行目）。上流の VS プロジェクトの `mimalloc-lib` は定義していない | **不要**（Marionette は VS プロジェクトと同じく定義しない） |
| （DLL 方式で分かったこと）ProjectReference でインポートライブラリを自動リンクすれば十分 | 自動リンクだと `mimalloc.dll.lib` がほかの `.lib` より後ろになり、`mimalloc.dll` がインポートの6番目になって、置き換えに失敗した（【実測】）。公式の要件4（インポートのできるだけ前に置く）を満たすため、`.lib` を `AdditionalDependencies` の先頭で渡す必要があった（【公式】README「Dynamic Override on Windows」） | **済み**（3-2） |
| （DLL 方式で分かったこと）アプリ側で `MI_SHARED_LIB` を定義すべきか | 公式のテスト（`mimalloc-override-test.vcxproj`）は定義していない（【ソース】）。定義しなくてもインポートライブラリ経由で呼べる（【実測】） | なし |

---

## 付録 A：静的ライブラリ（.lib）で使う方法（以前の方式）

コミット e8fdeed〜4c6266d では、mimalloc を静的ライブラリとしてリンクしていました。`ThirdParty/mimalloc/mimalloc-static.vcxproj` はリポジトリに残しています（ソリューションには入れていません）。

### 静的ライブラリ方式と DLL 方式の違い

| 項目 | 静的ライブラリ | DLL（今） |
|---|---|---|
| CRT の `malloc` / `free`（`/MD`） | 置き換わらない（【公式】静的な置き換えは `/MT` と `.obj` が必要。【ソース】`alloc-override.c` は `_DLL` の時は無効） | 置き換わる |
| new / delete | `mimalloc-new-delete.h` で置き換わる | 同じ |
| 実行時に要るファイル | exe だけ | exe・`mimalloc.dll`・`mimalloc-redirect.dll` |
| リンクの順番 | 気にしなくてよい | `mimalloc.dll.lib` を先頭に（3-2） |

### 静的ライブラリ方式に戻す手順

1. `Marionette.vcxproj` を次のように変えます。
   - ProjectReference の参照先を `ThirdParty\mimalloc\mimalloc-static.vcxproj`（`{8E3F5A21-6C4D-4B7E-A1F2-3D9C0B5E7A14}`）にし、`LinkLibraryDependencies=false` を外します。
   - `AdditionalDependencies` の先頭の `mimalloc.dll.lib` を消します。
2. `Marionette.sln` の mimalloc-dll を mimalloc-static に差し替えます。
3. `heapsys.cpp` の `#pragma comment( linker, "/include:mi_version" )` は、静的リンクでは不要ですが、残しても害はありません。
4. `bin\x64\<構成>\` に残った `mimalloc.dll`・`mimalloc-redirect.dll` は、使われなくなります。

以下は静的ライブラリのプロジェクトの説明です（以前の版の 3-1 の内容）。

### A-1. 静的ライブラリのプロジェクト（`ThirdParty/mimalloc/mimalloc-static.vcxproj`）

**根拠:**
- 【公式】Windows では `ide/vs2022/mimalloc.sln` の `mimalloc-lib` プロジェクトが静的ライブラリを作る（README「Building › Windows」、build.html「Windows」）。CMake でも `mimalloc-static` ターゲットとして作れる（README「Using the Library」、using.html「CMake」）。
- 【ソース】下のソース一覧は、v3.6.1 の `ide/vs2022/mimalloc-lib.vcxproj` で x64 の時にコンパイルするものと、`CMakeLists.txt` の `mi_sources`（107〜136行目。`free.c` と `alloc-override.c` はコメントアウトされている）の両方と同じ。
- 【判断】上流の VS プロジェクトを使わずに自分のプロジェクトを作ったのは、ツールセット（v145）・構成（x64 だけ）・出力先をアプリに合わせるため。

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

##### ソースの一覧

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

##### 上流の構成から変えた点

| 項目 | 上流（`mimalloc-lib.vcxproj`） | Marionette | 理由 |
|---|---|---|---|
| ツールセット | v143 | v145 | アプリに合わせる |
| 構成 | Win32 / x64 / ARM64 / ARM64EC | x64 Debug / Release | アプリに合わせる |
| 言語 | C++20 | **C++17** | 上流の CMake ビルドも C++17。下の「C++17 にする理由」を参照 |
| `MI_DEBUG`（Debug） | 3 | 指定しない（既定の 2） | 公式の既定（CMake のデバッグビルド）が 2（INTERNAL）。3（FULL）は検査がとても重く、ゲームの Debug 実行には向かないため |
| `EnableEnhancedInstructionSet`（Release） | AVX2 | 指定しない | AVX2 のない CPU でも動かすため |
| 警告レベル | Level4 | Level3 | 第三者のソースの警告でアプリのビルド結果を汚さないため（Level3 で警告0件） |
| 出力先 | `out/msvc-x64/...`、`mimalloc.lib` | `obj/x64/<構成>/mimalloc-static/lib/mimalloc-static.lib` | 生成物をアプリの `obj/` の下にまとめるため |

`MI_OPT_FREE=1`・`CompileAsCpp`・`/Zc:__cplusplus`・`BufferSecurityCheck=false`・`/GL` なしは、上流と同じです。

##### C++17 にする理由（`[[likely]]` 問題）

【ソース】上流の `CMakeLists.txt` は `set(CMAKE_CXX_STANDARD 17)`（5行目）で、MSVC では C++ としてコンパイルし（`MI_USE_CXX` の既定。259〜264行目）、`/Zc:__cplusplus` を付けます（277行目）。つまり、公式の CMake ビルドも C++17 です。C++20 なのは上流の VS プロジェクトだけです。【実測】v145 でその C++20 の設定のままビルドすると、次の理由でエラーになりました。

`include/mimalloc/decl.h` は、C++20 の時に次の定義を選びます。

```cpp
#elif (defined(__cplusplus) && (__cplusplus >= 202002L)) || (defined(_MSVC_LANG) && _MSVC_LANG >= 202002L)
#define mi_likely(x)            (x) [[likely]]
```

`src/prim/os.c` の43行目に `return (mi_likely(config->page_size != 0) ? config : &mi_os_mem_config_default);` があります。v145 の MSVC はここを `error C2059: 構文エラー: 'attribute specifier'` にします。上流と同じ C++20 の設定でビルドしても出ます。

同梱したソースには手を入れず、ライブラリ全体を C++17 でコンパイルして避けました。アプリ側は C++20 のままで問題ありません（`mimalloc.h` などの公開ヘッダーは、C++20 でも問題なくコンパイルできます）。

##### 静的ライブラリでも起動・終了処理が動く理由

【公式】Windows での初期化方法の既定は `MI_WIN_INIT=CRT_TLS` です（公式サイト group__build__options.html）。以下は【ソース】で確かめたことです。

mimalloc の起動・終了処理は、`src/prim/windows/prim.c` の TLS コールバックで動きます。このファイルには `#pragma comment(linker, "/INCLUDE:_mi_tls_callback_pre")` などが書かれていて、.lib からリンクした時にもコールバックが外れないようになっています。アプリ側で何かを追加する必要はありません。

---

## 付録 B：vcpkg で入れる方法（代わりの手段）

（この付録は静的リンク（`x64-windows-static-md`）の場合です。vcpkg で DLL にするなら `x64-windows` トリプレットと `mimalloc[override]` を使うことになりますが、試していません【判断】。）

**根拠:** 【公式】公式サイト using.html「Vcpkg」に、vcpkg のマニフェスト（`vcpkg add port mimalloc`）で入れられること、`mimalloc[override]`・`mimalloc[secure]` のフィーチャーがあることが書かれています。ポートの中身は vcpkg のリポジトリ（`ports/mimalloc`）で確かめました。MSBuild での設定は【判断】で、実際に動かして確かめています（コミット 3510946）。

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
