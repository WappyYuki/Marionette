// 自動生成: ILConverter が GameContent.dll から生成。手で編集しないこと
#include "GameContent.gen.h"

#include <cmath>
#include <limits>

// GameContent.Player::get_X
float GameContent_Player::get_X()
{
    float st0_f4 = {};
    void* st0_o = {};
    st0_o = static_cast<void*>(this);
    st0_f4 = static_cast<float>(static_cast<GameContent_Player*>(st0_o)->x);
    return static_cast<float>(st0_f4);
}

// GameContent.Player::get_Y
float GameContent_Player::get_Y()
{
    float st0_f4 = {};
    void* st0_o = {};
    st0_o = static_cast<void*>(this);
    st0_f4 = static_cast<float>(static_cast<GameContent_Player*>(st0_o)->y);
    return static_cast<float>(st0_f4);
}

// GameContent.Player::get_Z
float GameContent_Player::get_Z()
{
    float st0_f4 = {};
    void* st0_o = {};
    st0_o = static_cast<void*>(this);
    st0_f4 = static_cast<float>(static_cast<GameContent_Player*>(st0_o)->z);
    return static_cast<float>(st0_f4);
}

// GameContent.Player::get_Yaw
float GameContent_Player::get_Yaw()
{
    float st0_f4 = {};
    void* st0_o = {};
    st0_o = static_cast<void*>(this);
    st0_f4 = static_cast<float>(static_cast<GameContent_Player*>(st0_o)->yaw);
    return static_cast<float>(st0_f4);
}

// GameContent.Player::get_Dia
float GameContent_Player::get_Dia()
{
    float st0_f4 = {};
    void* st0_o = {};
    st0_o = static_cast<void*>(this);
    st0_f4 = static_cast<float>(static_cast<GameContent_Player*>(st0_o)->dia);
    return static_cast<float>(st0_f4);
}

// GameContent.Player::get_State
int32_t GameContent_Player::get_State()
{
    int32_t st0_i4 = {};
    void* st0_o = {};
    st0_o = static_cast<void*>(this);
    st0_i4 = static_cast<int32_t>(static_cast<GameContent_Player*>(st0_o)->liftState);
    return static_cast<int32_t>(st0_i4);
}

// GameContent.Player::get_BalloonCount
int32_t GameContent_Player::get_BalloonCount()
{
    int32_t st0_i4 = {};
    void* st0_o = {};
    st0_o = static_cast<void*>(this);
    st0_i4 = static_cast<int32_t>(static_cast<GameContent_Player*>(st0_o)->balloonCount);
    return static_cast<int32_t>(st0_i4);
}

// GameContent.Player::Init
void GameContent_Player::Init(float a_dia)
{
    float l0 = {};
    void* st0_o = {};
    float st1_f4 = {};
    int32_t st1_i4 = {};
    void* st1_o = {};
    float st2_f4 = {};
    void* st2_o = {};
    float st3_f4 = {};
    float st4_f4 = {};
    st0_o = static_cast<void*>(this);
    st1_o = static_cast<void*>(this);
    st2_o = static_cast<void*>(this);
    st3_f4 = 0.0f;
    st4_f4 = st3_f4;
    l0 = static_cast<float>(st4_f4);
    static_cast<GameContent_Player*>(st2_o)->z = static_cast<float>(st3_f4);
    st2_f4 = static_cast<float>(l0);
    st3_f4 = st2_f4;
    l0 = static_cast<float>(st3_f4);
    static_cast<GameContent_Player*>(st1_o)->y = static_cast<float>(st2_f4);
    st1_f4 = static_cast<float>(l0);
    static_cast<GameContent_Player*>(st0_o)->x = static_cast<float>(st1_f4);
    st0_o = static_cast<void*>(this);
    st1_f4 = 0.0f;
    static_cast<GameContent_Player*>(st0_o)->yaw = static_cast<float>(st1_f4);
    st0_o = static_cast<void*>(this);
    st1_f4 = static_cast<float>(a_dia);
    static_cast<GameContent_Player*>(st0_o)->dia = static_cast<float>(st1_f4);
    st0_o = static_cast<void*>(this);
    st1_i4 = 0;
    static_cast<GameContent_Player*>(st0_o)->liftState = static_cast<int32_t>(st1_i4);
    st0_o = static_cast<void*>(this);
    st1_i4 = 0;
    static_cast<GameContent_Player*>(st0_o)->balloonCount = static_cast<int32_t>(st1_i4);
    return;
}

