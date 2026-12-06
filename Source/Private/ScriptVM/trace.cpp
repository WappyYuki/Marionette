/******************************************************************************
 * trace.cpp: VM の実行トレースと、実行時エラーの時の呼び出し階層（docs/vm-trace.md）
 *
 * 出力の例（--vmtrace=Player::UpdateLift）:
 *
 *   ▶ Player::UpdateLift( this = 000001F2A3B4C5D0 )
 *     Player::UpdateLift  Player.cs:49    0000 LDC_R4          r8, 0f                   → r8(st0_f4) = 0
 *     Player::UpdateLift  Player.cs:49    0004 MOV             r1, r8
 *     ...
 *   ◀ Player::UpdateLift → 0
 *
 * 1行は「命令を実行する前」に位置と命令を覚えておき、「次の命令の前（または戻る時）」に
 * 変わったレジスタを調べて書き終える。 */

#include "trace.h"
#include "loader.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <string>

namespace scriptvm {

    namespace {
        using namespace bytecode;

        //-------- トレースの設定（SetTrace で決まる）
        TraceOptions options;
        int framesLeft = -1;      // あと何フレーム出すか（-1 は制限なし）
        int frameNumber = 0;      // トレースを始めてから何フレーム目か

        //-------- 呼び出しの階層
        constexpr int kMaxFrames = 64;
        CallFrame frames[kMaxFrames];
        int frameCount = 0;

        // 呼び出しの深さに合わせた字下げ
        void indent()
        {
            for( int i = 1; i < frameCount; ++i ) std::printf( "  " );
        }

        // レジスタの値を種類に合わせて書く（例: "r3(st0_i4) = 10"）
        void printReg( const MethodInfo &method, std::uint32_t index, const Slot &value )
        {
            const RegInfo &reg = method.regs[index];
            std::printf( "r%u(%s) = ", index, reg.name );
            switch( reg.kind ){
              case ValueKind::I4: std::printf( "%d", value.i4 ); break;
              case ValueKind::R4: std::printf( "%.9g", value.r4 ); break;
              case ValueKind::Ref: std::printf( "%p", value.ref ); break;
              default: std::printf( "0x%016llX", static_cast<unsigned long long>( value.i8 ) ); break;
            }
        }

        // 命令を「名前 オペランド」の形で書く（GameContent.mvm.txt の右側と同じ書き方）
        std::string formatInstruction( const std::uint16_t *ins )
        {
            const OpInfo &info = kOpInfo[ins[0]];
            char buf[160];
            const auto imm = static_cast<std::uint32_t>( ins[2] ) | ( static_cast<std::uint32_t>( ins[3] ) << 16 );
            switch( info.format ){
              case Format::None:    std::snprintf( buf, sizeof( buf ), "%-16s", info.name ); break;
              case Format::R:       std::snprintf( buf, sizeof( buf ), "%-16sr%u", info.name, ins[1] ); break;
              case Format::RR:      std::snprintf( buf, sizeof( buf ), "%-16sr%u, r%u", info.name, ins[1], ins[2] ); break;
              case Format::RRR:     std::snprintf( buf, sizeof( buf ), "%-16sr%u, r%u, r%u", info.name, ins[1], ins[2], ins[3] ); break;
              case Format::RRK:
                  if( static_cast<Op>( ins[0] ) == Op::MATHF ){
                      // 関数の番号は MathFunc の順（bytecode.h）
                      static const char *const kMathNames[] = { "Sin", "Cos", "Tan", "Sqrt", "Abs", "Floor", "Ceiling" };
                      std::snprintf( buf, sizeof( buf ), "%-16sr%u, r%u, %s", info.name, ins[1], ins[2], kMathNames[ins[3]] );
                  }else{
                      std::snprintf( buf, sizeof( buf ), "%-16sr%u, r%u, +%u", info.name, ins[1], ins[2], ins[3] );
                  }
                  break;
              case Format::RI32:
                  if( static_cast<Op>( ins[0] ) == Op::LDC_R4 ){
                      float f;
                      std::memcpy( &f, &imm, sizeof( f ) );
                      std::snprintf( buf, sizeof( buf ), "%-16sr%u, %gf", info.name, ins[1], f );
                  }else{
                      std::snprintf( buf, sizeof( buf ), "%-16sr%u, %d", info.name, ins[1], static_cast<std::int32_t>( imm ) );
                  }
                  break;
              case Format::Target:  std::snprintf( buf, sizeof( buf ), "%-16s@%04X", info.name, ins[1] ); break;
              case Format::RTarget: std::snprintf( buf, sizeof( buf ), "%-16sr%u, @%04X", info.name, ins[1], ins[2] ); break;
              case Format::Switch:  std::snprintf( buf, sizeof( buf ), "%-16sr%u, (%u 個の分岐先)", info.name, ins[1], ins[2] ); break;
            }
            return buf;
        }

