/******************************************************************************
 * interpreter.h: バイトコードを1命令ずつ実行するループ */
#ifndef __SCRIPTVM_INTERPRETER_H__
#define __SCRIPTVM_INTERPRETER_H__

#include "Script/scriptvm.h"

namespace scriptvm {

    struct MethodInfo;

    // method を実行する。regs は method.regCount 個以上のレジスタで、
    // regs[0] から method.argCount 個に引数が入っていること（残りは 0 で埋めておく）。
    // 戻り値があれば *ret に入れる。実行時エラーは理由を stderr に出して false
    bool Execute( const MethodInfo &method, Slot *regs, Slot *ret );

}

#endif
