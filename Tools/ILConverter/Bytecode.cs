using System;
using System.Collections.Generic;

namespace ILConverter
{
    // VM（Marionette の Source/Private/ScriptVM）が読むバイトコードの定義。
    //
    // ★ 番号と並びは Source/Private/ScriptVM/bytecode.h と必ず一致させること。
    //    片方だけ変えると、VM が別の命令として実行してしまう。
    //
    // 命令は 16 ビット単位の可変長。先頭の 1 単位が命令番号、続く単位がオペランド。
    //
    //   形式      単位数  並び                         例
    //   None        1     [op]                         RET_VOID
    //   R           2     [op][r]                      RET r3
    //   RR          3     [op][rd][rs]                 MOV r3, r1 / NEG_I4 r3, r3
    //   RRR         4     [op][rd][ra][rb]             ADD_I4 r3, r3, r4   … rd = ra + rb
    //   RRK         4     [op][ra][rb][k]              LDFLD_R4 r3, r0, +8 … k は 16 ビットの定数
    //   RI32        4     [op][rd][下位16][上位16]     LDC_I4 r3, 100 / LDC_R4 r3, 0.5（ビット列）
    //   Target      2     [op][分岐先]                 BR @0006（メソッド先頭からの単位の位置）
    //   RTarget     3     [op][r][分岐先]              BRTRUE r3, @0010
    //   Switch    3+n     [op][r][n][分岐先0]…[分岐先n-1] SWITCH r3, 3, @..., @..., @...
    //
    // r の番号はメソッドごとのレジスタ（Slot = 8 バイト）の番号。
    // 引数 → ローカル変数 → 評価スタック用、の順に振る（BytecodeCompiler 参照）。
    internal enum VmOp : ushort
    {
        //-------- 第一歩（docs/vm-step1.md）
        Nop = 0,          // None   何もしない（今は出さない。0 埋めの領域と見分けるため 0 番にしておく）
        Mov = 1,          // RR     rd = rs（8 バイトそのままコピー。型は問わない）
        LdcI4 = 2,        // RI32   rd.i4 = 即値
        LdcR4 = 3,        // RI32   rd.r4 = 即値（float のビット列）
        Br = 4,           // Target 無条件に分岐する
        Ret = 5,          // R      rs を戻り値にして戻る
        RetVoid = 6,      // None   戻り値なしで戻る

        AddI4 = 7,        // RRR    rd.i4 = ra.i4 + rb.i4（2 の補数で折り返す）
        SubI4 = 8,        // RRR
        MulI4 = 9,        // RRR
        DivI4 = 10,       // RRR    0 除算と INT_MIN / -1 は実行時エラー
        RemI4 = 11,       // RRR    同上
        NegI4 = 12,       // RR     rd.i4 = -rs.i4

        AddR4 = 13,       // RRR    rd.r4 = ra.r4 + rb.r4（float のまま計算する）
        SubR4 = 14,       // RRR
        MulR4 = 15,       // RRR
        DivR4 = 16,       // RRR    0 で割ると ±Infinity / NaN（C# と同じ）
        RemR4 = 17,       // RRR    fmodf と同じ
        NegR4 = 18,       // RR

        ConvI4FromR4 = 19, // RR    rd.i4 = (int)rs.r4（0 の方向へ切り捨て。範囲外は .NET 9 以降と同じく飽和）
        ConvR4FromI4 = 20, // RR    rd.r4 = (float)rs.i4

        //-------- 第二歩: Player を動かすために足したもの（docs/vm-step2.md）
        LdfldI4 = 21,     // RRK    ra.i4 = rb（オブジェクト）の +k バイト目の int
        LdfldR4 = 22,     // RRK    ra.r4 = rb の +k バイト目の float
        StfldI4 = 23,     // RRK    rb の +k バイト目の int = ra.i4
        StfldR4 = 24,     // RRK    rb の +k バイト目の float = ra.r4

        CeqI4 = 25,       // RRR    rd.i4 = (ra == rb) ? 1 : 0
        CltI4 = 26,       // RRR    rd.i4 = (ra < rb) ? 1 : 0（符号付き）
        CgtI4 = 27,       // RRR    rd.i4 = (ra > rb) ? 1 : 0（符号付き）
        CltUnI4 = 28,     // RRR    符号なしで <
        CgtUnI4 = 29,     // RRR    符号なしで >
        CeqR4 = 30,       // RRR    NaN を含むと 0
        CltR4 = 31,       // RRR    NaN を含むと 0
        CgtR4 = 32,       // RRR    NaN を含むと 0
        CltUnR4 = 33,     // RRR    < または NaN を含むと 1（IL の clt.un）
        CgtUnR4 = 34,     // RRR    > または NaN を含むと 1（IL の cgt.un）

        BrTrue = 35,      // RTarget  r.i4 が 0 でなければ分岐する
        BrFalse = 36,     // RTarget  r.i4 が 0 なら分岐する
        Switch = 37,      // Switch   r.i4 が 0..n-1 なら分岐先[r]へ。それ以外は次の命令へ
        MathF = 38,       // RRK      ra.r4 = MathF の関数 k (rb.r4)。k は VmMathF の番号
    }

