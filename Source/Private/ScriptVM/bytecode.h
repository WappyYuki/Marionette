/******************************************************************************
 * bytecode.h: VM のバイトコード（GameContent.mvm）の形式と命令番号
 *
 * .mvm は ILConverter が GameContent.dll から作る（ILConverter <dll> <出力先> --mvm <型名>...）。
 *
 * ★ ここの番号・並びは、C# 側の次の定義と必ず一致させること。
 *    命令番号・形式   … Tools/ILConverter/Bytecode.cs の VmOp / VmFormat / VmMathF
 *    値の種類         … Tools/ILConverter/Bytecode.cs の VmValueKind
 *    ファイルの並び   … Tools/ILConverter/BytecodeWriter.cs の冒頭の図
 *
 * 命令は 16 ビット単位の可変長。先頭の 1 単位が命令番号、続く単位がオペランド。
 *
 *   形式      単位数  並び                         例
 *   None        1     [op]                         RET_VOID
 *   R           2     [op][r]                      RET r3
 *   RR          3     [op][rd][rs]                 MOV r3, r1
 *   RRR         4     [op][rd][ra][rb]             ADD_I4 r3, r3, r4   … rd = ra + rb
 *   RRK         4     [op][ra][rb][k]              LDFLD_R4 r3, r0, +8 … k は 16 ビットの定数
 *   RI32        4     [op][rd][下位16][上位16]     LDC_I4 r3, 100
 *   Target      2     [op][分岐先]                 BR @0006（メソッド先頭からの単位の位置）
 *   RTarget     3     [op][r][分岐先]              BRTRUE r3, @0010
 *   Switch    3+n     [op][r][n][分岐先0]…        SWITCH r3, @..., @..., @...
 *
 * r はメソッドごとのレジスタ（Slot = 8 バイト）の番号。並びは「引数 → ローカル変数 → 評価スタック用」。 */
#ifndef __SCRIPTVM_BYTECODE_H__
#define __SCRIPTVM_BYTECODE_H__

#include <cstddef>
#include <cstdint>

namespace scriptvm::bytecode {

    //-------- 命令番号（Bytecode.cs の VmOp と同じ番号）
    enum class Op : std::uint16_t {
        //---- 第一歩（docs/vm-step1.md）
        NOP             = 0,  // None   何もしない（今は出さない）
        MOV             = 1,  // RR     rd = rs（8 バイトそのままコピー）
        LDC_I4          = 2,  // RI32   rd.i4 = 即値
        LDC_R4          = 3,  // RI32   rd.r4 = 即値（float のビット列）
        BR              = 4,  // Target 無条件に分岐する
        RET             = 5,  // R      rs を戻り値にして戻る
        RET_VOID        = 6,  // None   戻り値なしで戻る

        ADD_I4          = 7,  // RRR    2 の補数で折り返す
        SUB_I4          = 8,  // RRR
        MUL_I4          = 9,  // RRR
        DIV_I4          = 10, // RRR    0 除算と INT_MIN / -1 は実行時エラー
        REM_I4          = 11, // RRR    同上
        NEG_I4          = 12, // RR

        ADD_R4          = 13, // RRR    float のまま計算する
        SUB_R4          = 14, // RRR
        MUL_R4          = 15, // RRR
        DIV_R4          = 16, // RRR    0 で割ると ±Infinity / NaN（C# と同じ）
        REM_R4          = 17, // RRR    fmodf と同じ
        NEG_R4          = 18, // RR

        CONV_I4_FROM_R4 = 19, // RR     (int)float。0 の方向へ切り捨て、範囲外は飽和（.NET 9 以降と同じ）
        CONV_R4_FROM_I4 = 20, // RR     (float)int

        //---- 第二歩: Player を動かすために足したもの（docs/vm-step2.md）
        LDFLD_I4        = 21, // RRK    ra.i4 = rb（オブジェクト）の +k バイト目
        LDFLD_R4        = 22, // RRK    ra.r4 = rb の +k バイト目
        STFLD_I4        = 23, // RRK    rb の +k バイト目 = ra.i4
        STFLD_R4        = 24, // RRK    rb の +k バイト目 = ra.r4

        CEQ_I4          = 25, // RRR    rd.i4 = ( ra == rb ) ? 1 : 0
        CLT_I4          = 26, // RRR    符号付きで <
        CGT_I4          = 27, // RRR    符号付きで >
        CLT_UN_I4       = 28, // RRR    符号なしで <
        CGT_UN_I4       = 29, // RRR    符号なしで >
        CEQ_R4          = 30, // RRR    NaN を含むと 0
        CLT_R4          = 31, // RRR    NaN を含むと 0
        CGT_R4          = 32, // RRR    NaN を含むと 0
        CLT_UN_R4       = 33, // RRR    < または NaN を含むと 1（IL の clt.un）
        CGT_UN_R4       = 34, // RRR    > または NaN を含むと 1（IL の cgt.un）

