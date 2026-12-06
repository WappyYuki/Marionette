/******************************************************************************
 * debugger.cpp: VM のデバッガ（D1 コンソール版。docs/vm-debugger-d1.md）
 *
 * 全体の流れ:
 *   1. 起動時に --vmbreak=Player.cs:56 を読み、行番号表を逆に引いて
 *      「どのメソッドの、どの命令位置で止まるか」に変える（SetBreakpointsFromArgs）
 *   2. 実行ループ（run<true>）が命令ごとに OnInstruction を呼ぶ。
 *      「行の始まりの命令」で、ブレークポイントかステップの条件に合えば止まる
 *   3. 止まったら、コンソールからコマンド（c n s o bt p r b q h）を読んで答える。
 *      c・n・s・o で「次に止まる条件」を決めて、実行に戻る
 *
 * 止まっている間はゲームのメインスレッドがここで待つので、描画も止まる。
 * コンソールから読む時は、待っている間も Windows のメッセージを処理して
 * ウィンドウが「応答なし」にならないようにする。 */

#include "debugger.h"
#include "loader.h"
#include "trace.h"
#include "Script/scriptvm.h"
#include "dapserver.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <string>
#include <unordered_map>
#include <vector>

#include <conio.h>   // _kbhit / _getch（コンソールから1文字ずつ読む）
#include <Windows.h> // PeekMessage（止まっている間のウィンドウのメッセージ）、GetConsoleMode

namespace scriptvm {

    namespace {
        using bytecode::ValueKind;
        using bytecode::RegRole;

        //-------- ブレークポイント（メソッドと、止まる命令位置 = その行の最初の命令）
        struct Breakpoint {
            int id;
            const MethodInfo *method;
            std::uint32_t pc;
            const char *file;       // ソースのフルパス
            std::uint32_t line;
        };
        std::vector<Breakpoint> breakpoints;
        int nextBreakpointId = 1;

        //-------- ステップ（次に止まる条件）
        enum class Step { None, Over, Into, Out };
        Step step = Step::None;
        int stepDepth = 0;          // ステップを始めた時の呼び出しの深さ

        std::string lastCommand = "n"; // 空の行を打った時にくり返すコマンド

        //------------------------------------------------------------------ ファイル名の比べ方
        // spec が "Player.cs" のようにファイル名だけなら、ファイル名の部分で比べる（大文字・小文字は区別しない）。
        // "GameContent/Player.cs" のように / や \ を含む時は、フルパスの後ろの部分で比べる
        bool sameFile( const char *fullPath, const std::string &spec )
        {
            const bool hasDir = spec.find_first_of( "/\\" ) != std::string::npos;
            if( !hasDir ) return _stricmp( FileName( fullPath ), spec.c_str() ) == 0;

            std::string path( fullPath );
            if( spec.size() > path.size() ) return false;
            std::string tail = path.substr( path.size() - spec.size() );
            for( char &c : tail ) if( c == '\\' ) c = '/';
            std::string want = spec;
            for( char &c : want ) if( c == '\\' ) c = '/';
            return _stricmp( tail.c_str(), want.c_str() ) == 0;
        }

        //------------------------------------------------------------------ ソースの1行
        // 止まった行のソースを見せるため、ファイルを1回だけ読んで行ごとに覚えておく
        const std::string *sourceLine( const char *path, std::uint32_t line )
        {
            static std::unordered_map<std::string, std::vector<std::string>> cache;
            auto it = cache.find( path );
            if( it == cache.end() ){
                std::vector<std::string> lines;
                std::ifstream in( path, std::ios::binary );
                std::string s;
                while( std::getline( in, s ) ){
                    if( !s.empty() && s.back() == '\r' ) s.pop_back();
                    lines.push_back( s );
                }
                it = cache.emplace( path, std::move( lines ) ).first;
            }
            if( line == 0 || line > it->second.size() ) return nullptr;
            return &it->second[line - 1];
        }

