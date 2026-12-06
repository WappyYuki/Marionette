using System;

namespace GameContent
{
    // プレイヤーのロジック（Marionette の C++ 版 Player と同じ挙動）。
    // 風船を5個集めると上昇し、高さ10に達すると下降して地面に戻る。
    // IL を C++ に変換する実験の対象なので、数値型・フィールド・分岐・MathF の呼び出しだけで書く。
    public class Player
    {
        // 上昇の状態
        public const int OnGround = 0;
        public const int Rising = 1;
        public const int Falling = 2;

        private float x, y, z;
        private float yaw;
        private float dia;
        private int liftState;
        private int balloonCount; // くっついている風船の数（下降を始めると 0 に戻る）

        public float X => x;
        public float Y => y;
        public float Z => z;
        public float Yaw => yaw;
        public float Dia => dia;
        public int State => liftState;
        public int BalloonCount => balloonCount;

        // 原点に置き、地面にいる状態にする。dia は立方体の一辺（当たり判定の直径にも使う）
        public void Init(float dia)
        {
            x = y = z = 0.0f;
            yaw = 0.0f;
            this.dia = dia;
            liftState = OnGround;
            balloonCount = 0;
        }

        public void SetPosition(float x, float y, float z)
        {
            this.x = x;
            this.y = y;
            this.z = z;
        }

        // 上昇・下降を1フレーム進め、状態を切り替える。今回動いた高さを返す（カメラを合わせるため）
        public float UpdateLift()
        {
            float lift = 0.0f;
            switch (liftState)
            {
                case OnGround:
                    y = 0.0f;
                    break;
                case Rising:
                    y += 0.05f;
                    lift = 0.05f;
                    break;
                case Falling:
                    y -= 0.05f;
                    balloonCount = 0;
                    lift = -0.05f;
                    break;
            }

            if (balloonCount == 5 && y < 10)
            {
                liftState = Rising; // 上昇時の状態遷移
            }

            if (y >= 10)
            {
                liftState = Falling; // 下降時の状態遷移
            }
            else if (y < 0)
            {
                liftState = OnGround;
            }
            return lift;
        }

        // 今回くっついた風船の数を足す
        public void AddBalloons(int count)
        {
            balloonCount += count;
        }

        // 向きを rot 度回し、向いている方向へ move だけ進む
        public void Move(float move, float rot)
        {
            yaw += rot;

            float dx = -move * MathF.Sin(yaw / 180.0f * 3.14f); // X軸方向の移動量
            float dz = -move * MathF.Cos(yaw / 180.0f * 3.14f); // Z軸方向の移動量
            x += dx;
            z += dz;
        }
    }
}
