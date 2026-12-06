/******************************************************************************
 * calcsample.cpp: サンプル。C# の Calculator（GameContent/Calculator.cs）を C++ から VM で呼ぶ
 *
 *   Marionette.exe --vmcalc 7 3        … a = 7, b = 3 で各メソッドを呼ぶ（Debug ビルドだけ）
 *
 * C++ から C# のメソッドを呼ぶ手順は、次の 4 つだけ。
 *   1. scriptvm::Load       … GameContent.mvm（ILConverter が C# から作ったバイトコード）を読む
 *   2. scriptvm::FindMethod … "GameContent.Calculator::AddI" のような名前でメソッドを探す
 *   3. Slot に引数を詰める  … r0 = this（今は使わないので null）、r1 = a、r2 = b
 *   4. scriptvm::Invoke     … VM が命令を1つずつ実行し、戻り値を Slot で返す
 *
 * 計算しているのは VM が実行する C# のコードで、この C++ には足し算の式すら書いていない。
 * 確かめ方: Calculator.cs の AddI を「a + b + 100」に変えて .mvm だけ作り直すと、
 * C++ を再ビルドしなくても、ここの AddI の結果が 100 増える（docs/vm-step1.md「(e) サンプル」）。 */

#include "Script/scriptvm.h"

#include "bytecode.h"
#include "loader.h"

#include <cstdio>
#include <cstdlib>
#include <string>

namespace scriptvm {

    namespace {
        //-------- C# の「int 名前(int a, int b)」を VM で呼ぶ
        void callInt( const char *name, std::int32_t a, std::int32_t b )
        {
            // 2. 名前でメソッドを探す
            const std::string fullName = std::string( "GameContent.Calculator::" ) + name;
            const MethodInfo *method = FindMethod( fullName.c_str() );
            if( method == nullptr ){
                std::printf( "  %s が .mvm にありません\n", fullName.c_str() );
                return;
            }

            // 3. 引数を詰める（インスタンスメソッドなので先頭は this）
            const Slot args[3] = { Slot::Ref( nullptr ), Slot::I4( a ), Slot::I4( b ) };

            // 4. VM で実行する。戻り値は ret.i4 に入る
            Slot ret{};
            if( Invoke( method, args, 3, &ret ) ){
                std::printf( "  %-12s(%d, %d) = %d\n", name, a, b, ret.i4 );
            }else{
                std::printf( "  %-12s(%d, %d) → VM がエラーで止めました（scriptvm: の行を参照）\n", name, a, b );
            }
        }

        //-------- C# の「float 名前(float a, float b)」を VM で呼ぶ
        void callFloat( const char *name, float a, float b )
        {
            const std::string fullName = std::string( "GameContent.Calculator::" ) + name;
            const MethodInfo *method = FindMethod( fullName.c_str() );
            if( method == nullptr ){
                std::printf( "  %s が .mvm にありません\n", fullName.c_str() );
                return;
            }

            const Slot args[3] = { Slot::Ref( nullptr ), Slot::R4( a ), Slot::R4( b ) };
            Slot ret{};
            if( Invoke( method, args, 3, &ret ) ){
                std::printf( "  %-12s(%g, %g) = %.9g\n", name, a, b, ret.r4 );
            }else{
                std::printf( "  %-12s(%g, %g) → VM がエラーで止めました\n", name, a, b );
            }
        }

        //-------- VM が実行する命令列を表示する（GameContent.mvm.txt の右側と同じ内容）
        void printCode( const char *name )
        {
            const std::string fullName = std::string( "GameContent.Calculator::" ) + name;
            const MethodInfo *method = FindMethod( fullName.c_str() );
            if( method == nullptr ) return;

            std::printf( "  %s の命令列（レジスタ %u 本: r0=this, r1=a, r2=b, 残りは計算用）\n",
                         fullName.c_str(), method->regCount );
            std::uint32_t pc = 0;
            while( pc < method->codeUnits ){
                const std::uint16_t *ins = method->code + pc;
                const bytecode::OpInfo &info = bytecode::kOpInfo[ins[0]];
                std::printf( "    %04X  %-16s", pc, info.name );
                switch( info.format ){
                  case bytecode::Format::R:      std::printf( "r%u", ins[1] ); break;
                  case bytecode::Format::RR:     std::printf( "r%u, r%u", ins[1], ins[2] ); break;
                  case bytecode::Format::RRR:    std::printf( "r%u, r%u, r%u", ins[1], ins[2], ins[3] ); break;
                  case bytecode::Format::RI32:   std::printf( "r%u, 0x%04X%04X", ins[1], ins[3], ins[2] ); break;
                  case bytecode::Format::Target: std::printf( "@%04X", ins[1] ); break;
                  default: break;
                }
                std::printf( "\n" );
                pc += bytecode::InstructionUnits( ins );
            }
        }
    }

    int RunCalculatorSample( const char *mvmFileName, int argc, char *argv[] )
    {
        // 引数の 2 つの数（省略したら 7 と 3）。int 版と float 版の両方に同じ値を使う
        const char *textA = argc > 0 ? argv[0] : "7";
        const char *textB = argc > 1 ? argv[1] : "3";
        const std::int32_t ia = std::atoi( textA );
        const std::int32_t ib = std::atoi( textB );
        const float fa = static_cast<float>( std::atof( textA ) );
        const float fb = static_cast<float>( std::atof( textB ) );

        // 1. バイトコードを読む
        if( !LoadBesideExe( mvmFileName ) ) return 1;
        std::printf( "C# の Calculator を VM で実行します（%s）\n\n", mvmFileName );

        std::printf( "int（%d, %d）\n", ia, ib );
        callInt( "AddI", ia, ib );
        callInt( "SubI", ia, ib );
        callInt( "MulI", ia, ib );
        callInt( "DivI", ia, ib );
        callInt( "RemI", ia, ib );
        callInt( "Combine", ia, ib );
        callInt( "CombineLocal", ia, ib );

        std::printf( "\nfloat（%g, %g）\n", fa, fb );
        callFloat( "AddF", fa, fb );
        callFloat( "SubF", fa, fb );
        callFloat( "MulF", fa, fb );
        callFloat( "DivF", fa, fb );
        callFloat( "RemF", fa, fb );
        callFloat( "CombineF", fa, fb );

        std::printf( "\n" );
        printCode( "AddI" );
        return 0;
    }

}