        // C# の位置を "Player.cs:56" の形で書く。行が分からなければ "-"
        std::string formatLine( const MethodInfo &method, std::uint32_t pc )
        {
            const LineInfo *line = FindLine( method, pc );
            if( line == nullptr || line->line == 0 ) return "-";
            return std::string( FileName( line->file ) ) + ":" + std::to_string( line->line );
        }
    }

    //------------------------------------------------------------------------ 設定（Script/scriptvm.h）
    TraceOptions ParseTraceOptions( int argc, char *argv[] )
    {
        TraceOptions result;
        for( int i = 1; i < argc; ++i ){
            const char *arg = argv[i];
            if( std::strcmp( arg, "--vmtrace" ) == 0 ){
                result.enabled = true;
            }else if( std::strncmp( arg, "--vmtrace=", 10 ) == 0 ){
                result.enabled = true;
                result.filter = arg + 10;
            }else if( std::strncmp( arg, "--vmtrace-frames=", 17 ) == 0 ){
                result.frames = std::atoi( arg + 17 );
            }
        }
        return result;
    }

    void SetTrace( const TraceOptions &newOptions )
    {
        options = newOptions;
        framesLeft = newOptions.frames;
        frameNumber = 0;
        if( options.enabled ){
            std::printf( "---- VM トレース開始（対象: %s、%s）\n",
                         options.filter != nullptr ? options.filter : "全メソッド",
                         framesLeft >= 0 ? ( std::to_string( framesLeft ) + " フレーム" ).c_str() : "フレーム数の制限なし" );
        }
    }

    void TraceEndFrame()
    {
        if( !options.enabled ) return;
        ++frameNumber;
        std::printf( "---- フレーム %d 終わり\n", frameNumber );
        if( framesLeft > 0 && --framesLeft == 0 ){
            options.enabled = false;
            std::printf( "---- VM トレース終了（%d フレーム）\n", frameNumber );
        }
        std::fflush( stdout ); // リダイレクト先のファイルにも、フレームごとに書き出しておく
    }

    //------------------------------------------------------------------------ 呼び出しの階層
    void PushFrame( const MethodInfo *method, const std::uint32_t *pc, Slot *regs )
    {
        if( frameCount < kMaxFrames ) frames[frameCount] = CallFrame{ method, pc, regs };
        ++frameCount;
    }

    void PopFrame()
    {
        --frameCount;
    }

    int CallDepth()
    {
        return frameCount;
    }

    const CallFrame *CallFrameAt( int i )
    {
        return ( i >= 0 && i < frameCount && i < kMaxFrames ) ? &frames[i] : nullptr;
    }

    void PrintCallStack()
    {
        std::fprintf( stderr, "  C# の呼び出し階層（新しい順）:\n" );
        for( int i = ( frameCount < kMaxFrames ? frameCount : kMaxFrames ) - 1; i >= 0; --i ){
            const CallFrame &f = frames[i];
            const std::uint32_t pc = *f.pc;
            std::fprintf( stderr, "    %s  %s  位置 %04X %s\n", f.method->name, formatLine( *f.method, pc ).c_str(),
                          pc, kOpInfo[f.method->code[pc]].name );
        }
    }

    const char *ShortName( const char *fullName )
    {
        // "::" より前で最後の "." の次から
        const char *colon = std::strstr( fullName, "::" );
        const char *start = fullName;
        for( const char *p = fullName; *p != '\0' && p != colon; ++p ){
            if( *p == '.' ) start = p + 1;
        }
        return start;
    }

