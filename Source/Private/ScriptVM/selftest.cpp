/******************************************************************************
 * selftest.cpp: VM の動作確認。GameContent.Calculator と GameContent.Player を VM で実行し、.NET の結果と比べる
 *
 * 下の表の期待値は、GameContent を .NET で実行した出力（Program.Main）を写したもの。
 *   dotnet GameContent/bin/Debug/net10.0/GameContent.dll
 * Calculator.cs・Player.cs や Program.cs の例を変えたら、この表も合わせて直すこと。
 * float はビット列（16 進）で比べる。表示の丸めで差が隠れないようにするため。 */

#include "Script/scriptvm.h"

#include "loader.h"

#include <bit>
#include <cstdio>
#include <cstring>
#include <string>

namespace scriptvm {

    namespace {
        Slot I( std::int32_t v ) { return Slot::I4( v ); }
        Slot F( float v ) { return Slot::R4( v ); }
        Slot Bits( std::uint32_t bits ) { return Slot::R4( std::bit_cast<float>( bits ) ); }

        struct TestCase {
            const char *call;     // 表示（Program.Main の出力と同じ書き方）
            const char *method;   // "GameContent.Calculator::" の後ろの名前
            int argCount;         // this を除いた引数の数（1 か 2）
            Slot a, b;            // 引数
            Slot expected;        // .NET で実行した結果
        };

        const TestCase kCases[] = {
            { "AddI(7, 3)",            "AddI",         2, I( 7 ),          I( 3 ),          I( 10 ) },
            { "AddI(2147483647, 1)",   "AddI",         2, I( 2147483647 ), I( 1 ),          I( -2147483647 - 1 ) },
            { "SubI(3, 10)",           "SubI",         2, I( 3 ),          I( 10 ),         I( -7 ) },
            { "MulI(-6, 7)",           "MulI",         2, I( -6 ),         I( 7 ),          I( -42 ) },
            { "MulI(65536, 65536)",    "MulI",         2, I( 65536 ),      I( 65536 ),      I( 0 ) },
            { "DivI(7, 2)",            "DivI",         2, I( 7 ),          I( 2 ),          I( 3 ) },
            { "DivI(-7, 2)",           "DivI",         2, I( -7 ),         I( 2 ),          I( -3 ) },
            { "RemI(7, 3)",            "RemI",         2, I( 7 ),          I( 3 ),          I( 1 ) },
            { "RemI(-7, 3)",           "RemI",         2, I( -7 ),         I( 3 ),          I( -1 ) },

            { "AddF(7.5, 2)",          "AddF",         2, F( 7.5f ),       F( 2.0f ),       Bits( 0x41180000 ) },
            { "AddF(0.1, 0.2)",        "AddF",         2, F( 0.1f ),       F( 0.2f ),       Bits( 0x3E99999A ) },
            { "SubF(0.3, 0.1)",        "SubF",         2, F( 0.3f ),       F( 0.1f ),       Bits( 0x3E4CCCCE ) },
            { "MulF(-1.5, 4)",         "MulF",         2, F( -1.5f ),      F( 4.0f ),       Bits( 0xC0C00000 ) },
            { "MulF(1e30, 1e30)",      "MulF",         2, F( 1e30f ),      F( 1e30f ),      Bits( 0x7F800000 ) },
            { "DivF(1, 3)",            "DivF",         2, F( 1.0f ),       F( 3.0f ),       Bits( 0x3EAAAAAB ) },
            { "DivF(1, 0)",            "DivF",         2, F( 1.0f ),       F( 0.0f ),       Bits( 0x7F800000 ) },
            { "RemF(7.5, 2)",          "RemF",         2, F( 7.5f ),       F( 2.0f ),       Bits( 0x3FC00000 ) },
            { "RemF(-7.5, 2)",         "RemF",         2, F( -7.5f ),      F( 2.0f ),       Bits( 0xBFC00000 ) },

            { "Combine(7, 3)",         "Combine",      2, I( 7 ),          I( 3 ),          I( 13 ) },
            { "Combine(-5, 4)",        "Combine",      2, I( -5 ),         I( 4 ),          I( 2 ) },
            { "CombineF(7, 3)",        "CombineF",     2, F( 7.0f ),       F( 3.0f ),       Bits( 0x41555555 ) },
            { "CombineF(1.5, 0.25)",   "CombineF",     2, F( 1.5f ),       F( 0.25f ),      Bits( 0x410C0000 ) },
            { "CombineLocal(7, 3)",    "CombineLocal", 2, I( 7 ),          I( 3 ),          I( 13 ) },
            { "CombineLocal(100, -7)", "CombineLocal", 2, I( 100 ),        I( -7 ),         I( -1421 ) },
            { "NegateTwice(21)",       "NegateTwice",  1, I( 21 ),         Slot{},          I( -42 ) },

            { "Average(3, 4)",         "Average",      2, I( 3 ),          I( 4 ),          Bits( 0x40600000 ) },
            { "Average(-1, 2)",        "Average",      2, I( -1 ),         I( 2 ),          Bits( 0x3F000000 ) },
            { "Truncate(3.99)",        "Truncate",     1, F( 3.99f ),      Slot{},          I( 3 ) },
            { "Truncate(-3.99)",       "Truncate",     1, F( -3.99f ),     Slot{},          I( -3 ) },
            { "Truncate(1e10)",        "Truncate",     1, F( 1e10f ),      Slot{},          I( 2147483647 ) },
            { "Scale(3, 0.1)",         "Scale",        2, I( 3 ),          F( 0.1f ),       Bits( 0xBE99999A ) },
        };

