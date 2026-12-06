/******************************************************************************
 * dapserver.h: DAP（Debug Adapter Protocol）の通信部分（docs/vm-debugger-d3.md）
 *
 * VS Code などのデバッガの画面（クライアント）と、localhost の TCP でつながる。
 *
 *   クライアント ──TCP──→ 受信スレッド ─→ キュー ─→ メインスレッド（Poll で1つずつ取り出す）
 *   クライアント ←─TCP── メインスレッド（Send）
 *
 * メッセージは「Content-Length: <バイト数>\r\n\r\n<JSON>」の形。
 * 受信スレッドは読んでキューに積むだけで、VM やゲームの物には触らない。
 * 要求への答え（VM の状態を読む・止める・進める）は全てメインスレッドで行う（debugger.cpp）。 */
#ifndef __SCRIPTVM_DAPSERVER_H__
#define __SCRIPTVM_DAPSERVER_H__

#include <string>

#include "minijson.h"

namespace scriptvm::dap {

    // localhost の port で待ち受けを始める（受信スレッドを作る）。失敗したら false
    bool Start( int port );
    // 待ち受けをやめ、つながっていれば切る（終了時）
    void Stop();

    // クライアントがつながっているか
    bool IsConnected();

    // キューからメッセージを1つ取り出す。無ければ false（待たない）
    bool Poll( minijson::Value &message );

    // メッセージを送る。seq（通し番号）はここで付ける
    void Send( minijson::Value message );

    // 要求 request への答えを送る
    void SendResponse( const minijson::Value &request, minijson::Value body = minijson::Value(),
                       bool success = true, const std::string &errorMessage = std::string() );

    // イベントを送る（"stopped"・"initialized"・"terminated" など）
    void SendEvent( const char *event, minijson::Value body = minijson::Value() );

}

#endif
