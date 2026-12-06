/******************************************************************************
 * interpreter.cpp: バイトコードを1命令ずつ実行するループ
 *
 * 読み方:
 *   pc   … 今の命令の位置（メソッドの先頭からの 16 ビット単位の番号）
 *   ins  … 今の命令。ins[0] が命令番号、ins[1] 以降がオペランド（bytecode.h の形式の表）
 *   regs … このメソッドのレジスタ（Slot の配列）。オペランドのレジスタ番号で引く
 *
 * 1回まわるごとに「命令番号で switch → 計算してレジスタに書く → pc を命令の長さだけ進める」。
 * 分岐命令は pc を分岐先に書き換え、RET はループを抜ける。
 *
 * 命令番号・レジスタ番号・分岐先・フィールドの位置が範囲内かはローダー（loader.cpp）で
 * 検査済みなので、ここでは調べない。実行してみないと分からない 0 除算と、
 * オブジェクトが null かどうかだけをここで調べる。
 *
 * トレース（docs/vm-trace.md）: 実行ループは run<Trace> という template で、
 * run<false>（普段）と run<true>（トレース中）の2つの実体ができる。`if constexpr ( Trace )` の
 * 中は run<false> からはコンパイル時に消えるので、普段の実行はトレースを足す前と同じ処理のまま。
 * どちらを使うかは、メソッドに入る時に1回だけ決める（Execute）。 */

#include "interpreter.h"
#include "loader.h"
#include "trace.h"
#include "debugger.h"

#include <bit>
#include <climits>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <optional>

namespace scriptvm {

    namespace {
        using bytecode::Op;
        using bytecode::MathFunc;

        // RI32 形式の即値（下位 16 ビット → 上位 16 ビットの順に入っている）
        std::uint32_t imm32( const std::uint16_t *ins )
        {
            return static_cast<std::uint32_t>( ins[2] ) | ( static_cast<std::uint32_t>( ins[3] ) << 16 );
        }

        // 整数の + - * は C++ では符号付きのあふれが未定義動作なので、符号なしで計算して折り返す
        // （C# の unchecked と同じ 2 の補数の結果になる）
        std::int32_t wrapAdd( std::int32_t a, std::int32_t b ) { return static_cast<std::int32_t>( static_cast<std::uint32_t>( a ) + static_cast<std::uint32_t>( b ) ); }
        std::int32_t wrapSub( std::int32_t a, std::int32_t b ) { return static_cast<std::int32_t>( static_cast<std::uint32_t>( a ) - static_cast<std::uint32_t>( b ) ); }
        std::int32_t wrapMul( std::int32_t a, std::int32_t b ) { return static_cast<std::int32_t>( static_cast<std::uint32_t>( a ) * static_cast<std::uint32_t>( b ) ); }
        std::int32_t wrapNeg( std::int32_t a ) { return static_cast<std::int32_t>( 0u - static_cast<std::uint32_t>( a ) ); }

        // float → int。C++ の static_cast は範囲外が未定義動作なので、.NET 9 以降と同じく
        // NaN は 0、範囲外は int の最小値・最大値にそろえる（飽和）
        std::int32_t saturateToInt( float v )
        {
            if( std::isnan( v ) ) return 0;
            if( v >= 2147483648.0f ) return INT_MAX;
            if( v <= -2147483648.0f ) return INT_MIN;
            return static_cast<std::int32_t>( v );
        }

        // MathF の関数。C の float 版の関数を呼ぶ（AOT の生成 C++ と同じ関数）
        float mathF( std::uint16_t func, float v )
        {
            switch( static_cast<MathFunc>( func ) ){
              case MathFunc::Sin:     return sinf( v );
              case MathFunc::Cos:     return cosf( v );
              case MathFunc::Tan:     return tanf( v );
              case MathFunc::Sqrt:    return sqrtf( v );
              case MathFunc::Abs:     return fabsf( v );
              case MathFunc::Floor:   return floorf( v );
              case MathFunc::Ceiling: return ceilf( v );
              default:                return 0.0f; // ローダーで検査済みなので来ない
            }
        }

        // フィールドの読み書き。オブジェクトの先頭から offset バイト目を、型に合わせて読み書きする
        // （memcpy を使うと、char の配列を float として読む「型の取り違え」の未定義動作にならない）
        template<class T>
        T loadField( const void *obj, std::uint16_t offset )
        {
            T v;
            std::memcpy( &v, static_cast<const char *>( obj ) + offset, sizeof( T ) );
            return v;
        }

        template<class T>
        void storeField( void *obj, std::uint16_t offset, T v )
        {
            std::memcpy( static_cast<char *>( obj ) + offset, &v, sizeof( T ) );
        }

        // 実行時エラーを表示する（例外は M5 まで扱わないので、ここで実行を止める）
        // どの C# の行で起きたかも、呼び出しの階層と一緒に出す
        trace::Tracer *activeTracer = nullptr; // トレース中の Tracer（エラーの前に書きかけの行を書き終えるため）