        //-------- Player の 2000 フレーム（Program.cs の RunPlayer と同じ入力・同じハッシュ）
        // .NET の結果（dotnet GameContent.dll の「Player ...」の行を写したもの）
        constexpr std::uint32_t kPlayerX = 0x40E9B074;
        constexpr std::uint32_t kPlayerZ = 0xC26DA14B;
        constexpr std::int32_t kFramesInState[3] = { 797, 600, 603 }; // 地面・上昇・下降
        constexpr std::uint32_t kPlayerHash = 0x069333D5;

        // FNV-1a（32 ビット値を 1 つずつ混ぜる）
        std::uint32_t mix( std::uint32_t hash, std::uint32_t value ) { return ( hash ^ value ) * 16777619u; }

        // C# の Player のメソッドを1つ呼ぶ（this と引数を詰めて Invoke）
        Slot call( const char *name, void *self, Slot a = Slot{}, Slot b = Slot{} )
        {
            const std::string fullName = std::string( "GameContent.Player::" ) + name;
            const MethodInfo *method = FindMethod( fullName.c_str() );
            Slot ret{};
            if( method == nullptr ){
                std::printf( "  %s がありません\n", fullName.c_str() );
                return ret;
            }
            const Slot args[3] = { Slot::Ref( self ), a, b };
            Invoke( method, args, method->argCount, &ret );
            return ret;
        }