// GameContent.Player::SetPosition
void GameContent_Player::SetPosition(float a_x, float a_y, float a_z)
{
    void* st0_o = {};
    float st1_f4 = {};
    st0_o = static_cast<void*>(this);
    st1_f4 = static_cast<float>(a_x);
    static_cast<GameContent_Player*>(st0_o)->x = static_cast<float>(st1_f4);
    st0_o = static_cast<void*>(this);
    st1_f4 = static_cast<float>(a_y);
    static_cast<GameContent_Player*>(st0_o)->y = static_cast<float>(st1_f4);
    st0_o = static_cast<void*>(this);
    st1_f4 = static_cast<float>(a_z);
    static_cast<GameContent_Player*>(st0_o)->z = static_cast<float>(st1_f4);
    return;
}

// GameContent.Player::UpdateLift
float GameContent_Player::UpdateLift()
{
    float l0 = {};
    int32_t l1 = {};
    float st0_f4 = {};
    int32_t st0_i4 = {};
    void* st0_o = {};
    float st1_f4 = {};
    int32_t st1_i4 = {};
    void* st1_o = {};
    float st2_f4 = {};
    st0_f4 = 0.0f;
    l0 = static_cast<float>(st0_f4);
    st0_o = static_cast<void*>(this);
    st0_i4 = static_cast<int32_t>(static_cast<GameContent_Player*>(st0_o)->liftState);
    l1 = static_cast<int32_t>(st0_i4);
    st0_i4 = static_cast<int32_t>(l1);
    switch (st0_i4) { case 0: goto IL_0021; case 1: goto IL_002E; case 2: goto IL_0048; default: break; }
    goto IL_0067;
IL_0021:;
    st0_o = static_cast<void*>(this);
    st1_f4 = 0.0f;
    static_cast<GameContent_Player*>(st0_o)->y = static_cast<float>(st1_f4);
    goto IL_0067;
IL_002E:;
    st0_o = static_cast<void*>(this);
    st1_o = static_cast<void*>(this);
    st1_f4 = static_cast<float>(static_cast<GameContent_Player*>(st1_o)->y);
    st2_f4 = 0.05f;
    st1_f4 = st1_f4 + st2_f4;
    static_cast<GameContent_Player*>(st0_o)->y = static_cast<float>(st1_f4);
    st0_f4 = 0.05f;
    l0 = static_cast<float>(st0_f4);
    goto IL_0067;
IL_0048:;
    st0_o = static_cast<void*>(this);
    st1_o = static_cast<void*>(this);
    st1_f4 = static_cast<float>(static_cast<GameContent_Player*>(st1_o)->y);
    st2_f4 = 0.05f;
    st1_f4 = st1_f4 - st2_f4;
    static_cast<GameContent_Player*>(st0_o)->y = static_cast<float>(st1_f4);
    st0_o = static_cast<void*>(this);
    st1_i4 = 0;
    static_cast<GameContent_Player*>(st0_o)->balloonCount = static_cast<int32_t>(st1_i4);
    st0_f4 = -0.05f;
    l0 = static_cast<float>(st0_f4);
IL_0067:;
    st0_o = static_cast<void*>(this);
    st0_i4 = static_cast<int32_t>(static_cast<GameContent_Player*>(st0_o)->balloonCount);
    st1_i4 = 5;
    if (st0_i4 != st1_i4) goto IL_0084;
    st0_o = static_cast<void*>(this);
    st0_f4 = static_cast<float>(static_cast<GameContent_Player*>(st0_o)->y);
    st1_f4 = 10.0f;
    if (!(st0_f4 < st1_f4)) goto IL_0084;
    st0_o = static_cast<void*>(this);
    st1_i4 = 1;
    static_cast<GameContent_Player*>(st0_o)->liftState = static_cast<int32_t>(st1_i4);
IL_0084:;
    st0_o = static_cast<void*>(this);
    st0_f4 = static_cast<float>(static_cast<GameContent_Player*>(st0_o)->y);
    st1_f4 = 10.0f;
    if (!(st0_f4 >= st1_f4)) goto IL_009A;
    st0_o = static_cast<void*>(this);
    st1_i4 = 2;
    static_cast<GameContent_Player*>(st0_o)->liftState = static_cast<int32_t>(st1_i4);
    goto IL_00AE;
IL_009A:;
    st0_o = static_cast<void*>(this);
    st0_f4 = static_cast<float>(static_cast<GameContent_Player*>(st0_o)->y);
    st1_f4 = 0.0f;
    if (!(st0_f4 < st1_f4)) goto IL_00AE;
    st0_o = static_cast<void*>(this);
    st1_i4 = 0;
    static_cast<GameContent_Player*>(st0_o)->liftState = static_cast<int32_t>(st1_i4);
IL_00AE:;
    st0_f4 = static_cast<float>(l0);
    return static_cast<float>(st0_f4);
}