        //------------------------------------------------------------------ ブレークポイントを置く
        // file の want 行目に置く。その行にコードが無ければ、同じファイルでコードのある次の行にずらす。
        // 置けたらブレークポイントの番号を返し、*placedLine に実際の行を入れる。置けなければ 0
        // （コンソールの b / --vmbreak と、DAP の setBreakpoints の両方から使う）
        int placeBreakpoint( const std::string &file, std::uint32_t want, std::uint32_t *placedLine, bool print )
        {
            // 行番号表を全部見て、want 以上で一番小さい行を探す
            const Module &m = LoadedModule();
            std::uint32_t found = 0;
            for( std::uint32_t i = 0; i < m.methodCount; ++i ){
                const MethodInfo &method = m.methods[i];
                for( std::uint32_t l = 0; l < method.lineCount; ++l ){
                    const LineInfo &li = method.lines[l];
                    if( li.line >= want && li.line > 0 && sameFile( li.file, file ) && ( found == 0 || li.line < found ) ){
                        found = li.line;
                    }
                }
            }
            if( found == 0 ){
                if( print ) std::printf( "vmdbg: %s:%u にはコードのある行が見つかりません（.mvm に入っていないファイルか、行番号が大きすぎます）\n",
                                         file.c_str(), want );
                return 0;
            }

            // その行の最初の命令（メソッドごとに、いちばん前の位置）をブレークポイントにする
            const int id = nextBreakpointId++;
            for( std::uint32_t i = 0; i < m.methodCount; ++i ){
                const MethodInfo &method = m.methods[i];
                for( std::uint32_t l = 0; l < method.lineCount; ++l ){
                    const LineInfo &li = method.lines[l];
                    if( li.line == found && sameFile( li.file, file ) ){
                        breakpoints.push_back( Breakpoint{ id, &method, li.pc, li.file, li.line } );
                        if( print ){
                            std::printf( "vmdbg: ブレークポイント %d: %s:%u（%s の位置 %04X）", id, FileName( li.file ), found,
                                         method.name, li.pc );
                            if( found != want ) std::printf( "  ※ %u 行目にはコードが無いので %u 行目に置きました", want, found );
                            std::printf( "\n" );
                        }
                        break; // 同じメソッドの同じ行の2つ目以降には置かない
                    }
                }
            }
            if( placedLine != nullptr ) *placedLine = found;
            return id;
        }

        // spec（"Player.cs:56"）の形で置く（コンソールの b と --vmbreak）
        void addBreakpoint( const std::string &spec )
        {
            const std::size_t colon = spec.rfind( ':' );
            if( colon == std::string::npos || colon == 0 ){
                std::printf( "vmdbg: 「%s」は ファイル:行 の形ではありません（例: Player.cs:56）\n", spec.c_str() );
                return;
            }
            const std::uint32_t want = static_cast<std::uint32_t>( std::strtoul( spec.c_str() + colon + 1, nullptr, 10 ) );
            placeBreakpoint( spec.substr( 0, colon ), want, nullptr, true );
        }

        //------------------------------------------------------------------ 値の表示
        void printValue( ValueKind kind, const Slot &v )
        {
            switch( kind ){
              case ValueKind::I4:  std::printf( "%d", v.i4 ); break;
              case ValueKind::R4:  std::printf( "%.9g", v.r4 ); break;
              case ValueKind::Ref: std::printf( "%p", v.ref ); break;
              default:             std::printf( "0x%016llX", static_cast<unsigned long long>( v.i8 ) ); break;
            }
        }

        const char *kindName( ValueKind kind )
        {
            switch( kind ){
              case ValueKind::I4:  return "int";
              case ValueKind::R4:  return "float";
              case ValueKind::Ref: return "参照";
              default:             return "?";
            }
        }

        // メソッドの型（"GameContent.Player::UpdateLift" → GameContent.Player の TypeInfo）
        const TypeInfo *ownerType( const MethodInfo &method )
        {
            const char *colon = std::strstr( method.name, "::" );
            if( colon == nullptr ) return nullptr;
            return FindType( std::string( method.name, colon ).c_str() );
        }

        // this のフィールドを1つ表示する
        void printField( const FieldInfo &f, const void *object )
        {
            Slot v{};
            std::memcpy( &v, static_cast<const char *>( object ) + f.offset, 4 );
            std::printf( "    %-16s = ", ( std::string( "this." ) + f.name ).c_str() );
            printValue( f.kind, v );
            std::printf( "    （%s、+%u）\n", kindName( f.kind ), f.offset );
        }

