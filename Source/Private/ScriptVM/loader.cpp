/******************************************************************************
 * loader.cpp: .mvm ファイルを読み、MethodInfo・TypeInfo の表を作る（形式は bytecode.h） */

#include "loader.h"
#include "Memory/memsys.h"

#include <cstdio>
#include <cstring>

namespace scriptvm {

    namespace {
        using namespace bytecode;

        // 読み込みの失敗を表示する
        bool fail( const char *path, const char *reason )
        {
            std::fprintf( stderr, "scriptvm: %s を読めません: %s\n", path, reason );
            return false;
        }

        bool failMethod( const char *path, const char *method, std::uint32_t pc, const char *reason )
        {
            std::fprintf( stderr, "scriptvm: %s を読めません: %s の位置 %04X: %s\n", path, method, pc, reason );
            return false;
        }

        // offset から size バイトがファイルの中に収まるか（足し算のあふれも考える）
        bool inFile( std::uint64_t offset, std::uint64_t size, std::uint64_t fileSize )
        {
            return offset <= fileSize && size <= fileSize - offset;
        }

        // pc が命令の切れ目か（先頭から命令の長さで進んで、ちょうど pc に当たるか）
        bool isInstructionStart( const MethodInfo &m, std::uint32_t pc )
        {
            std::uint32_t at = 0;
            while( at < pc ){
                const std::uint16_t raw = m.code[at];
                if( raw >= static_cast<std::uint16_t>( Op::Count ) ) return false; // 先の命令はまだ検査していない
                if( kOpInfo[raw].format == Format::Switch && at + 2 >= m.codeUnits ) return false;
                at += InstructionUnits( m.code + at );
            }
            return at == pc;
        }

        bool isValidTarget( const MethodInfo &m, std::uint16_t target )
        {
            return target < m.codeUnits && isInstructionStart( m, target );
        }

        // 1つのメソッドの命令列を検査する。
        // 命令番号・レジスタ番号・分岐先・フィールドの位置が範囲内か、最後が RET / RET_VOID / BR で終わるか
        // （最後の命令の後ろへ流れ出さないか）を見る。インタプリタはこれを前提に検査を省く。
        // maxObjectSize は .mvm の型のうち一番大きいインスタンスの大きさ（フィールドの位置の上限）
        bool verifyMethod( const char *path, const MethodInfo &m, std::uint32_t maxObjectSize )
        {
            if( m.codeUnits == 0 ) return failMethod( path, m.name, 0, "命令がありません" );
            if( m.regCount < m.argCount ) return failMethod( path, m.name, 0, "レジスタの数が引数より少ない" );

            std::uint32_t pc = 0;
            Op last = Op::NOP;
            while( pc < m.codeUnits ){
                const std::uint16_t *ins = m.code + pc;
                const std::uint16_t raw = ins[0];
                if( raw >= static_cast<std::uint16_t>( Op::Count ) ) return failMethod( path, m.name, pc, "知らない命令番号" );
                const Format format = kOpInfo[raw].format;
                if( format == Format::Switch && m.codeUnits - pc < 3 ) return failMethod( path, m.name, pc, "命令が途中で切れている" );
                const std::uint32_t units = InstructionUnits( ins );
                if( units > m.codeUnits - pc ) return failMethod( path, m.name, pc, "命令が途中で切れている" );

                // レジスタのオペランドの数（ins[1] から続く）
                std::uint32_t regOperands = 0;
                switch( format ){
                  case Format::R:       regOperands = 1; break;
                  case Format::RR:      regOperands = 2; break;
                  case Format::RRR:     regOperands = 3; break;
                  case Format::RRK:     regOperands = 2; break; // 3つ目は定数
                  case Format::RI32:    regOperands = 1; break;
                  case Format::RTarget: regOperands = 1; break;
                  case Format::Switch:  regOperands = 1; break;
                  default: break;
                }
                for( std::uint32_t i = 1; i <= regOperands; ++i ){
                    if( ins[i] >= m.regCount ) return failMethod( path, m.name, pc, "レジスタ番号が範囲外" );
                }

                // 分岐先
                if( format == Format::Target && !isValidTarget( m, ins[1] ) ) return failMethod( path, m.name, pc, "分岐先が命令の切れ目でない" );
                if( format == Format::RTarget && !isValidTarget( m, ins[2] ) ) return failMethod( path, m.name, pc, "分岐先が命令の切れ目でない" );
                if( format == Format::Switch ){
                    for( std::uint32_t i = 0; i < ins[2]; ++i ){
                        if( !isValidTarget( m, ins[3 + i] ) ) return failMethod( path, m.name, pc, "SWITCH の分岐先が命令の切れ目でない" );
                    }
                }

                // RRK の定数
                const Op op = static_cast<Op>( raw );
                if( op == Op::LDFLD_I4 || op == Op::LDFLD_R4 || op == Op::STFLD_I4 || op == Op::STFLD_R4 ){
                    if( std::uint32_t( ins[3] ) + 4 > maxObjectSize ) return failMethod( path, m.name, pc, "フィールドの位置がどの型にも収まらない" );
                }
                if( op == Op::MATHF && ins[3] >= static_cast<std::uint16_t>( MathFunc::Count ) ) return failMethod( path, m.name, pc, "知らない MathF の関数" );

                // 戻り値の種類と RET の組み合わせ
                if( op == Op::RET && m.returnKind == ValueKind::Void ) return failMethod( path, m.name, pc, "void のメソッドで RET" );
                if( op == Op::RET_VOID && m.returnKind != ValueKind::Void ) return failMethod( path, m.name, pc, "戻り値のあるメソッドで RET_VOID" );

                last = op;
                pc += units;
            }
            if( last != Op::RET && last != Op::RET_VOID && last != Op::BR ){
                return failMethod( path, m.name, pc, "最後の命令の後ろへ流れ出す" );
            }
            return true;
        }
    }

