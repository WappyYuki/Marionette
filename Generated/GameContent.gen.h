// 自動生成: ILConverter が GameContent.dll から生成。手で編集しないこと
#pragma once

#include <cstdint>

struct GameContent_Player;

// GameContent.Player
struct GameContent_Player
{
    float x = {};
    float y = {};
    float z = {};
    float yaw = {};
    float dia = {};
    int32_t liftState = {};
    int32_t balloonCount = {};

    float get_X();
    float get_Y();
    float get_Z();
    float get_Yaw();
    float get_Dia();
    int32_t get_State();
    int32_t get_BalloonCount();
    void Init(float a_dia);
    void SetPosition(float a_x, float a_y, float a_z);
    float UpdateLift();
    void AddBalloons(int32_t a_count);
    void Move(float a_move, float a_rot);
    void _ctor();
};