        bool runtimeError( const MethodInfo &method, std::uint32_t pc, const char *reason )
        {
            if( activeTracer != nullptr ) activeTracer->Flush( true );
            std::fflush( stdout ); // トレース（stdout）とエラー（stderr）の順番がずれないように
            const std::uint16_t raw = method.code[pc];
            std::fprintf( stderr, "scriptvm: 実行時エラー: %s（%s の位置 %04X、%s）\n",
                          reason, method.name, pc, bytecode::kOpInfo[raw].name );
            PrintCallStack();
            return false;
        }
    }

    // 実行ループの本体（下で定義）。Trace が true の実体だけ、命令ごとに tracer へ知らせる
    template<bool Trace>
    static bool run( const MethodInfo &method, Slot *regs, Slot *ret, std::uint32_t &pc, trace::Tracer *tracer );

    bool Execute( const MethodInfo &method, Slot *regs, Slot *ret )
    {
        // 呼び出しの階層に積む（実行時エラーの時に C# の行を出すため。命令ごとではなく呼び出しごとの処理）
        std::uint32_t pc = 0;
        PushFrame( &method, &pc, regs );

        // 「詳しく見る版」を使うのは、トレースする時か、デバッガ（ブレークポイント・ステップ）が有効な時だけ
        bool ok;
        const bool tracing = trace::ShouldTrace( method );
        if( tracing || debug::IsActive() ){
            std::optional<trace::Tracer> tracer;
            if( tracing ) tracer.emplace( method, regs );
            trace::Tracer *outer = activeTracer;
            activeTracer = tracer ? &*tracer : nullptr;
            ok = run<true>( method, regs, ret, pc, activeTracer );
            activeTracer = outer;
        }else{
            ok = run<false>( method, regs, ret, pc, nullptr );
        }

        PopFrame();
        return ok;
    }