        BRTRUE          = 35, // RTarget  r.i4 が 0 でなければ分岐する
        BRFALSE         = 36, // RTarget  r.i4 が 0 なら分岐する
        SWITCH          = 37, // Switch   r.i4 が 0..n-1 なら分岐先[r] へ。それ以外は次の命令へ
        MATHF           = 38, // RRK      ra.r4 = MathF の関数 k ( rb.r4 )。k は MathFunc

        Count
    };

    //-------- 命令の形（オペランドの並び）
    enum class Format : std::uint8_t { None, R, RR, RRR, RRK, RI32, Target, RTarget, Switch };

    struct OpInfo {
        const char *name;
        Format format;
    };

    // Op の番号順に並べる（ローダーの検査と、エラー時の表示に使う）
    inline constexpr OpInfo kOpInfo[] = {
        { "NOP",             Format::None    },
        { "MOV",             Format::RR      },
        { "LDC_I4",          Format::RI32    },
        { "LDC_R4",          Format::RI32    },
        { "BR",              Format::Target  },
        { "RET",             Format::R       },
        { "RET_VOID",        Format::None    },
        { "ADD_I4",          Format::RRR     },
        { "SUB_I4",          Format::RRR     },
        { "MUL_I4",          Format::RRR     },
        { "DIV_I4",          Format::RRR     },
        { "REM_I4",          Format::RRR     },
        { "NEG_I4",          Format::RR      },
        { "ADD_R4",          Format::RRR     },
        { "SUB_R4",          Format::RRR     },
        { "MUL_R4",          Format::RRR     },
        { "DIV_R4",          Format::RRR     },
        { "REM_R4",          Format::RRR     },
        { "NEG_R4",          Format::RR      },
        { "CONV_I4_FROM_R4", Format::RR      },
        { "CONV_R4_FROM_I4", Format::RR      },
        { "LDFLD_I4",        Format::RRK     },
        { "LDFLD_R4",        Format::RRK     },
        { "STFLD_I4",        Format::RRK     },
        { "STFLD_R4",        Format::RRK     },
        { "CEQ_I4",          Format::RRR     },
        { "CLT_I4",          Format::RRR     },
        { "CGT_I4",          Format::RRR     },
        { "CLT_UN_I4",       Format::RRR     },
        { "CGT_UN_I4",       Format::RRR     },
        { "CEQ_R4",          Format::RRR     },
        { "CLT_R4",          Format::RRR     },
        { "CGT_R4",          Format::RRR     },
        { "CLT_UN_R4",       Format::RRR     },
        { "CGT_UN_R4",       Format::RRR     },
        { "BRTRUE",          Format::RTarget },
        { "BRFALSE",         Format::RTarget },
        { "SWITCH",          Format::Switch  },
        { "MATHF",           Format::RRK     },
    };
    static_assert( sizeof( kOpInfo ) / sizeof( kOpInfo[0] ) == static_cast<std::size_t>( Op::Count ),
                   "kOpInfo の数が Op と合わない" );

    // 命令全体の長さ（16 ビット単位）。ins は命令の先頭。SWITCH は分岐先の数（ins[2]）で長さが変わる
    inline std::uint32_t InstructionUnits( const std::uint16_t *ins )
    {
        switch( kOpInfo[ins[0]].format ){
          case Format::None:    return 1;
          case Format::R:       return 2;
          case Format::RR:      return 3;
          case Format::RRR:     return 4;
          case Format::RRK:     return 4;
          case Format::RI32:    return 4;
          case Format::Target:  return 2;
          case Format::RTarget: return 3;
          case Format::Switch:  return 3u + ins[2];
        }
        return 1;
    }

    //-------- MATHF 命令の関数（Bytecode.cs の VmMathF と同じ番号）
    enum class MathFunc : std::uint16_t { Sin = 0, Cos = 1, Tan = 2, Sqrt = 3, Abs = 4, Floor = 5, Ceiling = 6, Count };

    //-------- 値の種類（Bytecode.cs の VmValueKind と同じ番号）。メソッドの戻り値とフィールドの種類に使う
    enum class ValueKind : std::uint8_t { Void = 0, I4 = 1, I8 = 2, R4 = 3, R8 = 4, Ref = 5 };