    const char *FileName( const char *path )
    {
        const char *name = path;
        for( const char *p = path; *p != '\0'; ++p ){
            if( *p == '\\' || *p == '/' ) name = p + 1;
        }
        return name;
    }

    const LineInfo *FindLine( const MethodInfo &method, std::uint32_t pc )
    {
        // 命令位置の順に並んでいるので、pc 以下で一番後ろのものを探す（数が少ないので前から順に見る）
        const LineInfo *found = nullptr;
        for( std::uint32_t i = 0; i < method.lineCount; ++i ){
            if( method.lines[i].pc > pc ) break;
            found = &method.lines[i];
        }
        return found;
    }

    bool LoadModule( const char *path, memsys::Arena &arena, Module *out )
    {
        //-------- ファイルを丸ごと読む（arena から確保し、以後この中を指して使う）
        std::FILE *fp = std::fopen( path, "rb" );
        if( fp == nullptr ) return fail( path, "ファイルを開けません" );
        std::fseek( fp, 0, SEEK_END );
        const long fileSizeLong = std::ftell( fp );
        std::fseek( fp, 0, SEEK_SET );
        if( fileSizeLong < static_cast<long>( sizeof( FileHeader ) ) ){
            std::fclose( fp );
            return fail( path, "ヘッダより小さい" );
        }
        const std::uint64_t fileSize = static_cast<std::uint64_t>( fileSizeLong );
        char *data = static_cast<char *>( arena.Allocate( static_cast<std::size_t>( fileSize ), 8 ) );
        if( data == nullptr ){
            std::fclose( fp );
            return fail( path, "メモリが足りません" );
        }
        const std::size_t read = std::fread( data, 1, static_cast<std::size_t>( fileSize ), fp );
        std::fclose( fp );
        if( read != fileSize ) return fail( path, "途中までしか読めません" );

        //-------- ヘッダ
        FileHeader header;
        std::memcpy( &header, data, sizeof( header ) );
        if( std::memcmp( header.magic, kMagic, sizeof( kMagic ) ) != 0 ) return fail( path, "MVMB で始まっていません" );
        if( header.version != kVersion ) return fail( path, "形式の版が違います（ILConverter で作り直してください）" );
        if( header.headerSize != sizeof( FileHeader ) ) return fail( path, "ヘッダの大きさが違います" );
        if( !inFile( header.stringsOffset, header.stringsSize, fileSize ) ) return fail( path, "文字列表がファイルの外" );
        if( !inFile( header.methodsOffset, std::uint64_t( header.methodCount ) * sizeof( MethodRecord ), fileSize ) ) return fail( path, "メソッド表がファイルの外" );
        if( !inFile( header.typesOffset, std::uint64_t( header.typeCount ) * sizeof( TypeRecord ), fileSize ) ) return fail( path, "型表がファイルの外" );
        if( !inFile( header.fieldsOffset, std::uint64_t( header.fieldCount ) * sizeof( FieldRecord ), fileSize ) ) return fail( path, "フィールド表がファイルの外" );
        if( !inFile( header.linesOffset, std::uint64_t( header.lineCount ) * sizeof( LineRecord ), fileSize ) ) return fail( path, "行番号表がファイルの外" );
        if( !inFile( header.regsOffset, std::uint64_t( header.regCount ) * sizeof( RegRecord ), fileSize ) ) return fail( path, "レジスタ表がファイルの外" );
        if( !inFile( header.codeOffset, std::uint64_t( header.codeUnits ) * 2, fileSize ) ) return fail( path, "コードがファイルの外" );
        if( header.codeOffset % 2 != 0 ) return fail( path, "コードの位置がそろっていません" );
        // 文字列表の最後が 0 なら、表の中のどの位置から読んでも表の中で終わる
        if( header.stringsSize == 0 || data[header.stringsOffset + header.stringsSize - 1] != '\0' ) return fail( path, "文字列表が 0 で終わっていません" );

        const char *strings = data + header.stringsOffset;
        const std::uint16_t *code = reinterpret_cast<const std::uint16_t *>( data + header.codeOffset );

        //-------- フィールド表 → FieldInfo の表
        FieldInfo *fields = memsys::NewArray<FieldInfo>( arena, header.fieldCount );
        if( fields == nullptr && header.fieldCount > 0 ) return fail( path, "メモリが足りません" );
        for( std::uint32_t i = 0; i < header.fieldCount; ++i ){
            FieldRecord record;
            std::memcpy( &record, data + header.fieldsOffset + i * sizeof( FieldRecord ), sizeof( record ) );
            if( record.name >= header.stringsSize ) return fail( path, "フィールド名が文字列表の外" );
            if( record.kind != static_cast<std::uint8_t>( ValueKind::I4 ) && record.kind != static_cast<std::uint8_t>( ValueKind::R4 ) ){
                return fail( path, "フィールドの種類が不正" );
            }
            fields[i] = FieldInfo{ strings + record.name, record.offset, static_cast<ValueKind>( record.kind ) };
        }

        //-------- 型表 → TypeInfo の表
        TypeInfo *types = memsys::NewArray<TypeInfo>( arena, header.typeCount );
        if( types == nullptr && header.typeCount > 0 ) return fail( path, "メモリが足りません" );
        std::uint32_t maxObjectSize = 0;
        for( std::uint32_t i = 0; i < header.typeCount; ++i ){
            TypeRecord record;
            std::memcpy( &record, data + header.typesOffset + i * sizeof( TypeRecord ), sizeof( record ) );
            if( record.name >= header.stringsSize ) return fail( path, "型名が文字列表の外" );
            if( record.firstField > header.fieldCount || record.fieldCount > header.fieldCount - record.firstField ){
                return fail( path, "型のフィールドがフィールド表の外" );
            }
            if( record.size == 0 || record.size > 0xFFFF ) return fail( path, "型の大きさが不正" );
            for( std::uint32_t f = 0; f < record.fieldCount; ++f ){
                if( fields[record.firstField + f].offset + 4 > record.size ) return fail( path, "フィールドが型の大きさに収まらない" );
            }
            types[i] = TypeInfo{ strings + record.name, record.size, fields + record.firstField, record.fieldCount };
            if( record.size > maxObjectSize ) maxObjectSize = record.size;
        }

        //-------- 行番号表 → LineInfo の表（命令位置の検査はメソッドを読む時に行う）
        LineInfo *lines = memsys::NewArray<LineInfo>( arena, header.lineCount );
        if( lines == nullptr && header.lineCount > 0 ) return fail( path, "メモリが足りません" );
        for( std::uint32_t i = 0; i < header.lineCount; ++i ){
            LineRecord record;
            std::memcpy( &record, data + header.linesOffset + i * sizeof( LineRecord ), sizeof( record ) );
            if( record.file >= header.stringsSize ) return fail( path, "行番号のファイル名が文字列表の外" );
            lines[i] = LineInfo{ record.pc, strings + record.file, record.line };
        }

        //-------- レジスタ表 → RegInfo の表
        RegInfo *regs = memsys::NewArray<RegInfo>( arena, header.regCount );
        if( regs == nullptr && header.regCount > 0 ) return fail( path, "メモリが足りません" );
        for( std::uint32_t i = 0; i < header.regCount; ++i ){
            RegRecord record;
            std::memcpy( &record, data + header.regsOffset + i * sizeof( RegRecord ), sizeof( record ) );
            if( record.name >= header.stringsSize ) return fail( path, "レジスタ名が文字列表の外" );
            if( record.kind > static_cast<std::uint8_t>( ValueKind::Ref ) ) return fail( path, "レジスタの種類が不正" );
            if( record.role > static_cast<std::uint8_t>( RegRole::Stack ) ) return fail( path, "レジスタの役割が不正" );
            regs[i] = RegInfo{ strings + record.name, static_cast<ValueKind>( record.kind ), static_cast<RegRole>( record.role ) };
        }

        //-------- メソッド表 → MethodInfo の表
        MethodInfo *methods = memsys::NewArray<MethodInfo>( arena, header.methodCount );
        if( methods == nullptr && header.methodCount > 0 ) return fail( path, "メモリが足りません" );
        for( std::uint32_t i = 0; i < header.methodCount; ++i ){
            MethodRecord record;
            std::memcpy( &record, data + header.methodsOffset + i * sizeof( MethodRecord ), sizeof( record ) );
            if( record.name >= header.stringsSize ) return fail( path, "メソッド名が文字列表の外" );
            if( record.returnKind > static_cast<std::uint8_t>( ValueKind::Ref ) ) return fail( path, "戻り値の種類が不正" );
            if( record.codeStart > header.codeUnits || record.codeUnits > header.codeUnits - record.codeStart ){
                return fail( path, "メソッドの命令列がコードの外" );
            }

            MethodInfo &m = methods[i];
            m.name = strings + record.name;
            m.code = code + record.codeStart;
            m.codeUnits = record.codeUnits;
            m.argCount = record.argCount;
            m.regCount = record.regCount;
            m.returnKind = static_cast<ValueKind>( record.returnKind );

            // 行番号: 表の中に収まり、命令位置が命令列の中で増えていく順か
            if( record.firstLine > header.lineCount || record.lineCount > header.lineCount - record.firstLine ){
                return fail( path, "メソッドの行番号が行番号表の外" );
            }
            m.lines = lines + record.firstLine;
            m.lineCount = record.lineCount;
            for( std::uint32_t l = 0; l < m.lineCount; ++l ){
                if( m.lines[l].pc >= m.codeUnits ) return failMethod( path, m.name, m.lines[l].pc, "行番号の命令位置が命令列の外" );
                if( l > 0 && m.lines[l].pc <= m.lines[l - 1].pc ) return failMethod( path, m.name, m.lines[l].pc, "行番号が命令位置の順に並んでいない" );
            }

            // レジスタの名前と種類: regCount 個が表に収まるか
            if( record.firstReg > header.regCount || record.regCount > header.regCount - record.firstReg ){
                return fail( path, "メソッドのレジスタがレジスタ表の外" );
            }
            m.regs = regs + record.firstReg;

            if( !verifyMethod( path, m, maxObjectSize ) ) return false;
        }

        out->methods = methods;
        out->methodCount = header.methodCount;
        out->types = types;
        out->typeCount = header.typeCount;
        return true;
    }

}