        void printRegister( const MethodInfo &method, const Slot *regs, std::uint32_t i )
        {
            const RegInfo &r = method.regs[i];
            std::printf( "    %-16s = ", r.name );
            printValue( r.kind, regs[i] );
            std::printf( "    （%s、r%u）\n", kindName( r.kind ), i );
        }

        //------------------------------------------------------------------ コマンド
        // p: C# で見える変数（引数・名前のあるローカル変数）と this のフィールド。name があればそれだけ
        void printVariables( const MethodInfo &method, const Slot *regs, const std::string &name )
        {
            bool shown = false;
            for( std::uint32_t i = 0; i < method.regCount; ++i ){
                const RegInfo &r = method.regs[i];
                const bool visible = r.role == RegRole::Arg || r.role == RegRole::Local;
                if( name.empty() ? visible : name == r.name ){
                    printRegister( method, regs, i );
                    shown = true;
                }
            }
            // this（r0 が参照で、メソッドの型が .mvm にある時）のフィールド
            const TypeInfo *type = ownerType( method );
            if( type != nullptr && method.argCount > 0 && method.regs[0].kind == ValueKind::Ref && regs[0].ref != nullptr ){
                for( std::uint32_t f = 0; f < type->fieldCount; ++f ){
                    if( name.empty() || name == type->fields[f].name || name == std::string( "this." ) + type->fields[f].name ){
                        printField( type->fields[f], regs[0].ref );
                        shown = true;
                    }
                }
            }
            if( !shown ) std::printf( "    「%s」という変数・フィールドはありません（p だけで一覧を出せます）\n", name.c_str() );
        }

        // bt: 呼び出し履歴（新しい順）
        void printBacktrace()
        {
            for( int i = CallDepth() - 1, n = 0; i >= 0; --i, ++n ){
                const CallFrame *f = CallFrameAt( i );
                if( f == nullptr ) continue;
                const LineInfo *li = FindLine( *f->method, *f->pc );
                std::printf( "    #%d  %s  ", n, f->method->name );
                if( li != nullptr && li->line > 0 ) std::printf( "%s:%u", FileName( li->file ), li->line );
                else std::printf( "-" );
                std::printf( "  （位置 %04X）\n", *f->pc );
            }
            std::printf( "    （ここから先は C++ の呼び出し元。Visual Studio の C++ の呼び出し履歴で見られます）\n" );
        }

        void printHelp()
        {
            std::printf( "    c          続ける（次のブレークポイントまで）\n"
                         "    n          次の行へ（Enter だけでも前のコマンドをくり返す）\n"
                         "    s / o      中へ / 外へ（C# から C# を呼ぶ命令がまだ無いので、今は n と同じ）\n"
                         "    bt         呼び出し履歴\n"
                         "    p [名前]   変数（引数・ローカル変数）と this のフィールド。名前を付けるとそれだけ\n"
                         "    r          全てのレジスタ（評価スタック用も含む）\n"
                         "    b ファイル:行   ブレークポイントを足す（例: b Player.cs:66）\n"
                         "    q          ブレークポイントを全部外して、最後まで続ける\n"
                         "    h          この一覧\n" );
        }

        //------------------------------------------------------------------ コマンドを1行読む
        // 待っている間も Windows のメッセージを処理する。ウィンドウが閉じられたら（WM_QUIT）"q" を返す
        bool pumpMessages()
        {
            MSG msg;
            while( PeekMessageA( &msg, nullptr, 0, 0, PM_REMOVE ) ){
                if( msg.message == WM_QUIT ){
                    PostQuitMessage( static_cast<int>( msg.wParam ) ); // メインループにも届くように入れ直す
                    return false;
                }
                TranslateMessage( &msg );
                DispatchMessageA( &msg );
            }
            return true;
        }

