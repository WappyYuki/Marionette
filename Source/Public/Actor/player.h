/******************************************************************************
 * player.h: プレイヤー（赤い立方体）のデータと描画
 *
 * 風船を5個集めると上昇し、高さ10に達すると下降して地面に戻る。
 * memsys::ObjectPool<Player> から確保する（BalloonGame）。
 *
 * Debug ビルド（MARIONETTE_VM）では、上昇・下降・移動などのロジックは C# の
 * GameContent/Player.cs を VM で実行する（docs/vm-step2.md）。C++ 側は描画と、
 * C# の結果（位置・向き・状態）を写し取って持つだけ。.mvm に Player が無い時は
 * 下の C++ のロジックで動く。Release ビルドは今までどおり C++ のロジックで動く。 */
#ifndef __PLAYER_H__
#define __PLAYER_H__

#include "Actor/actor.h"

class Player : public Actor {
public:
    // 上昇の状態（以前の simdata.player_state の値）
    enum LiftState { OnGround = 0, Rising = 1, Falling = 2 };

    Player() = default;
    ~Player() override;
    Player( const Player & ) = delete;            // C# のオブジェクトを二重に解放しないよう、コピーさせない
    Player &operator=( const Player & ) = delete;

    // 原点に置き、地面にいる状態にする。dia は立方体の一辺（当たり判定の直径にも使う）
    void Init( float dia );

    // 上昇・下降を1フレーム進め、状態を切り替える。今回動いた高さを返す（カメラを合わせるため）
    float UpdateLift();

    // 今回くっついた風船の数を足す
    void AddBalloons( int count );

    // 向きを rot 度回し、向いている方向へ move だけ進む
    void Move( float move, float rot );

    // 位置を直接置く（主観視点でカメラの位置に合わせる時）。Debug では C# 側の位置も合わせる
    void SetPosition( float x, float y, float z );

    // ロジックを C# （VM）で動かしているか
    bool IsScripted() const { return script_ != nullptr; }

    float Dia() const { return dia_; }
    int State() const { return liftState_; }
    int BalloonCount() const { return balloonCount_; }

protected:
    // 原点に赤い立方体を描く
    void DrawShape() const override;

private:
    float dia_ = 1.0f;
    int liftState_ = OnGround;
    int balloonCount_ = 0; // くっついている風船の数（下降を始めると 0 に戻る）

    // Debug（MARIONETTE_VM）: C# の GameContent.Player のオブジェクト。Release では常に nullptr
    void *script_ = nullptr;
    void pullFromScript(); // C# のオブジェクトから位置・向き・状態を写し取る
};

#endif
