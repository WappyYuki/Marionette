/******************************************************************************
 * scriptvm.h: GameContent の C# を動かす VM の口（最小版。Debug ビルドだけにある）
 *
 * ILConverter が GameContent.dll から作った GameContent.mvm を読み、
 * メソッドを名前で探して呼ぶ。今は int と float の計算だけができる（docs/vm-step1.md）。
 *
 *   scriptvm::Load( "GameContent.mvm" );
 *   const scriptvm::MethodInfo *add = scriptvm::FindMethod( "GameContent.Calculator::AddI" );
 *   scriptvm::Slot args[3] = { scriptvm::Slot::Ref( nullptr ), scriptvm::Slot::I4( 7 ), scriptvm::Slot::I4( 3 ) };
 *   scriptvm::Slot ret;
 *   scriptvm::Invoke( add, args, 3, &ret ); // ret.i4 == 10
 *
 * 計画書（docs/vm-implementation-plan.md）6.3 の IScriptBackend は、Release（AOT）側と
 * 同じ口にする時（M2）に作る。それまではこの関数群を直接使う。 */
#ifndef __SCRIPTVM_H__
#define __SCRIPTVM_H__

#include <cstdint>

namespace scriptvm {

    //-------- レジスタ1本・引数1つ・戻り値の入れ物（8 バイト）
    // 型の印（タグ）は持たない。どの種類として読むかは命令（ADD_I4 なら i4）が知っている。
    union Slot {
        std::int32_t i4;
        std::int64_t i8;
        float r4;
        double r8;
        void *ref;     // C# の参照（今は this にだけ使う。オブジェクトの形は M3 で決める）

        static Slot I4( std::int32_t v ) { Slot s{}; s.i4 = v; return s; }
        static Slot R4( float v ) { Slot s{}; s.r4 = v; return s; }
        static Slot Ref( void *v ) { Slot s{}; s.ref = v; return s; }
    };
    static_assert( sizeof( Slot ) == 8, "Slot は 8 バイト" );

    // メソッド・型の情報（中身は Source/Private/ScriptVM/loader.h）
    struct MethodInfo;
    struct TypeInfo;

    // .mvm を読む。中身と VM スタックは memsys::Persistent() から確保する。
    // 今は1回だけ読める（読み直し・ホットリロードは M6）。失敗したら理由を stderr に出して false
    bool Load( const char *path );

    // exe と同じフォルダーの fileName を読む。もう読み込んであれば何もせず true
    bool LoadBesideExe( const char *fileName );
    bool IsLoaded();

    // "GameContent.Calculator::AddI" のような完全名で探す。無ければ nullptr
    const MethodInfo *FindMethod( const char *fullName );

    // メソッドの引数の数（インスタンスメソッドなら this を含む）
    int ArgCount( const MethodInfo *method );

    // メソッドを実行する。args[0] から argCount 個がそのまま引数（インスタンスメソッドなら args[0] が this）。
    // 戻り値があれば *ret に入れる。実行時エラー（0 除算など）は理由を stderr に出して false
    bool Invoke( const MethodInfo *method, const Slot *args, int argCount, Slot *ret );

    //-------- C# のオブジェクト（第二歩: docs/vm-step2.md）
    // "GameContent.Player" のような完全名で型を探す。無ければ nullptr
    const TypeInfo *FindType( const char *fullName );

    // 型の大きさの領域を 0 で埋めて確保する（コンストラクタは呼ばない。C# の new で
    // フィールドが 0 から始まるのと同じ状態）。GC ができるまで（M3）は DeleteObject で解放する
    void *NewObject( const TypeInfo *type );
    void DeleteObject( void *object );

    //-------- 実行トレース（Source/Private/ScriptVM/trace.cpp、docs/vm-trace.md）
    struct TraceOptions {
        bool enabled = false;
        const char *filter = nullptr;   // メソッド名の部分一致。nullptr なら全メソッド
        int frames = -1;                // ゲームの何フレーム分出すか。-1 は制限なし
    };
    // --vmtrace / --vmtrace=名前 / --vmtrace-frames=N を読む
    TraceOptions ParseTraceOptions( int argc, char *argv[] );
    void SetTrace( const TraceOptions &options );
    void TraceEndFrame(); // ゲームの毎フレームの終わりに呼ぶ

    //-------- デバッガ（Source/Private/ScriptVM/debugger.cpp、docs/vm-debugger-d1.md）
    // --vmbreak=Player.cs:56 を全て読み、ブレークポイントを置く（.mvm を読んだ後に呼ぶ）。
    // 止まるとコンソールでコマンド（c n s o bt p r b q h）を受け付ける
    void SetBreakpointsFromArgs( int argc, char *argv[] );

    // --vmdap（ポート 4711）/ --vmdap=ポート があれば、DAP の待ち受けを始め、VS Code などのデバッガが
    // つながってブレークポイントを送り終えるまで待つ（docs/vm-debugger-d3.md）。無ければ何もせず true
    bool StartDebugServerFromArgs( int argc, char *argv[] );
    // ゲームの毎フレームの終わりに呼ぶ（動いている間に届いた DAP の要求を処理する）
    void DebugPollFrame();
    // 終了時に呼ぶ（デバッガに終了を知らせて切る）
    void DebugShutdown();

    //-------- 動作確認（Source/Private/ScriptVM/selftest.cpp）
    // exe と同じフォルダーの mvmFileName を読み、Calculator の各メソッドと Player の 2000 フレームを
    // VM で実行して、.NET で実行した結果（表に写したもの）と比べる。全部一致したら true
    bool RunSelfTest( const char *mvmFileName );

    //-------- サンプル（Source/Private/ScriptVM/calcsample.cpp）
    // exe と同じフォルダーの mvmFileName を読み、argv[0]・argv[1] の2つの数で Calculator の
    // 四則演算を VM で呼んで結果を表示する。「Marionette.exe --vmcalc 7 3」から呼ばれる。戻り値は終了コード
    int RunCalculatorSample( const char *mvmFileName, int argc, char *argv[] );

}

#endif