        std::string readCommand()
        {
            std::printf( "(vmdbg) " );
            std::fflush( stdout );

            HANDLE in = GetStdHandle( STD_INPUT_HANDLE );
            DWORD mode = 0;
            if( !GetConsoleMode( in, &mode ) ){
                // 標準入力がコンソールでない（パイプやファイルからコマンドを流している）時は、そのまま1行読む
                char buf[256];
                if( std::fgets( buf, sizeof( buf ), stdin ) == nullptr ) return "q"; // 入力の終わり
                std::string s( buf );
                while( !s.empty() && ( s.back() == '\n' || s.back() == '\r' ) ) s.pop_back();
                std::printf( "%s\n", s.c_str() );
                return s;
            }

            // コンソールの時は1文字ずつ読み、キーが無い間はウィンドウのメッセージを処理する
            std::string line;
            for( ;; ){
                if( !pumpMessages() ){
                    std::printf( "\nvmdbg: ウィンドウが閉じられたので、デバッガを外して続けます\n" );
                    return "q";
                }
                if( !_kbhit() ){
                    Sleep( 10 );
                    continue;
                }
                const int ch = _getch();
                if( ch == '\r' || ch == '\n' ){
                    std::printf( "\n" );
                    return line;
                }
                if( ch == '\b' ){
                    if( !line.empty() ){
                        line.pop_back();
                        std::printf( "\b \b" );
                    }
                    continue;
                }
                if( ch >= 0x20 && ch < 0x7F ){
                    line += static_cast<char>( ch );
                    std::printf( "%c", ch );
                }
            }
        }

        //------------------------------------------------------------------ DAP（VS Code・Visual Studio とつなぐ。docs/vm-debugger-d3.md）
        // 要求ごとの答え方。止まっている間（paused）と、動いている間（フレームの区切り）の両方から呼ぶ。
        // 実行を再開する要求（continue・next など）が来たら true を返す
        bool dapEnabled = false;          // --vmdap で待ち受けを始めたか
        bool dapConfigured = false;       // クライアントが configurationDone を送ってきたか
        const char *stopKind = "breakpoint"; // DAP の stopped イベントの reason（breakpoint / step / pause）
        int stopBreakpointId = 0;

        std::string valueText( ValueKind kind, const Slot &v )
        {
            char buf[64];
            switch( kind ){
              case ValueKind::I4:  std::snprintf( buf, sizeof( buf ), "%d", v.i4 ); break;
              case ValueKind::R4:  std::snprintf( buf, sizeof( buf ), "%.9g", v.r4 ); break;
              case ValueKind::Ref: std::snprintf( buf, sizeof( buf ), "%p", v.ref ); break;
              default:             std::snprintf( buf, sizeof( buf ), "0x%016llX", static_cast<unsigned long long>( v.i8 ) ); break;
            }
            return buf;
        }

        minijson::Value variable( const std::string &name, const std::string &value, const char *type )
        {
            minijson::Value v = minijson::Value::Object();
            v.Set( "name", name ).Set( "value", value ).Set( "type", type ).Set( "variablesReference", 0 );
            return v;
        }

        // 変数の一覧の番号（variablesReference）= フレームの番号 × 4 + 種類（1: ローカル、2: this、3: レジスタ）
        // フレームの番号は CallFrameAt の添字 + 1（0 は「中身なし」の意味なので使わない）
        constexpr int kScopeLocals = 1, kScopeThis = 2, kScopeRegisters = 3;

        minijson::Value variablesOf( int reference )
        {
            minijson::Value list = minijson::Value::Array();
            const CallFrame *f = CallFrameAt( reference / 4 - 1 );
            if( f == nullptr ) return list;
            const MethodInfo &method = *f->method;
            const int scope = reference % 4;
            for( std::uint32_t i = 0; i < method.regCount && scope != kScopeThis; ++i ){
                const RegInfo &r = method.regs[i];
                const bool visible = r.role == RegRole::Arg || r.role == RegRole::Local;
                if( scope == kScopeLocals && !visible ) continue;
                const std::string name = scope == kScopeRegisters ? "r" + std::to_string( i ) + " " + r.name : r.name;
                list.Push( variable( name, valueText( r.kind, f->regs[i] ), kindName( r.kind ) ) );
            }
            const TypeInfo *type = ownerType( method );
            if( scope == kScopeThis && type != nullptr && f->regs[0].ref != nullptr ){
                for( std::uint32_t k = 0; k < type->fieldCount; ++k ){
                    const FieldInfo &field = type->fields[k];
                    Slot v{};
                    std::memcpy( &v, static_cast<const char *>( f->regs[0].ref ) + field.offset, 4 );
                    list.Push( variable( field.name, valueText( field.kind, v ), kindName( field.kind ) ) );
                }
            }
            return list;
        }