    //------------------------------------------------------------------------ トレース
    namespace trace {

        bool ShouldTrace( const MethodInfo &method )
        {
            if( !options.enabled ) return false;
            return options.filter == nullptr || std::strstr( method.name, options.filter ) != nullptr;
        }

        Tracer::Tracer( const MethodInfo &method, const Slot *regs )
            : method_( method ), regs_( regs ), before_( method.regCount )
        {
            // 呼ばれた時の引数を出す
            indent();
            std::printf( "▶ %s(", ShortName( method.name ) );
            for( std::uint32_t i = 0; i < method.argCount; ++i ){
                std::printf( i == 0 ? " " : ", " );
                printReg( method, i, regs[i] );
            }
            std::printf( " )\n" );
        }

        Tracer::~Tracer()
        {
            Flush();
        }

        void Tracer::Before( std::uint32_t pc )
        {
            finishLine( pc, false );

            // 今の命令の行を書き始める（変わったレジスタは次の命令の前に書き足す）
            indent();
            std::printf( "  %s  %-14s  %04X %-40s", ShortName( method_.name ), formatLine( method_, pc ).c_str(),
                         pc, formatInstruction( method_.code + pc ).c_str() );
            for( std::uint32_t i = 0; i < method_.regCount; ++i ) before_[i] = regs_[i];
            pc_ = pc;
            lineOpen_ = true;
        }

        void Tracer::finishLine( std::uint32_t nextPc, bool stopped )
        {
            if( !lineOpen_ ) return;
            lineOpen_ = false;
            if( stopped ){
                std::printf( "  ✕ ここで止まりました\n" );
                return;
            }

            const std::uint16_t *ins = method_.code + pc_;
            const Op op = static_cast<Op>( ins[0] );

            // 書き込み先のレジスタ（値が前と同じでも出す）。RR・RRR・RI32 と LDFLD・MATHF は ins[1] に書く
            const Format format = kOpInfo[ins[0]].format;
            const bool writesReg = format == Format::RR || format == Format::RRR || format == Format::RI32 ||
                                   op == Op::LDFLD_I4 || op == Op::LDFLD_R4 || op == Op::MATHF;
            const std::uint32_t dest = writesReg ? ins[1] : 0xFFFFFFFFu;

            // 書き込み先と、ほかに値の変わったレジスタ（8 バイトを丸ごと比べる）
            for( std::uint32_t i = 0; i < method_.regCount; ++i ){
                if( i == dest || std::memcmp( &before_[i], &regs_[i], sizeof( Slot ) ) != 0 ){
                    std::printf( "  → " );
                    printReg( method_, i, regs_[i] );
                }
            }
            // フィールドへの書き込み（レジスタは変わらないので、書いた値を出す）
            if( op == Op::STFLD_I4 ) std::printf( "  → [r%u+%u] = %d", ins[2], ins[3], regs_[ins[1]].i4 );
            if( op == Op::STFLD_R4 ) std::printf( "  → [r%u+%u] = %.9g", ins[2], ins[3], regs_[ins[1]].r4 );
            // 分岐した時（次の命令がすぐ後ろでない時）
            if( nextPc != pc_ + InstructionUnits( ins ) ) std::printf( "  → @%04X へ", nextPc );
            std::printf( "\n" );
        }

        void Tracer::Return( const Slot *ret )
        {
            Flush();
            indent();
            if( ret == nullptr ){
                std::printf( "◀ %s\n", ShortName( method_.name ) );
                return;
            }
            std::printf( "◀ %s → ", ShortName( method_.name ) );
            switch( method_.returnKind ){
              case ValueKind::I4: std::printf( "%d\n", ret->i4 ); break;
              case ValueKind::R4: std::printf( "%.9g\n", ret->r4 ); break;
              default: std::printf( "0x%016llX\n", static_cast<unsigned long long>( ret->i8 ) ); break;
            }
        }

        void Tracer::Flush( bool stopped )
        {
            if( !lineOpen_ ) return;
            // 書きかけの行は、この命令の途中で抜けた（戻った・エラー）もの。分岐の表示は要らないので次の位置を渡す
            finishLine( pc_ + InstructionUnits( method_.code + pc_ ), stopped );
        }

    }

}
