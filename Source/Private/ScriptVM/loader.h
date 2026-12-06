/******************************************************************************
 * loader.h: .mvm ファイルを読み、VM が実行できる形（MethodInfo・TypeInfo の表）にする
 *
 * ファイルの中身はそのままメモリに置き、MethodInfo などはその中を指すだけにする
 * （命令列や名前をコピーしない）。読み込み時に中身を検査し、壊れたファイルで
 * 実行中に範囲外を読まないようにする（計画書 8.3「.mvm の検査」）。 */
#ifndef __SCRIPTVM_LOADER_H__
#define __SCRIPTVM_LOADER_H__

#include <cstdint>

#include "bytecode.h"

namespace memsys { class Arena; }

namespace scriptvm {

    //-------- C# の行番号（命令位置 pc から次の LineInfo の pc の手前までが、file の line 行）
    struct LineInfo {
        std::uint32_t pc;
        const char *file;                 // ソースのフルパス（表示には FileName() でファイル名だけを使う）
        std::uint32_t line;               // 0 は「対応する C# の行なし」
    };

    //-------- レジスタの名前・種類・役割（トレースとデバッガの表示用）
    struct RegInfo {
        const char *name;                 // 例 "this" "lift" "l1" "st0_i4"
        bytecode::ValueKind kind;
        bytecode::RegRole role;
    };

    // パスのファイル名の部分（"D:/a/b/Player.cs" → "Player.cs"）
    const char *FileName( const char *path );

    //-------- 1つのメソッド（Script/scriptvm.h で前方宣言している型の中身）
    struct MethodInfo {
        const char *name;                 // 完全名。例 "GameContent.Calculator::AddI"
        const std::uint16_t *code;        // 命令列の先頭（ファイルの中を指す）
        std::uint32_t codeUnits;          // 命令列の長さ（16 ビット単位）
        std::uint16_t argCount;           // 引数の数（this を含む）。レジスタ r0 から並ぶ
        std::uint16_t regCount;           // レジスタの数
        bytecode::ValueKind returnKind;   // 戻り値の種類
        const LineInfo *lines;            // C# の行番号（命令位置の順）。無ければ lineCount = 0
        std::uint32_t lineCount;
        const RegInfo *regs;              // regCount 個
    };

    // pc の命令に対応する C# の行。無ければ nullptr
    const LineInfo *FindLine( const MethodInfo &method, std::uint32_t pc );

    //-------- 1つのフィールド
    struct FieldInfo {
        const char *name;                 // 例 "x"
        std::uint32_t offset;             // オブジェクトの先頭からの位置（バイト）
        bytecode::ValueKind kind;         // 種類（今は I4 か R4）
    };

    //-------- 1つの型（Script/scriptvm.h で前方宣言している型の中身）
    struct TypeInfo {
        const char *name;                 // 完全名。例 "GameContent.Player"
        std::uint32_t size;               // インスタンスの大きさ（バイト）
        const FieldInfo *fields;          // フィールド（宣言の順）
        std::uint32_t fieldCount;
    };

    //-------- 読み込んだ .mvm 全体
    struct Module {
        const MethodInfo *methods = nullptr;
        std::uint32_t methodCount = 0;
        const TypeInfo *types = nullptr;
        std::uint32_t typeCount = 0;
    };

    // 今読み込んである .mvm（scriptvm.cpp が持っている。デバッガがブレークポイントを探すのに使う）
    const Module &LoadedModule();

    // path を読んで検査し、*out に入れる。メモリは arena から確保する（解放しない）。
    // 失敗したら理由を stderr に出して false
    bool LoadModule( const char *path, memsys::Arena &arena, Module *out );

}

#endif