        // DAP の setBreakpoints: そのファイルのブレークポイントを全部置き直す
        minijson::Value setBreakpointsFor( const minijson::Value &args )
        {
            const std::string path = args["source"]["path"].Str();
            // このファイルの古いブレークポイントを外す
            for( std::size_t i = 0; i < breakpoints.size(); ){
                if( sameFile( breakpoints[i].file, path ) ) breakpoints.erase( breakpoints.begin() + static_cast<std::ptrdiff_t>( i ) );
                else ++i;
            }
            // 新しい形は breakpoints: [{ line }]、古い形は lines: [ 行 ]
            std::vector<std::uint32_t> lines;
            const minijson::Value &bps = args["breakpoints"];
            for( std::size_t i = 0; i < bps.Size(); ++i ) lines.push_back( static_cast<std::uint32_t>( bps[i]["line"].Int() ) );
            if( bps.Size() == 0 ) for( std::size_t i = 0; i < args["lines"].Size(); ++i ) lines.push_back( static_cast<std::uint32_t>( args["lines"][i].Int() ) );

            minijson::Value result = minijson::Value::Array();
            for( std::uint32_t want : lines ){
                std::uint32_t placed = 0;
                const int id = placeBreakpoint( path, want, &placed, false );
                minijson::Value bp = minijson::Value::Object();
                bp.Set( "verified", id != 0 ).Set( "line", static_cast<int>( id != 0 ? placed : want ) );
                if( id != 0 ) bp.Set( "id", id );
                else bp.Set( "message", "この行には VM で実行するコードがありません（.mvm を作り直しましたか？）" );
                result.Push( std::move( bp ) );
                std::printf( "vmdbg: DAP ブレークポイント %s:%u → %s\n", FileName( path.c_str() ), want,
                             id != 0 ? ( std::to_string( placed ) + " 行目に置きました" ).c_str() : "置けません" );
            }
            minijson::Value body = minijson::Value::Object();
            body.Set( "breakpoints", std::move( result ) );
            return body;
        }

