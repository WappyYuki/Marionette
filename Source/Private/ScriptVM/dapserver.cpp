/******************************************************************************
 * dapserver.cpp: DAP の通信部分（TCP の待ち受け・受信スレッド・キュー・送信）
 *
 * Debug ビルドだけに入る。Winsock（Windows のソケット）を使う。 */

#include <winsock2.h> // Windows.h より先に入れる（古い winsock.h と重ならないように）
#include <ws2tcpip.h>

#include "dapserver.h"

#include <atomic>
#include <cstdio>
#include <cstring>
#include <deque>
#include <mutex>
#include <thread>

#pragma comment( lib, "ws2_32.lib" )

namespace scriptvm::dap {

    namespace {
        SOCKET listener = INVALID_SOCKET;   // 待ち受け用
        SOCKET client = INVALID_SOCKET;     // つながっているクライアント
        std::atomic<bool> connected{ false };
        std::atomic<bool> stopping{ false };
        std::thread receiver;

        std::mutex queueMutex;
        std::deque<std::string> queue;      // 受け取ったメッセージ（JSON の文字列）

        std::mutex sendMutex;
        int nextSeq = 1;

        // ソケットから n バイトちょうど読む。切れたら false
        bool recvAll( SOCKET s, char *buf, int n )
        {
            while( n > 0 ){
                const int r = recv( s, buf, n, 0 );
                if( r <= 0 ) return false;
                buf += r;
                n -= r;
            }
            return true;
        }

        // 1つのメッセージを読む: ヘッダ（空行まで）から Content-Length を取り、その長さの本体を読む
        bool readMessage( SOCKET s, std::string &body )
        {
            std::string header;
            char c;
            while( header.size() < 4 || header.compare( header.size() - 4, 4, "\r\n\r\n" ) != 0 ){
                if( !recvAll( s, &c, 1 ) ) return false;
                header += c;
                if( header.size() > 1024 ) return false; // ヘッダが長すぎる（壊れている）
            }
            const char *key = "Content-Length:";
            const std::size_t at = header.find( key );
            if( at == std::string::npos ) return false;
            const int length = std::atoi( header.c_str() + at + std::strlen( key ) );
            if( length <= 0 || length > 16 * 1024 * 1024 ) return false;
            body.resize( static_cast<std::size_t>( length ) );
            return recvAll( s, body.data(), length );
        }

        // 受信スレッド: クライアントを待ち、つながったらメッセージを読んでキューに積む。切れたら次を待つ
        void receiveLoop()
        {
            while( !stopping ){
                SOCKET s = accept( listener, nullptr, nullptr );
                if( s == INVALID_SOCKET ) break; // Stop() で待ち受けを閉じた
                {
                    std::lock_guard<std::mutex> lock( sendMutex );
                    client = s;
                    nextSeq = 1;
                }
                connected = true;
                std::printf( "vmdbg: デバッガ（DAP）がつながりました\n" );

                std::string body;
                while( readMessage( s, body ) ){
                    std::lock_guard<std::mutex> lock( queueMutex );
                    queue.push_back( std::move( body ) );
                }

                connected = false;
                {
                    std::lock_guard<std::mutex> lock( sendMutex );
                    if( client != INVALID_SOCKET ) closesocket( client ); // Stop() が先に閉じていれば何もしない
                    client = INVALID_SOCKET;
                }
                // 切れたことをメインスレッドにも知らせる（debugger.cpp がブレークポイントを外して続ける）
                std::lock_guard<std::mutex> lock( queueMutex );
                queue.push_back( "{\"type\":\"request\",\"command\":\"disconnect\",\"seq\":0,\"arguments\":{\"__connectionLost\":true}}" );
            }
        }
    }

    bool Start( int port )
    {
        WSADATA wsa;
        if( WSAStartup( MAKEWORD( 2, 2 ), &wsa ) != 0 ) return false;

        listener = socket( AF_INET, SOCK_STREAM, IPPROTO_TCP );
        if( listener == INVALID_SOCKET ) return false;

        // 同じ PC からだけ受け付ける（127.0.0.1）
        sockaddr_in addr = {};
        addr.sin_family = AF_INET;
        addr.sin_port = htons( static_cast<u_short>( port ) );
        inet_pton( AF_INET, "127.0.0.1", &addr.sin_addr );
        if( bind( listener, reinterpret_cast<sockaddr *>( &addr ), sizeof( addr ) ) != 0 || listen( listener, 1 ) != 0 ){
            std::fprintf( stderr, "vmdbg: ポート %d で待ち受けられません（ほかのプログラムが使っているかもしれません）\n", port );
            closesocket( listener );
            listener = INVALID_SOCKET;
            return false;
        }
        stopping = false;
        receiver = std::thread( receiveLoop );
        return true;
    }

    void Stop()
    {
        if( listener == INVALID_SOCKET ) return;
        stopping = true;
        closesocket( listener ); // accept を終わらせる
        listener = INVALID_SOCKET;
        {
            // 受信スレッドの recv を終わらせる。Windows では shutdown() だけでは待ち続けることがあるので、
            // ソケットを閉じてしまう（recv はエラーで戻る）
            std::lock_guard<std::mutex> lock( sendMutex );
            if( client != INVALID_SOCKET ){
                shutdown( client, SD_SEND ); // 送った物（terminated イベント）を先にきちんと届け終える
                closesocket( client );
            }
            client = INVALID_SOCKET;
        }
        if( receiver.joinable() ) receiver.join();
        WSACleanup();
    }

    bool IsConnected()
    {
        return connected;
    }

    bool Poll( minijson::Value &message )
    {
        std::string text;
        {
            std::lock_guard<std::mutex> lock( queueMutex );
            if( queue.empty() ) return false;
            text = std::move( queue.front() );
            queue.pop_front();
        }
        message = minijson::Parse( text );
        return true;
    }

    void Send( minijson::Value message )
    {
        std::lock_guard<std::mutex> lock( sendMutex );
        if( client == INVALID_SOCKET ) return;
        message.Set( "seq", nextSeq++ );
        const std::string body = message.Dump();
        const std::string data = "Content-Length: " + std::to_string( body.size() ) + "\r\n\r\n" + body;
        send( client, data.data(), static_cast<int>( data.size() ), 0 );
    }

    void SendResponse( const minijson::Value &request, minijson::Value body, bool success, const std::string &errorMessage )
    {
        minijson::Value m = minijson::Value::Object();
        m.Set( "type", "response" )
         .Set( "request_seq", request["seq"].Int() )
         .Set( "command", request["command"].Str() )
         .Set( "success", success );
        if( !errorMessage.empty() ) m.Set( "message", errorMessage );
        if( !body.IsNull() ) m.Set( "body", std::move( body ) );
        Send( std::move( m ) );
    }

    void SendEvent( const char *event, minijson::Value body )
    {
        minijson::Value m = minijson::Value::Object();
        m.Set( "type", "event" ).Set( "event", event );
        if( !body.IsNull() ) m.Set( "body", std::move( body ) );
        Send( std::move( m ) );
    }

}