        bool runPlayerFrames()
        {
            const TypeInfo *type = FindType( "GameContent.Player" );
            if( type == nullptr ){
                std::printf( "  GameContent.Player が .mvm にありません … 不一致\n" );
                return false;
            }
            void *player = NewObject( type ); // C# の new Player() と同じく、フィールドは全て 0
            call( "Init", player, Slot::R4( 1.0f ) );

            std::uint32_t hash = 2166136261u;
            std::int32_t framesInState[3] = {};
            for( int frame = 0; frame < 2000; ++frame ){
                const float lift = call( "UpdateLift", player ).r4;
                if( frame % 50 == 10 ) call( "AddBalloons", player, Slot::I4( 1 ) );
                const float move = static_cast<float>( frame % 7 ) * 0.01f;
                const float rot = static_cast<float>( ( frame % 13 ) - 6 ) * 0.5f;
                call( "Move", player, Slot::R4( move ), Slot::R4( rot ) );

                const std::int32_t state = call( "get_State", player ).i4;
                if( state >= 0 && state < 3 ) framesInState[state]++;
                hash = mix( hash, std::bit_cast<std::uint32_t>( lift ) );
                hash = mix( hash, std::bit_cast<std::uint32_t>( call( "get_X", player ).r4 ) );
                hash = mix( hash, std::bit_cast<std::uint32_t>( call( "get_Y", player ).r4 ) );
                hash = mix( hash, std::bit_cast<std::uint32_t>( call( "get_Z", player ).r4 ) );
                hash = mix( hash, std::bit_cast<std::uint32_t>( call( "get_Yaw", player ).r4 ) );
                hash = mix( hash, static_cast<std::uint32_t>( state ) );
                hash = mix( hash, static_cast<std::uint32_t>( call( "get_BalloonCount", player ).i4 ) );
            }

            const std::uint32_t x = std::bit_cast<std::uint32_t>( call( "get_X", player ).r4 );
            const std::uint32_t z = std::bit_cast<std::uint32_t>( call( "get_Z", player ).r4 );
            DeleteObject( player );

            const bool same = x == kPlayerX && z == kPlayerZ && hash == kPlayerHash &&
                              framesInState[0] == kFramesInState[0] && framesInState[1] == kFramesInState[1] &&
                              framesInState[2] == kFramesInState[2];
            std::printf( "  Player 2000 フレーム: X [0x%08X] Z [0x%08X] 地面 %d / 上昇 %d / 下降 %d ハッシュ 0x%08X … %s\n",
                         x, z, framesInState[0], framesInState[1], framesInState[2], hash, same ? "一致" : "不一致" );
            if( !same ){
                std::printf( "    .NET: X [0x%08X] Z [0x%08X] 地面 %d / 上昇 %d / 下降 %d ハッシュ 0x%08X\n",
                             kPlayerX, kPlayerZ, kFramesInState[0], kFramesInState[1], kFramesInState[2], kPlayerHash );
            }
            return same;
        }
    }

    bool RunSelfTest( const char *mvmFileName )
    {
        std::printf( "---- VM 動作確認: %s\n", mvmFileName );
        if( !LoadBesideExe( mvmFileName ) ){
            std::printf( "---- VM 動作確認: .mvm を読めませんでした（作り方は docs/vm-step1.md）\n" );
            return false;
        }

        int passed = 0;
        int total = 0;
        for( const TestCase &t : kCases ){
            ++total;
            const std::string name = std::string( "GameContent.Calculator::" ) + t.method;
            const MethodInfo *method = FindMethod( name.c_str() );
            if( method == nullptr ){
                std::printf( "  %-24s … 不一致（メソッド %s がありません）\n", t.call, name.c_str() );
                continue;
            }

            // this は今は使わないので null。インスタンスメソッドの最初の引数（r0）として渡す
            const Slot args[3] = { Slot::Ref( nullptr ), t.a, t.b };
            Slot ret{};
            if( !Invoke( method, args, 1 + t.argCount, &ret ) ){
                std::printf( "  %-24s … 不一致（実行できませんでした）\n", t.call );
                continue;
            }

            bool same = false;
            if( method->returnKind == bytecode::ValueKind::R4 ){
                const std::uint32_t got = std::bit_cast<std::uint32_t>( ret.r4 );
                const std::uint32_t want = std::bit_cast<std::uint32_t>( t.expected.r4 );
                same = ( got == want );
                std::printf( "  %-24s = %.9g [0x%08X] … %s", t.call, ret.r4, got, same ? "一致" : "不一致" );
                if( !same ) std::printf( "（.NET: 0x%08X）", want );
            }else{
                same = ( ret.i4 == t.expected.i4 );
                std::printf( "  %-24s = %d … %s", t.call, ret.i4, same ? "一致" : "不一致" );
                if( !same ) std::printf( "（.NET: %d）", t.expected.i4 );
            }
            std::printf( "\n" );
            if( same ) ++passed;
        }

        ++total;
        if( runPlayerFrames() ) ++passed;

        std::printf( "---- VM 動作確認: %d 件中 %d 件が .NET と一致%s\n", total, passed, passed == total ? "" : "（不一致あり）" );
        return passed == total;
    }

}