        // 1つの要求に答える。再開するなら true
        bool handleDapRequest( const minijson::Value &req, bool paused )
        {
            const std::string &cmd = req["command"].Str();
            const minijson::Value &args = req["arguments"];

            if( cmd == "initialize" ){
                minijson::Value caps = minijson::Value::Object();
                caps.Set( "supportsConfigurationDoneRequest", true )
                    .Set( "supportsEvaluateForHovers", true );
                dap::SendResponse( req, std::move( caps ) );
                dap::SendEvent( "initialized" ); // これを受けてクライアントがブレークポイントを送ってくる
                return false;
            }
            if( cmd == "launch" || cmd == "attach" ){ dap::SendResponse( req ); return false; }
            if( cmd == "setBreakpoints" ){ dap::SendResponse( req, setBreakpointsFor( args ) ); return false; }
            if( cmd == "setExceptionBreakpoints" ){ dap::SendResponse( req ); return false; }
            if( cmd == "configurationDone" ){ dapConfigured = true; dap::SendResponse( req ); return false; }
            if( cmd == "threads" ){
                minijson::Value t = minijson::Value::Object();
                t.Set( "id", 1 ).Set( "name", "VM（メインスレッド）" );
                minijson::Value body = minijson::Value::Object();
                body.Set( "threads", minijson::Value::Array().Push( std::move( t ) ) );
                dap::SendResponse( req, std::move( body ) );
                return false;
            }
            if( cmd == "stackTrace" ){
                minijson::Value frames = minijson::Value::Array();
                if( paused ){
                    for( int i = CallDepth() - 1; i >= 0; --i ){
                        const CallFrame *f = CallFrameAt( i );
                        if( f == nullptr ) continue;
                        const LineInfo *li = FindLine( *f->method, *f->pc );
                        minijson::Value fr = minijson::Value::Object();
                        fr.Set( "id", i + 1 ).Set( "name", f->method->name ).Set( "column", 1 )
                          .Set( "line", static_cast<int>( li != nullptr ? li->line : 0 ) );
                        if( li != nullptr && li->line > 0 ){
                            minijson::Value src = minijson::Value::Object();
                            src.Set( "name", FileName( li->file ) ).Set( "path", li->file );
                            fr.Set( "source", std::move( src ) );
                        }
                        frames.Push( std::move( fr ) );
                    }
                }
                minijson::Value body = minijson::Value::Object();
                body.Set( "totalFrames", static_cast<int>( frames.Size() ) );
                body.Set( "stackFrames", std::move( frames ) );
                dap::SendResponse( req, std::move( body ) );
                return false;
            }
            if( cmd == "scopes" ){
                const int frameId = args["frameId"].Int();
                minijson::Value scopes = minijson::Value::Array();
                auto scope = [&]( const char *name, int kind ){
                    minijson::Value s = minijson::Value::Object();
                    s.Set( "name", name ).Set( "variablesReference", frameId * 4 + kind ).Set( "expensive", false );
                    scopes.Push( std::move( s ) );
                };
                scope( "ローカル", kScopeLocals );
                scope( "this のフィールド", kScopeThis );
                scope( "レジスタ（VM）", kScopeRegisters );
                minijson::Value body = minijson::Value::Object();
                body.Set( "scopes", std::move( scopes ) );
                dap::SendResponse( req, std::move( body ) );
                return false;
            }
            if( cmd == "variables" ){
                minijson::Value body = minijson::Value::Object();
                body.Set( "variables", paused ? variablesOf( args["variablesReference"].Int() ) : minijson::Value::Array() );
                dap::SendResponse( req, std::move( body ) );
                return false;
            }
            if( cmd == "evaluate" ){
                // マウスを乗せた変数名・ウォッチの名前を、ローカル変数と this のフィールドから探す（式の計算はしない）
                std::string name = args["expression"].Str();
                if( name.rfind( "this.", 0 ) == 0 ) name = name.substr( 5 );
                const int frameId = args["frameId"].Int() > 0 ? args["frameId"].Int() : CallDepth();
                if( paused ){
                    for( int kind : { kScopeLocals, kScopeThis } ){
                        const minijson::Value list = variablesOf( frameId * 4 + kind );
                        for( std::size_t i = 0; i < list.Size(); ++i ){
                            if( list[i]["name"].Str() == name ){
                                minijson::Value body = minijson::Value::Object();
                                body.Set( "result", list[i]["value"].Str() ).Set( "type", list[i]["type"].Str() ).Set( "variablesReference", 0 );
                                dap::SendResponse( req, std::move( body ) );
                                return false;
                            }
                        }
                    }
                }
                dap::SendResponse( req, minijson::Value(), false, "変数名だけを見られます（式の計算はまだできません）" );
                return false;
            }
            if( cmd == "pause" ){
                // 次に VM が実行する行で止める
                dap::SendResponse( req );
                if( !paused ){ step = Step::Into; stepDepth = CallDepth(); stopKind = "pause"; }
                return false;
            }
            if( cmd == "continue" ){
                minijson::Value body = minijson::Value::Object();
                body.Set( "allThreadsContinued", true );
                dap::SendResponse( req, std::move( body ) );
                step = Step::None;
                return paused;
            }
            if( cmd == "next" || cmd == "stepIn" || cmd == "stepOut" ){
                dap::SendResponse( req );
                if( paused ){
                    step = cmd == "next" ? Step::Over : cmd == "stepIn" ? Step::Into : Step::Out;
                    stepDepth = CallDepth();
                    stopKind = "step";
                }
                return paused;
            }
            if( cmd == "disconnect" || cmd == "terminate" ){
                const bool lost = args["__connectionLost"].Bool();
                if( !lost ) dap::SendResponse( req );
                breakpoints.clear();
                step = Step::None;
                std::printf( "vmdbg: デバッガ（DAP）が%s。ブレークポイントを外して続けます\n", lost ? "切れました" : "外れました" );
                if( cmd == "terminate" || args["terminateDebuggee"].Bool() ) PostQuitMessage( 0 ); // デバッガの停止ボタン: ゲームも終える
                return true;
            }
            dap::SendResponse( req, minijson::Value(), false, "この要求にはまだ対応していません: " + cmd );
            return false;
        }

        // 動いている間に届いた要求を全部処理する（フレームの区切り・起動時の待ち）
        void pollDap()
        {
            minijson::Value req;
            while( dap::Poll( req ) ) handleDapRequest( req, false );
        }