    template<bool Trace>
    bool run( const MethodInfo &method, Slot *regs, Slot *ret, std::uint32_t &pc, trace::Tracer *tracer )
    {
        const std::uint16_t *code = method.code;

        // オペランドのレジスタ。RD は書き込み先、RA・RB は読む方（RR 形式では RA が rs）
        // RRK 形式（LDFLD など）は [op][ra][rb][k] なので、R1・R2・K で書く
        #define RD regs[ins[1]]
        #define RA regs[ins[2]]
        #define RB regs[ins[3]]
        #define R1 regs[ins[1]]
        #define R2 regs[ins[2]]
        #define K  ins[3]

        for( ;; ){
            const std::uint16_t *ins = code + pc;
            if constexpr( Trace ){
                // デバッガ: 止まる条件ならここで止まってコマンドを待つ（debugger.cpp）。その後でトレースの行を書く
                if( debug::IsActive() ) debug::OnInstruction( method, pc, tracer );
                if( tracer != nullptr ) tracer->Before( pc );
            }
            switch( static_cast<Op>( ins[0] ) ){

              //-------- 移動・定数・分岐・戻る
              case Op::NOP:      pc += 1; break;
              case Op::MOV:      RD = RA; pc += 3; break;
              case Op::LDC_I4:   RD.i4 = static_cast<std::int32_t>( imm32( ins ) ); pc += 4; break;
              case Op::LDC_R4:   RD.r4 = std::bit_cast<float>( imm32( ins ) ); pc += 4; break;
              case Op::BR:       pc = ins[1]; break;
              case Op::RET:                                         // R 形式。ins[1] が返すレジスタ
                  *ret = RD;
                  if constexpr( Trace ) if( tracer != nullptr ) tracer->Return( ret );
                  return true;
              case Op::RET_VOID:
                  if constexpr( Trace ) if( tracer != nullptr ) tracer->Return( nullptr );
                  return true;

              //-------- int の算術
              case Op::ADD_I4:   RD.i4 = wrapAdd( RA.i4, RB.i4 ); pc += 4; break;
              case Op::SUB_I4:   RD.i4 = wrapSub( RA.i4, RB.i4 ); pc += 4; break;
              case Op::MUL_I4:   RD.i4 = wrapMul( RA.i4, RB.i4 ); pc += 4; break;
              case Op::DIV_I4:
              case Op::REM_I4:
              {
                  const std::int32_t a = RA.i4;
                  const std::int32_t b = RB.i4;
                  // C# では DivideByZeroException / OverflowException になる所。C++ ではプログラムが落ちるので先に調べる
                  if( b == 0 ) return runtimeError( method, pc, "0 で割りました" );
                  if( a == INT_MIN && b == -1 ) return runtimeError( method, pc, "int の最小値を -1 で割りました（オーバーフロー）" );
                  RD.i4 = ( static_cast<Op>( ins[0] ) == Op::DIV_I4 ) ? a / b : a % b;
                  pc += 4;
                  break;
              }
              case Op::NEG_I4:   RD.i4 = wrapNeg( RA.i4 ); pc += 3; break;

              //-------- float の算術（double に広げず float のまま。/fp:precise 前提）
              case Op::ADD_R4:   RD.r4 = RA.r4 + RB.r4; pc += 4; break;
              case Op::SUB_R4:   RD.r4 = RA.r4 - RB.r4; pc += 4; break;
              case Op::MUL_R4:   RD.r4 = RA.r4 * RB.r4; pc += 4; break;
              case Op::DIV_R4:   RD.r4 = RA.r4 / RB.r4; pc += 4; break;
              case Op::REM_R4:   RD.r4 = std::fmod( RA.r4, RB.r4 ); pc += 4; break;
              case Op::NEG_R4:   RD.r4 = -RA.r4; pc += 3; break;

              //-------- 変換
              case Op::CONV_I4_FROM_R4: RD.i4 = saturateToInt( RA.r4 ); pc += 3; break;
              case Op::CONV_R4_FROM_I4: RD.r4 = static_cast<float>( RA.i4 ); pc += 3; break;

              //======== ここから第二歩（docs/vm-step2.md）

              //-------- フィールド（R1 = 値、R2 = オブジェクト、K = 先頭からの位置）
              case Op::LDFLD_I4:
                  if( R2.ref == nullptr ) return runtimeError( method, pc, "null のオブジェクトのフィールドを読みました" );
                  R1.i4 = loadField<std::int32_t>( R2.ref, K ); pc += 4; break;
              case Op::LDFLD_R4:
                  if( R2.ref == nullptr ) return runtimeError( method, pc, "null のオブジェクトのフィールドを読みました" );
                  R1.r4 = loadField<float>( R2.ref, K ); pc += 4; break;
              case Op::STFLD_I4:
                  if( R2.ref == nullptr ) return runtimeError( method, pc, "null のオブジェクトのフィールドに書きました" );
                  storeField<std::int32_t>( R2.ref, K, R1.i4 ); pc += 4; break;
              case Op::STFLD_R4:
                  if( R2.ref == nullptr ) return runtimeError( method, pc, "null のオブジェクトのフィールドに書きました" );
                  storeField<float>( R2.ref, K, R1.r4 ); pc += 4; break;

              //-------- 比較（結果は int の 0 か 1）
              case Op::CEQ_I4:    RD.i4 = ( RA.i4 == RB.i4 ) ? 1 : 0; pc += 4; break;
              case Op::CLT_I4:    RD.i4 = ( RA.i4 <  RB.i4 ) ? 1 : 0; pc += 4; break;
              case Op::CGT_I4:    RD.i4 = ( RA.i4 >  RB.i4 ) ? 1 : 0; pc += 4; break;
              case Op::CLT_UN_I4: RD.i4 = ( static_cast<std::uint32_t>( RA.i4 ) < static_cast<std::uint32_t>( RB.i4 ) ) ? 1 : 0; pc += 4; break;
              case Op::CGT_UN_I4: RD.i4 = ( static_cast<std::uint32_t>( RA.i4 ) > static_cast<std::uint32_t>( RB.i4 ) ) ? 1 : 0; pc += 4; break;
              // float の比較は、どちらかが NaN だと == < > が全て偽になる（C++ も IL も同じ）。
              // .un 付きは「NaN なら真」なので、逆の比較の否定で作る（a < b または NaN = !(a >= b)）
              case Op::CEQ_R4:    RD.i4 = ( RA.r4 == RB.r4 ) ? 1 : 0; pc += 4; break;
              case Op::CLT_R4:    RD.i4 = ( RA.r4 <  RB.r4 ) ? 1 : 0; pc += 4; break;
              case Op::CGT_R4:    RD.i4 = ( RA.r4 >  RB.r4 ) ? 1 : 0; pc += 4; break;
              case Op::CLT_UN_R4: RD.i4 = !( RA.r4 >= RB.r4 ) ? 1 : 0; pc += 4; break;
              case Op::CGT_UN_R4: RD.i4 = !( RA.r4 <= RB.r4 ) ? 1 : 0; pc += 4; break;

              //-------- 条件分岐
              case Op::BRTRUE:   pc = ( R1.i4 != 0 ) ? ins[2] : pc + 3; break;
              case Op::BRFALSE:  pc = ( R1.i4 == 0 ) ? ins[2] : pc + 3; break;
              case Op::SWITCH:
              {
                  // [op][r][n][分岐先0]...[分岐先n-1]。値を符号なしで見るので、負の値も「範囲外」になる
                  const std::uint32_t value = static_cast<std::uint32_t>( R1.i4 );
                  const std::uint32_t count = ins[2];
                  pc = ( value < count ) ? ins[3 + value] : pc + 3 + count;
                  break;
              }

              //-------- MathF の関数（R1 = 結果、R2 = 引数、K = 関数の番号）
              case Op::MATHF:    R1.r4 = mathF( K, R2.r4 ); pc += 4; break;

              default:
                  return runtimeError( method, pc, "知らない命令" );
            }
        }

        #undef RD
        #undef RA
        #undef RB
        #undef R1
        #undef R2
        #undef K
    }

}
