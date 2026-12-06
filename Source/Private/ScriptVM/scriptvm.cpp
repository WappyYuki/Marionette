/******************************************************************************
 * scriptvm.cpp: VM の口（Script/scriptvm.h）の実装
 *
 * 読み込んだモジュールと VM スタックをここで1つだけ持つ。
 * 今はメソッドの中から別のメソッドを呼ばない（CALL がない）ので、フレームは常に
 * スタックの先頭に1つだけ。CALL を足す時（M1）は、呼び出し側のレジスタの後ろに
 * 次のフレームを置く（計画書 4.2 の Lua 方式）。 */

#include "Script/scriptvm.h"
#include "Memory/heapsys.h"
#include "Memory/memsys.h"

#include "interpreter.h"
#include "loader.h"

#include <cstdio>
#include <cstring>
#include <string>

#include <Windows.h> // GetModuleFileNameA（exe のフォルダーを調べる）

namespace scriptvm {

    namespace {
        constexpr std::size_t kStackBytes = 1 * memsys::MiB; // VM スタックの大きさ（計画書 4.2）
        constexpr std::size_t kObjectAlign = 16;             // オブジェクトをそろえる境界

        Module module;
        Slot *stack = nullptr;          // VM スタック（レジスタを置く所）
        std::size_t stackSlots = 0;     // VM スタックに置ける Slot の数
        bool loaded = false;
    }

    bool Load( const char *path )
    {
        if( loaded ){
            std::fprintf( stderr, "scriptvm: もう読み込んであります（読み直しはまだできません）\n" );
            return false;
        }

        // .mvm の中身も VM スタックも、終了まで使うので常駐領域から取る
        memsys::Arena &arena = memsys::Persistent();
        const std::size_t mark = arena.Mark();
        if( !LoadModule( path, arena, &module ) ){
            arena.ResetTo( mark ); // 失敗した時は、途中まで確保した分を戻す
            module = Module{};
            return false;
        }
        stackSlots = kStackBytes / sizeof( Slot );
        stack = memsys::NewArray<Slot>( arena, stackSlots );
        if( stack == nullptr ){
            std::fprintf( stderr, "scriptvm: VM スタックを確保できません\n" );
            arena.ResetTo( mark );
            module = Module{};
            return false;
        }
        loaded = true;
        return true;
    }

    bool LoadBesideExe( const char *fileName )
    {
        if( loaded ) return true;

        // exe のパスからファイル名を外し、fileName をつなげる
        char exePath[MAX_PATH] = {};
        const DWORD length = GetModuleFileNameA( nullptr, exePath, MAX_PATH );
        std::string path( exePath, length );
        const std::size_t slash = path.find_last_of( "\\/" );
        path = ( slash == std::string::npos ) ? std::string() : path.substr( 0, slash + 1 );
        path += fileName;

        if( Load( path.c_str() ) ) return true;
        std::fprintf( stderr, "scriptvm: %s を読めませんでした（作り方は docs/vm-step1.md）\n", path.c_str() );
        return false;
    }

    const Module &LoadedModule()
    {
        return module;
    }

    bool IsLoaded()
    {
        return loaded;
    }

    const MethodInfo *FindMethod( const char *fullName )
    {
        // メソッドはまだ少ないので、前から順に名前を比べる
        for( std::uint32_t i = 0; i < module.methodCount; ++i ){
            if( std::strcmp( module.methods[i].name, fullName ) == 0 ) return &module.methods[i];
        }
        return nullptr;
    }

    int ArgCount( const MethodInfo *method )
    {
        return method != nullptr ? method->argCount : 0;
    }

    bool Invoke( const MethodInfo *method, const Slot *args, int argCount, Slot *ret )
    {
        if( !loaded || method == nullptr ) return false;
        if( argCount != method->argCount ){
            std::fprintf( stderr, "scriptvm: %s の引数は %d 個です（%d 個渡されました）\n",
                          method->name, method->argCount, argCount );
            return false;
        }
        if( method->regCount > stackSlots ){
            std::fprintf( stderr, "scriptvm: %s のレジスタが VM スタックに入りません\n", method->name );
            return false;
        }

        // フレームを作る: 引数をレジスタの先頭に写し、残り（ローカル変数・評価スタック用）は 0 にする
        // （C# のローカル変数は 0 で始まる決まり。IL の .locals init）
        Slot *regs = stack;
        for( int i = 0; i < argCount; ++i ) regs[i] = args[i];
        for( std::uint32_t i = argCount; i < method->regCount; ++i ) regs[i] = Slot{};

        Slot discard{};
        return Execute( *method, regs, ret != nullptr ? ret : &discard );
    }

    //------------------------------------------------------------------------ オブジェクト
    const TypeInfo *FindType( const char *fullName )
    {
        for( std::uint32_t i = 0; i < module.typeCount; ++i ){
            if( std::strcmp( module.types[i].name, fullName ) == 0 ) return &module.types[i];
        }
        return nullptr;
    }

    void *NewObject( const TypeInfo *type )
    {
        // C# の new と同じく、フィールドは全て 0 で始まる。GC ができるまでは汎用ヒープ（mimalloc）から取る
        if( type == nullptr ) return nullptr;
        return memsys::CallocAligned( 1, type->size, kObjectAlign );
    }

    void DeleteObject( void *object )
    {
        memsys::Free( object );
    }

}