        //------------------------------------------------------------------ 止まる
        void pause( const MethodInfo &method, std::uint32_t pc, const LineInfo &li, const char *reason )
        {
            const CallFrame *frame = CallFrameAt( CallDepth() - 1 );
            Slot *regs = frame != nullptr ? frame->regs : nullptr;

            std::printf( "\n⏸ %s で止まりました: %s:%u  %s（位置 %04X %s）\n", reason, FileName( li.file ), li.line,
                         ShortName( method.name ), pc, bytecode::kOpInfo[method.code[pc]].name );
            if( const std::string *src = sourceLine( li.file, li.line ) ) std::printf( "  %5u | %s\n", li.line, src->c_str() );

            //-------- DAP のクライアントがつながっている時は、画面（VS Code など）からの要求を待つ
            if( dapEnabled && dap::IsConnected() ){
                minijson::Value body = minijson::Value::Object();
                body.Set( "reason", stopKind ).Set( "threadId", 1 ).Set( "allThreadsStopped", true ).Set( "description", reason );
                if( stopBreakpointId != 0 ) body.Set( "hitBreakpointIds", minijson::Value::Array().Push( stopBreakpointId ) );
                dap::SendEvent( "stopped", std::move( body ) );
                std::printf( "vmdbg: デバッガの画面で操作してください（続ける・ステップ・変数）\n" );
                std::fflush( stdout );
                for( ;; ){
                    if( !pumpMessages() ){ // ウィンドウが閉じられた
                        breakpoints.clear();
                        step = Step::None;
                        return;
                    }
                    minijson::Value req;
                    bool resume = false;
                    while( !resume && dap::Poll( req ) ) resume = handleDapRequest( req, true );
                    if( resume ) return;
                    Sleep( 5 );
                }
            }

            //-------- コンソールのコマンドを待つ
            for( ;; ){
                std::string cmd = readCommand();
                if( cmd.empty() ) cmd = lastCommand;
                // 先頭の語と、その後ろ（引数）に分ける
                const std::size_t sp = cmd.find( ' ' );
                const std::string word = cmd.substr( 0, sp );
                std::string arg = sp == std::string::npos ? std::string() : cmd.substr( sp + 1 );
                while( !arg.empty() && arg.front() == ' ' ) arg.erase( arg.begin() );

                if( word == "c" ){ lastCommand = cmd; step = Step::None; return; }
                if( word == "n" ){ lastCommand = cmd; step = Step::Over; stepDepth = CallDepth(); return; }
                if( word == "s" ){ lastCommand = cmd; step = Step::Into; stepDepth = CallDepth(); return; }
                if( word == "o" ){ lastCommand = cmd; step = Step::Out; stepDepth = CallDepth(); return; }
                if( word == "q" ){
                    breakpoints.clear();
                    step = Step::None;
                    std::printf( "vmdbg: ブレークポイントを全部外しました。最後まで続けます\n" );
                    return;
                }
                if( word == "bt" ){ printBacktrace(); continue; }
                if( word == "p" ){ if( regs != nullptr ) printVariables( method, regs, arg ); continue; }
                if( word == "r" ){
                    if( regs != nullptr ) for( std::uint32_t i = 0; i < method.regCount; ++i ) printRegister( method, regs, i );
                    continue;
                }
                if( word == "b" ){ addBreakpoint( arg ); continue; }
                if( word == "h" || word == "?" ){ printHelp(); continue; }
                std::printf( "    「%s」は知らないコマンドです。h で一覧を出せます\n", word.c_str() );
            }
        }
    }

    //------------------------------------------------------------------------ 公開している関数
    void SetBreakpointsFromArgs( int argc, char *argv[] )
    {
        for( int i = 1; i < argc; ++i ){
            if( std::strncmp( argv[i], "--vmbreak=", 10 ) != 0 ) continue;
            if( !IsLoaded() ){
                std::printf( "vmdbg: .mvm を読めていないので、ブレークポイントを置けません\n" );
                return;
            }
            addBreakpoint( argv[i] + 10 );
        }
        if( !breakpoints.empty() ) std::printf( "vmdbg: 止まったら h でコマンドの一覧を出せます\n" );
    }

