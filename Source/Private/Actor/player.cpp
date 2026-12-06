/******************************************************************************
 * player.cpp: プレイヤー（赤い立方体）のデータと描画
 *
 * Debug ビルド（MARIONETTE_VM）では、ロジックを C# の GameContent/Player.cs で動かす。
 * 各関数は「C# のオブジェクトがあれば VM で C# のメソッドを呼ぶ → 結果を写し取って戻る」、
 * 無ければ（Release、または .mvm に Player が無い時）その下の C++ のロジックを使う。 */

#include "Actor/player.h"

#include <cmath>
#include <cstdio>

#include "Render/glheaders.h"
#include "Render/shapes.h"

#if MARIONETTE_VM
#include "Script/scriptvm.h"
#endif

// draw.cpp
void setMaterialRedPlastic( void );

#if MARIONETTE_VM
namespace {

    using scriptvm::Slot;

    // C# の GameContent.Player の型とメソッド（初めて使う時に名前で探して覚えておく）
    struct ScriptPlayer {
        const scriptvm::TypeInfo *type = nullptr;
        const scriptvm::MethodInfo *init = nullptr;
        const scriptvm::MethodInfo *setPosition = nullptr;
        const scriptvm::MethodInfo *updateLift = nullptr;
        const scriptvm::MethodInfo *addBalloons = nullptr;
        const scriptvm::MethodInfo *move = nullptr;
        const scriptvm::MethodInfo *getX = nullptr;    // プロパティ X の get（C# のコンパイラが get_X という名前にする）
        const scriptvm::MethodInfo *getY = nullptr;
        const scriptvm::MethodInfo *getZ = nullptr;
        const scriptvm::MethodInfo *getYaw = nullptr;
        const scriptvm::MethodInfo *getDia = nullptr;
        const scriptvm::MethodInfo *getState = nullptr;
        const scriptvm::MethodInfo *getBalloonCount = nullptr;
        bool ok = false;
    };

    const ScriptPlayer &scriptPlayer()
    {
        static ScriptPlayer sp;
        static bool searched = false;
        if( searched ) return sp;
        searched = true;

        if( !scriptvm::LoadBesideExe( "GameContent.mvm" ) ) return sp;
        sp.type = scriptvm::FindType( "GameContent.Player" );
        sp.init = scriptvm::FindMethod( "GameContent.Player::Init" );
        sp.setPosition = scriptvm::FindMethod( "GameContent.Player::SetPosition" );
        sp.updateLift = scriptvm::FindMethod( "GameContent.Player::UpdateLift" );
        sp.addBalloons = scriptvm::FindMethod( "GameContent.Player::AddBalloons" );
        sp.move = scriptvm::FindMethod( "GameContent.Player::Move" );
        sp.getX = scriptvm::FindMethod( "GameContent.Player::get_X" );
        sp.getY = scriptvm::FindMethod( "GameContent.Player::get_Y" );
        sp.getZ = scriptvm::FindMethod( "GameContent.Player::get_Z" );
        sp.getYaw = scriptvm::FindMethod( "GameContent.Player::get_Yaw" );
        sp.getDia = scriptvm::FindMethod( "GameContent.Player::get_Dia" );
        sp.getState = scriptvm::FindMethod( "GameContent.Player::get_State" );
        sp.getBalloonCount = scriptvm::FindMethod( "GameContent.Player::get_BalloonCount" );
        sp.ok = sp.type && sp.init && sp.setPosition && sp.updateLift && sp.addBalloons && sp.move &&
                sp.getX && sp.getY && sp.getZ && sp.getYaw && sp.getDia && sp.getState && sp.getBalloonCount;
        if( !sp.ok ){
            std::fprintf( stderr, "Player: GameContent.mvm に GameContent.Player がありません。C++ のロジックで動かします\n" );
        }
        return sp;
    }

    // C# のメソッドを VM で呼ぶ。引数は this（self）の後ろに a, b, c の順に並べる（使う数だけ）
    Slot invoke( const scriptvm::MethodInfo *method, void *self, Slot a = Slot{}, Slot b = Slot{}, Slot c = Slot{} )
    {
        const Slot args[4] = { Slot::Ref( self ), a, b, c };
        Slot ret{};
        if( !scriptvm::Invoke( method, args, scriptvm::ArgCount( method ), &ret ) ){
            std::fprintf( stderr, "Player: C# のメソッドを実行できませんでした\n" );
        }
        return ret;
    }

}
#endif

