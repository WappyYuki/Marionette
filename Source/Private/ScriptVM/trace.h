/******************************************************************************
 * trace.h: VM の実行トレース（docs/vm-trace.md）
 *
 * 有効にすると、VM が命令を1つ実行するごとに次のような1行を出す。
 *
 *   Player::UpdateLift  Player.cs:56  003D ADD_R4 r11, r11, r13   → r11(st1_f4) = 0.0500000007
 *
 * 左から「メソッド・対応する C# の行・命令位置・命令・実行して変わったレジスタ」。
 *
 * 実行ループ（interpreter.cpp）は、トレースする時とそうでない時で別の実体を使う
 * （template の Trace 引数）。トレースしない普段の実行には、ここの処理は一切入らない。 */
#ifndef __SCRIPTVM_TRACE_H__
#define __SCRIPTVM_TRACE_H__

#include <cstdint>
#include <vector>

#include "Script/scriptvm.h"

namespace scriptvm {

    struct MethodInfo;

    namespace trace {

        // このメソッドの実行をトレースするか（有効で、名前が絞り込みに合う時）
        bool ShouldTrace( const MethodInfo &method );

        // 1つのメソッドの実行を記録する。実行ループから命令ごとに呼ばれる
        class Tracer {
        public:
            Tracer( const MethodInfo &method, const Slot *regs );
            ~Tracer();

            // 命令を実行する直前に呼ぶ。前の命令の行を書き終え、今の命令のレジスタを覚える
            void Before( std::uint32_t pc );
            // RET / RET_VOID で戻る時に呼ぶ（ret が nullptr なら戻り値なし）
            void Return( const Slot *ret );
            // 書きかけの行を書き終える。stopped は実行時エラーでこの命令が止まった時（値は書かない）
            void Flush( bool stopped = false );

        private:
            void finishLine( std::uint32_t nextPc, bool stopped );

            const MethodInfo &method_;
            const Slot *regs_;
            std::vector<Slot> before_;  // 命令を実行する前のレジスタ（変わった所を見つけるため）
            std::uint32_t pc_ = 0;
            bool lineOpen_ = false;      // 命令の行を書きかけか
        };

    }

    //-------- 呼び出しの階層（実行時エラーの時に、C# の行を新しい順に出すため）
    // Execute に入る時に積み、出る時に降ろす。pc は実行中の命令位置を指す
    struct CallFrame {
        const MethodInfo *method;
        const std::uint32_t *pc;
        Slot *regs;                     // このフレームのレジスタ（デバッガが変数を読む）
    };
    void PushFrame( const MethodInfo *method, const std::uint32_t *pc, Slot *regs );

    // 今の呼び出しの深さと、i 番目（0 がいちばん外側）のフレーム
    int CallDepth();
    const CallFrame *CallFrameAt( int i );
    void PopFrame();

    // 呼び出しの階層を、C# のファイル・行と一緒に stderr に出す（新しい呼び出しが上）
    void PrintCallStack();

    // メソッドの短い名前（"GameContent.Player::UpdateLift" → "Player::UpdateLift"）
    const char *ShortName( const char *fullName );

}

#endif