    bool StartDebugServerFromArgs( int argc, char *argv[] )
    {
        int port = 0;
        for( int i = 1; i < argc; ++i ){
            if( std::strcmp( argv[i], "--vmdap" ) == 0 ) port = 4711;
            else if( std::strncmp( argv[i], "--vmdap=", 8 ) == 0 ) port = std::atoi( argv[i] + 8 );
        }
        if( port == 0 ) return true; // --vmdap なし
        if( !IsLoaded() ){
            std::printf( "vmdbg: .mvm を読めていないので、デバッガの待ち受けを始めません\n" );
            return false;
        }
        if( !dap::Start( port ) ) return false;
        dapEnabled = true;

        // クライアントがつながり、ブレークポイントを送り終える（configurationDone）まで待つ。
        // 先に動き出すと、最初のフレームのブレークポイントを逃すため
        std::printf( "vmdbg: デバッガ（DAP）の接続を待っています（127.0.0.1:%d）。ゲームはデバッガがつながるまで始まりません\n"
                     "vmdbg:   VS Code   … 「実行とデバッグ」で attach の構成を開始\n"
                     "vmdbg:   Visual Studio … コマンド ウィンドウで DebugAdapterHost.Launch /LaunchJson:\"...\\Tools\\VmDap\\vs-debugadapterhost.json\"\n"
                     "vmdbg:   やめる時は Ctrl+C（docs/vm-debugger-d3.md・vm-debugger-vs.md）\n", port );
        std::fflush( stdout );
        // 待っている間、つながったか・何が届いたかが分かるように、10 秒ごとに今の状態を出す
        ULONGLONG lastNotice = GetTickCount64();
        while( !dapConfigured ){
            minijson::Value req;
            while( dap::Poll( req ) ){
                std::printf( "vmdbg: ← %s\n", req["command"].Str().c_str() ); // 届いた要求（つながらない時の手がかり）
                handleDapRequest( req, false );
            }
            Sleep( 10 );
            if( GetTickCount64() - lastNotice >= 10000 ){
                lastNotice = GetTickCount64();
                std::printf( "vmdbg: まだ待っています（%s）\n", dap::IsConnected()
                             ? "つながっています。デバッガからの開始の合図（configurationDone）を待っています"
                             : "まだ誰もつながっていません" );
                std::fflush( stdout );
            }
        }
        std::printf( "vmdbg: デバッガの準備ができました。ゲームを始めます\n" );
        return true;
    }

    void DebugPollFrame()
    {
        if( dapEnabled ) pollDap();
    }

    void DebugShutdown()
    {
        if( !dapEnabled ) return;
        if( dap::IsConnected() ){
            minijson::Value body = minijson::Value::Object();
            body.Set( "exitCode", 0 );
            dap::SendEvent( "exited", std::move( body ) );
            dap::SendEvent( "terminated" );
        }
        dap::Stop();
        dapEnabled = false;
    }

    namespace debug {

        bool IsActive()
        {
            return !breakpoints.empty() || step != Step::None;
        }

        void OnInstruction( const MethodInfo &method, std::uint32_t pc, trace::Tracer *tracer )
        {
            // 行の始まりの命令（行番号表にちょうどこの位置がある）でだけ止まる。行の無い所（"-"）では止まらない
            const LineInfo *li = FindLine( method, pc );
            if( li == nullptr || li->pc != pc || li->line == 0 ) return;

            const char *reason = nullptr;
            const int depth = CallDepth();
            switch( step ){
              case Step::Into: reason = std::strcmp( stopKind, "pause" ) == 0 ? "一時停止" : "ステップ（中へ）"; break;
              case Step::Over: if( depth <= stepDepth ) reason = "ステップ（次へ）"; break;
              // 外へ: 今より浅い所の次の行。今は CALL が無く深さはいつも 1 なので、n と同じく次の行で止まる
              case Step::Out:  if( depth < stepDepth || stepDepth <= 1 ) reason = "ステップ（外へ）"; break;
              case Step::None: break;
            }
            stopBreakpointId = 0;
            if( reason == nullptr ){
                for( const Breakpoint &bp : breakpoints ){
                    if( bp.method == &method && bp.pc == pc ){
                        static char buf[64];
                        std::snprintf( buf, sizeof( buf ), "ブレークポイント %d", bp.id );
                        reason = buf;
                        stopKind = "breakpoint";
                        stopBreakpointId = bp.id;
                        break;
                    }
                }
            }
            if( reason == nullptr ) return;

            if( tracer != nullptr ) tracer->Flush();
            step = Step::None;
            pause( method, pc, *li, reason );
            stopKind = "step"; // 次に止まるのは、たいていステップ（ブレークポイントならその時に上書きする）
            std::fflush( stdout );
        }

    }

}
