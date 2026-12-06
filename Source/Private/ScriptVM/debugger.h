/******************************************************************************
 * debugger.h: VM のデバッガ（D1 コンソール版。docs/vm-debugger-plan.md・vm-debugger-d1.md）
 *
 * 「Player.cs:56 に来たら止まる」「止まったら次の行へ進む・変数を見る」をコンソールで行う。
 *
 * 止める判定は、実行ループの「詳しく見る版」run<true>（interpreter.cpp）からだけ呼ばれる。
 * ブレークポイントもステップも無い時は IsActive() が false になり、普段の run<false> のまま動く。 */
#ifndef __SCRIPTVM_DEBUGGER_H__
#define __SCRIPTVM_DEBUGGER_H__

#include <cstdint>

namespace scriptvm {

    struct MethodInfo;
    namespace trace { class Tracer; }

    namespace debug {

        // ブレークポイントがあるか、ステップの途中か（このどちらかの時だけ run<true> を使う）
        bool IsActive();

        // 命令を実行する直前に呼ぶ（run<true> から）。止まる条件なら、ここで止まってコマンドを待つ。
        // tracer はトレース中ならその Tracer（止まる前に書きかけの行を書き終えるため）、無ければ nullptr
        void OnInstruction( const MethodInfo &method, std::uint32_t pc, trace::Tracer *tracer );

    }

}

#endif