    internal enum VmFormat { None, R, RR, RRR, RRK, RI32, Target, RTarget, Switch }

    // 値の種類。メソッドの戻り値・フィールドの種類として .mvm に書く（bytecode.h の ValueKind と一致させる）
    internal enum VmValueKind : byte { Void = 0, I4 = 1, I8 = 2, R4 = 3, R8 = 4, Ref = 5 }

    // レジスタの役割（bytecode.h の RegRole と一致させる。docs/vm-debugger-plan.md 2.4）
    internal enum VmRegRole : byte
    {
        Arg = 0,      // 引数（this を含む）
        Local = 1,    // C# で名前のあるローカル変数
        Hidden = 2,   // コンパイラが足したローカル変数（名前なし）
        Stack = 3,    // 評価スタック用
    }

    // MATHF 命令で呼べる関数（bytecode.h の MathFunc と一致させる）。どれも float を1つ取り float を返す
    internal enum VmMathF : ushort { Sin = 0, Cos = 1, Tan = 2, Sqrt = 3, Abs = 4, Floor = 5, Ceiling = 6 }

    internal static class VmOpInfo
    {
        public static VmFormat Format(VmOp op) => op switch
        {
            VmOp.Nop or VmOp.RetVoid => VmFormat.None,
            VmOp.Ret => VmFormat.R,
            VmOp.Br => VmFormat.Target,
            VmOp.BrTrue or VmOp.BrFalse => VmFormat.RTarget,
            VmOp.Switch => VmFormat.Switch,
            VmOp.LdcI4 or VmOp.LdcR4 => VmFormat.RI32,
            VmOp.Mov or VmOp.NegI4 or VmOp.NegR4 or VmOp.ConvI4FromR4 or VmOp.ConvR4FromI4 => VmFormat.RR,
            VmOp.LdfldI4 or VmOp.LdfldR4 or VmOp.StfldI4 or VmOp.StfldR4 or VmOp.MathF => VmFormat.RRK,
            _ => VmFormat.RRR,
        };

        // 命令全体の長さ（16 ビット単位）。Switch は分岐先の数で変わるので、命令列から読む
        public static int Units(IReadOnlyList<ushort> code, int pc)
        {
            var format = Format((VmOp)code[pc]);
            return format == VmFormat.Switch ? 3 + code[pc + 2] : FixedUnits(format);
        }

        public static int FixedUnits(VmFormat format) => format switch
        {
            VmFormat.None => 1,
            VmFormat.R => 2,
            VmFormat.RR => 3,
            VmFormat.RRR => 4,
            VmFormat.RRK => 4,
            VmFormat.RI32 => 4,
            VmFormat.Target => 2,
            VmFormat.RTarget => 3,
            _ => throw new ArgumentOutOfRangeException(nameof(format)),
        };

        // 一覧表示用の名前（bytecode.h の kOpInfo の名前と同じ）。VmOp の名前を大文字・_ 区切りにしたもの
        public static string Name(VmOp op) => op switch
        {
            VmOp.Nop => "NOP",
            VmOp.Mov => "MOV",
            VmOp.LdcI4 => "LDC_I4",
            VmOp.LdcR4 => "LDC_R4",
            VmOp.Br => "BR",
            VmOp.Ret => "RET",
            VmOp.RetVoid => "RET_VOID",
            VmOp.AddI4 => "ADD_I4",
            VmOp.SubI4 => "SUB_I4",
            VmOp.MulI4 => "MUL_I4",
            VmOp.DivI4 => "DIV_I4",
            VmOp.RemI4 => "REM_I4",
            VmOp.NegI4 => "NEG_I4",
            VmOp.AddR4 => "ADD_R4",
            VmOp.SubR4 => "SUB_R4",
            VmOp.MulR4 => "MUL_R4",
            VmOp.DivR4 => "DIV_R4",
            VmOp.RemR4 => "REM_R4",
            VmOp.NegR4 => "NEG_R4",
            VmOp.ConvI4FromR4 => "CONV_I4_FROM_R4",
            VmOp.ConvR4FromI4 => "CONV_R4_FROM_I4",
            VmOp.LdfldI4 => "LDFLD_I4",
            VmOp.LdfldR4 => "LDFLD_R4",
            VmOp.StfldI4 => "STFLD_I4",
            VmOp.StfldR4 => "STFLD_R4",
            VmOp.CeqI4 => "CEQ_I4",
            VmOp.CltI4 => "CLT_I4",
            VmOp.CgtI4 => "CGT_I4",
            VmOp.CltUnI4 => "CLT_UN_I4",
            VmOp.CgtUnI4 => "CGT_UN_I4",
            VmOp.CeqR4 => "CEQ_R4",
            VmOp.CltR4 => "CLT_R4",
            VmOp.CgtR4 => "CGT_R4",
            VmOp.CltUnR4 => "CLT_UN_R4",
            VmOp.CgtUnR4 => "CGT_UN_R4",
            VmOp.BrTrue => "BRTRUE",
            VmOp.BrFalse => "BRFALSE",
            VmOp.Switch => "SWITCH",
            VmOp.MathF => "MATHF",
            _ => op.ToString(),
        };
    }
}
