using System;

namespace GameContent
{
    // エントリポイント。IL から探しやすいよう、トップレベルステートメントではなく Main を明示する
    public static class Program
    {
        public static void Main()
        {
            Console.WriteLine("Hello, World!");

            // Calculator を .NET で実行した結果（VM の期待値）。
            // Marionette の Debug 版は同じ計算を VM で行い、この値と比べる
            // （Source/Private/ScriptVM/selftest.cpp の表は、この出力を写したもの）。
            // float は表示の丸めで差が隠れないよう、ビット列も 16 進で出す。
            var c = new Calculator();
            Show("AddI(7, 3)", c.AddI(7, 3));
            Show("AddI(2147483647, 1)", c.AddI(2147483647, 1));
            Show("SubI(3, 10)", c.SubI(3, 10));
            Show("MulI(-6, 7)", c.MulI(-6, 7));
            Show("MulI(65536, 65536)", c.MulI(65536, 65536));
            Show("DivI(7, 2)", c.DivI(7, 2));
            Show("DivI(-7, 2)", c.DivI(-7, 2));
            Show("RemI(7, 3)", c.RemI(7, 3));
            Show("RemI(-7, 3)", c.RemI(-7, 3));

            Show("AddF(7.5, 2)", c.AddF(7.5f, 2.0f));
            Show("AddF(0.1, 0.2)", c.AddF(0.1f, 0.2f));
            Show("SubF(0.3, 0.1)", c.SubF(0.3f, 0.1f));
            Show("MulF(-1.5, 4)", c.MulF(-1.5f, 4.0f));
            Show("MulF(1e30, 1e30)", c.MulF(1e30f, 1e30f));
            Show("DivF(1, 3)", c.DivF(1.0f, 3.0f));
            Show("DivF(1, 0)", c.DivF(1.0f, 0.0f));
            Show("RemF(7.5, 2)", c.RemF(7.5f, 2.0f));
            Show("RemF(-7.5, 2)", c.RemF(-7.5f, 2.0f));

            Show("Combine(7, 3)", c.Combine(7, 3));
            Show("Combine(-5, 4)", c.Combine(-5, 4));
            Show("CombineF(7, 3)", c.CombineF(7.0f, 3.0f));
            Show("CombineF(1.5, 0.25)", c.CombineF(1.5f, 0.25f));
            Show("CombineLocal(7, 3)", c.CombineLocal(7, 3));
            Show("CombineLocal(100, -7)", c.CombineLocal(100, -7));
            Show("NegateTwice(21)", c.NegateTwice(21));

            Show("Average(3, 4)", c.Average(3, 4));
            Show("Average(-1, 2)", c.Average(-1, 2));
            Show("Truncate(3.99)", c.Truncate(3.99f));
            Show("Truncate(-3.99)", c.Truncate(-3.99f));
            Show("Truncate(1e10)", c.Truncate(1e10f));
            Show("Scale(3, 0.1)", c.Scale(3, 0.1f));

            RunPlayer();
        }

        // Player を決まった入力で 2000 フレーム動かし、毎フレームの状態をハッシュにまとめて出す（VM の期待値）。
        // selftest.cpp の runPlayerFrames が同じ入力で VM の Player を動かし、この出力と比べる。
        private static void RunPlayer()
        {
            var p = new Player();
            p.Init(1.0f);
            uint hash = 2166136261; // FNV-1a の初期値
            var framesInState = new int[3];
            for (int frame = 0; frame < 2000; ++frame)
            {
                float lift = p.UpdateLift();
                if (frame % 50 == 10) p.AddBalloons(1);     // 5 個たまると上昇を始める
                float move = (frame % 7) * 0.01f;
                float rot = ((frame % 13) - 6) * 0.5f;
                p.Move(move, rot);

                framesInState[p.State]++;
                hash = Mix(hash, BitConverter.SingleToUInt32Bits(lift));
                hash = Mix(hash, BitConverter.SingleToUInt32Bits(p.X));
                hash = Mix(hash, BitConverter.SingleToUInt32Bits(p.Y));
                hash = Mix(hash, BitConverter.SingleToUInt32Bits(p.Z));
                hash = Mix(hash, BitConverter.SingleToUInt32Bits(p.Yaw));
                hash = Mix(hash, (uint)p.State);
                hash = Mix(hash, (uint)p.BalloonCount);
            }
            Console.WriteLine($"Player 2000 フレーム: X={p.X:R} [0x{BitConverter.SingleToUInt32Bits(p.X):X8}] " +
                              $"Y={p.Y:R} [0x{BitConverter.SingleToUInt32Bits(p.Y):X8}] " +
                              $"Z={p.Z:R} [0x{BitConverter.SingleToUInt32Bits(p.Z):X8}] " +
                              $"State={p.State} BalloonCount={p.BalloonCount}");
            Console.WriteLine($"Player 状態ごとのフレーム数: 地面 {framesInState[0]} / 上昇 {framesInState[1]} / 下降 {framesInState[2]}");
            Console.WriteLine($"Player ハッシュ: 0x{hash:X8}");
        }

        // FNV-1a（32 ビット値を 1 つずつ混ぜる）
        private static uint Mix(uint hash, uint value)
        {
            unchecked
            {
                return (hash ^ value) * 16777619u;
            }
        }

        private static void Show(string call, int value)
        {
            Console.WriteLine($"{call} = {value}");
        }

        private static void Show(string call, float value)
        {
            Console.WriteLine($"{call} = {value:R} [0x{BitConverter.SingleToInt32Bits(value):X8}]");
        }
    }
}