// GameContent.Player::AddBalloons
void GameContent_Player::AddBalloons(int32_t a_count)
{
    void* st0_o = {};
    int32_t st1_i4 = {};
    void* st1_o = {};
    int32_t st2_i4 = {};
    st0_o = static_cast<void*>(this);
    st1_o = static_cast<void*>(this);
    st1_i4 = static_cast<int32_t>(static_cast<GameContent_Player*>(st1_o)->balloonCount);
    st2_i4 = static_cast<int32_t>(a_count);
    st1_i4 = static_cast<int32_t>(static_cast<uint32_t>(st1_i4) + static_cast<uint32_t>(st2_i4));
    static_cast<GameContent_Player*>(st0_o)->balloonCount = static_cast<int32_t>(st1_i4);
    return;
}

// GameContent.Player::Move
void GameContent_Player::Move(float a_move, float a_rot)
{
    float l0 = {};
    float l1 = {};
    float st0_f4 = {};
    void* st0_o = {};
    float st1_f4 = {};
    void* st1_o = {};
    float st2_f4 = {};
    st0_o = static_cast<void*>(this);
    st1_o = static_cast<void*>(this);
    st1_f4 = static_cast<float>(static_cast<GameContent_Player*>(st1_o)->yaw);
    st2_f4 = static_cast<float>(a_rot);
    st1_f4 = st1_f4 + st2_f4;
    static_cast<GameContent_Player*>(st0_o)->yaw = static_cast<float>(st1_f4);
    st0_f4 = static_cast<float>(a_move);
    st0_f4 = -st0_f4;
    st1_o = static_cast<void*>(this);
    st1_f4 = static_cast<float>(static_cast<GameContent_Player*>(st1_o)->yaw);
    st2_f4 = 180.0f;
    st1_f4 = st1_f4 / st2_f4;
    st2_f4 = 3.14f;
    st1_f4 = st1_f4 * st2_f4;
    st1_f4 = static_cast<float>(sinf(static_cast<float>(st1_f4)));
    st0_f4 = st0_f4 * st1_f4;
    l0 = static_cast<float>(st0_f4);
    st0_f4 = static_cast<float>(a_move);
    st0_f4 = -st0_f4;
    st1_o = static_cast<void*>(this);
    st1_f4 = static_cast<float>(static_cast<GameContent_Player*>(st1_o)->yaw);
    st2_f4 = 180.0f;
    st1_f4 = st1_f4 / st2_f4;
    st2_f4 = 3.14f;
    st1_f4 = st1_f4 * st2_f4;
    st1_f4 = static_cast<float>(cosf(static_cast<float>(st1_f4)));
    st0_f4 = st0_f4 * st1_f4;
    l1 = static_cast<float>(st0_f4);
    st0_o = static_cast<void*>(this);
    st1_o = static_cast<void*>(this);
    st1_f4 = static_cast<float>(static_cast<GameContent_Player*>(st1_o)->x);
    st2_f4 = static_cast<float>(l0);
    st1_f4 = st1_f4 + st2_f4;
    static_cast<GameContent_Player*>(st0_o)->x = static_cast<float>(st1_f4);
    st0_o = static_cast<void*>(this);
    st1_o = static_cast<void*>(this);
    st1_f4 = static_cast<float>(static_cast<GameContent_Player*>(st1_o)->z);
    st2_f4 = static_cast<float>(l1);
    st1_f4 = st1_f4 + st2_f4;
    static_cast<GameContent_Player*>(st0_o)->z = static_cast<float>(st1_f4);
    return;
}

// GameContent.Player::.ctor
void GameContent_Player::_ctor()
{
    void* st0_o = {};
    st0_o = static_cast<void*>(this);
    return;
}