Player::~Player()
{
#if MARIONETTE_VM
    scriptvm::DeleteObject( script_ );
    script_ = nullptr;
#endif
}

void Player::pullFromScript()
{
#if MARIONETTE_VM
    // C# 側が持っている状態を、描画や BalloonGame から読めるように C++ 側へ写す
    const ScriptPlayer &sp = scriptPlayer();
    x_ = invoke( sp.getX, script_ ).r4;
    y_ = invoke( sp.getY, script_ ).r4;
    z_ = invoke( sp.getZ, script_ ).r4;
    yaw_ = invoke( sp.getYaw, script_ ).r4;
    dia_ = invoke( sp.getDia, script_ ).r4;
    liftState_ = invoke( sp.getState, script_ ).i4;
    balloonCount_ = invoke( sp.getBalloonCount, script_ ).i4;
#endif
}

void Player::Init( float dia )
{
	roll_ = pitch_ = 0.0f; // C# の Player が持たない姿勢と表示は C++ 側で決める
	visible_ = true;

#if MARIONETTE_VM
	if( script_ == nullptr ){
		const ScriptPlayer &sp = scriptPlayer();
		if( sp.ok ){
			script_ = scriptvm::NewObject( sp.type ); // C# の new Player() と同じく、フィールドは全て 0
			std::printf( "Player: ロジックは C#（GameContent/Player.cs）を VM で動かします\n" );
		}
	}
	if( script_ != nullptr ){
		invoke( scriptPlayer().init, script_, Slot::R4( dia ) );
		pullFromScript();
		return;
	}
#endif

	x_ = y_ = z_ = 0.0f;
	yaw_ = 0.0f;
	dia_ = dia;
	liftState_ = OnGround;
	balloonCount_ = 0;
}

float Player::UpdateLift()
{
#if MARIONETTE_VM
	if( script_ != nullptr ){
		const float lift = invoke( scriptPlayer().updateLift, script_ ).r4;
		pullFromScript();
		return lift;
	}
#endif

	float lift = 0.0f;
	switch( liftState_ ){
	  case OnGround:
		y_ = 0.0f;
		break;
	  case Rising:
		y_ += 0.05f;
		lift = 0.05f;
		break;
	  case Falling:
		y_ -= 0.05f;
		balloonCount_ = 0;
		lift = -0.05f;
		break;
	}

	if( balloonCount_ == 5 && y_ < 10 ){
		liftState_ = Rising; // 上昇時の状態遷移
	}

	if( y_ >= 10 ){
		liftState_ = Falling; //下降時の状態遷移
	}
	else if( y_ < 0 ){
		liftState_ = OnGround;
	}
	return lift;
}

void Player::AddBalloons( int count )
{
#if MARIONETTE_VM
	if( script_ != nullptr ){
		invoke( scriptPlayer().addBalloons, script_, Slot::I4( count ) );
		pullFromScript();
		return;
	}
#endif

	balloonCount_ += count;
}

void Player::Move( float move, float rot )
{
#if MARIONETTE_VM
	if( script_ != nullptr ){
		invoke( scriptPlayer().move, script_, Slot::R4( move ), Slot::R4( rot ) );
		pullFromScript();
		return;
	}
#endif

	//// 回転方向の更新
	yaw_ += rot;

	//// 位置の更新
	const float dx = - move * sinf( yaw_ / 180.0f * 3.14f ); //X軸方向の移動量
	const float dz = - move * cosf( yaw_ / 180.0f * 3.14f ); //Z軸方向の移動量
	x_ += dx;
	z_ += dz;
}

void Player::SetPosition( float x, float y, float z )
{
#if MARIONETTE_VM
	if( script_ != nullptr ){
		invoke( scriptPlayer().setPosition, script_, Slot::R4( x ), Slot::R4( y ), Slot::R4( z ) );
		pullFromScript();
		return;
	}
#endif

	Actor::SetPosition( x, y, z );
}

void Player::DrawShape() const
{
	setMaterialRedPlastic();
	shapes::SolidCube( dia_ );
}