    //-------- ファイルの並び（BytecodeWriter.cs の図と同じ。数値はリトルエンディアン）
    //
    //   ヘッダ（FileHeader、64 バイト）
    //   文字列表     … UTF-8 の 0 終端文字列の並び。位置（バイト）で指す
    //   メソッド表   … MethodRecord × methodCount
    //   型表         … TypeRecord × typeCount
    //   フィールド表 … FieldRecord × fieldCount
    //   行番号表     … LineRecord × lineCount（メソッドごとに命令位置の順。docs/vm-trace.md）
    //   レジスタ表   … RegRecord × regCount（メソッドごとにレジスタの数だけ。トレースの表示用）
    //   コード       … uint16_t × codeUnits（全メソッドの命令列）
    constexpr char kMagic[4] = { 'M', 'V', 'M', 'B' };
    constexpr std::uint16_t kVersion = 4;

    struct FileHeader {
        char magic[4];               // 'MVMB'
        std::uint16_t version;       // kVersion
        std::uint16_t headerSize;    // sizeof( FileHeader )
        std::uint32_t stringsOffset; // 文字列表の位置（ファイル先頭からのバイト数）
        std::uint32_t stringsSize;   // 文字列表の大きさ（バイト）
        std::uint32_t methodsOffset; // メソッド表の位置
        std::uint32_t methodCount;   // メソッドの数
        std::uint32_t typesOffset;   // 型表の位置
        std::uint32_t typeCount;     // 型の数
        std::uint32_t fieldsOffset;  // フィールド表の位置
        std::uint32_t fieldCount;    // フィールドの数
        std::uint32_t linesOffset;   // 行番号表の位置
        std::uint32_t lineCount;     // 行番号表の数
        std::uint32_t regsOffset;    // レジスタ表の位置
        std::uint32_t regCount;      // レジスタ表の数
        std::uint32_t codeOffset;    // コードの位置
        std::uint32_t codeUnits;     // コードの長さ（16 ビット単位）
    };
    static_assert( sizeof( FileHeader ) == 64 );

    struct MethodRecord {
        std::uint32_t name;          // 名前（文字列表の位置）。例 "GameContent.Calculator::AddI"
        std::uint16_t argCount;      // 引数の数（this を含む）
        std::uint16_t regCount;      // レジスタの数（引数 + ローカル変数 + 評価スタック用）
        std::uint8_t returnKind;     // ValueKind
        std::uint8_t reserved0;
        std::uint16_t reserved1;
        std::uint32_t codeStart;     // コードの開始位置（コードの先頭からの 16 ビット単位の位置）
        std::uint32_t codeUnits;     // コードの長さ（16 ビット単位）
        std::uint32_t firstLine;     // 最初の行番号（行番号表の番号）
        std::uint32_t lineCount;     // 行番号の数（0 なら行番号なし）
        std::uint32_t firstReg;      // 最初のレジスタ（レジスタ表の番号。regCount 個続く）
    };
    static_assert( sizeof( MethodRecord ) == 32 );

    struct TypeRecord {
        std::uint32_t name;          // 名前（文字列表の位置）。例 "GameContent.Player"
        std::uint32_t size;          // インスタンスの大きさ（バイト）
        std::uint32_t firstField;    // 最初のフィールド（フィールド表の番号）
        std::uint32_t fieldCount;    // フィールドの数
    };
    static_assert( sizeof( TypeRecord ) == 16 );

    struct FieldRecord {
        std::uint32_t name;          // 名前（文字列表の位置）。例 "x"
        std::uint32_t offset;        // オブジェクトの先頭からの位置（バイト）
        std::uint8_t kind;           // ValueKind（今は I4 か R4）
        std::uint8_t reserved0;
        std::uint16_t reserved1;
    };
    static_assert( sizeof( FieldRecord ) == 12 );

    // 「この命令位置から、C# のこのファイル・この行の処理」。次の行番号の命令位置までは同じ行
    struct LineRecord {
        std::uint32_t pc;            // 命令位置（メソッドの先頭からの 16 ビット単位）
        std::uint32_t file;          // ソースのフルパス（文字列表の位置）。例 "D:/.../GameContent/Player.cs"
        std::uint32_t line;          // 行（1 から。0 は「対応する C# の行なし」）
    };
    static_assert( sizeof( LineRecord ) == 12 );

    // レジスタの役割（Bytecode.cs の VmRegRole と同じ番号。docs/vm-debugger-plan.md 2.4）
    enum class RegRole : std::uint8_t {
        Arg = 0,      // 引数（this を含む）
        Local = 1,    // C# で名前のあるローカル変数
        Hidden = 2,   // コンパイラが足したローカル変数（名前なし。l0 など）
        Stack = 3,    // 評価スタック用（st0_i4 など）
    };

    struct RegRecord {
        std::uint32_t name;          // 名前（文字列表の位置）。例 "this" "lift" "l1" "st0_i4"
        std::uint8_t kind;           // ValueKind
        std::uint8_t role;           // RegRole
        std::uint16_t reserved1;
    };
    static_assert( sizeof( RegRecord ) == 8 );

}

#endif
