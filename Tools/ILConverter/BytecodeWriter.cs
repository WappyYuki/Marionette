using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection;
using System.Reflection.Metadata;
using System.Reflection.PortableExecutable;
using System.Text;

namespace ILConverter
{
    // フィールドの置き場所（オブジェクトの先頭から Offset バイト目）
    internal sealed record VmField(string Name, int Offset, StackKind Kind);

    // VM が読むバイトコードファイル（GameContent.mvm）を書き出す。
    //
    // ★ 形式は Source/Private/ScriptVM/bytecode.h の FileHeader / MethodRecord / TypeRecord / FieldRecord と
    //    一致させること。数値は全てリトルエンディアン。各部分の先頭は 4 バイト境界にそろえる。
    //
    //   ┌──────────────────────────── ファイルの先頭
    //   │ ヘッダ（64 バイト）
    //   │   +0  char[4] 'M' 'V' 'M' 'B'   識別子
    //   │   +4  u16     版（今は 4）
    //   │   +6  u16     ヘッダの大きさ（64）
    //   │   +8  u32     文字列表の位置（ファイル先頭からのバイト数）
    //   │   +12 u32     文字列表の大きさ（バイト）
    //   │   +16 u32     メソッド表の位置
    //   │   +20 u32     メソッドの数
    //   │   +24 u32     型表の位置
    //   │   +28 u32     型の数
    //   │   +32 u32     フィールド表の位置
    //   │   +36 u32     フィールドの数
    //   │   +40 u32     行番号表の位置
    //   │   +44 u32     行番号表の数
    //   │   +48 u32     レジスタ表の位置
    //   │   +52 u32     レジスタ表の数
    //   │   +56 u32     コードの位置
    //   │   +60 u32     コードの長さ（16 ビット単位の数）
    //   ├────────────────────────────
    //   │ 文字列表: UTF-8 の文字列を 0 終端で並べたもの。
    //   │   他の部分からは「文字列表の先頭からのバイト位置」で指す（C++ 側はそのまま const char* にできる）
    //   ├────────────────────────────
    //   │ メソッド表: 1 メソッド 32 バイト × メソッドの数
    //   │   +0  u32 名前（文字列表の位置）。例 "GameContent.Calculator::AddI"
    //   │   +4  u16 引数の数（this を含む）
    //   │   +6  u16 レジスタの数（引数 + ローカル変数 + 評価スタック用）
    //   │   +8  u8  戻り値の種類（VmValueKind: 0=void 1=I4 2=I8 3=R4 4=R8 5=Ref）
    //   │   +9  u8  予備（0）
    //   │   +10 u16 予備（0）
    //   │   +12 u32 コードの開始位置（コードの先頭からの 16 ビット単位の位置）
    //   │   +16 u32 コードの長さ（16 ビット単位）
    //   │   +20 u32 最初の行番号（行番号表の番号）
    //   │   +24 u32 行番号の数（0 なら行番号なし）
    //   │   +28 u32 最初のレジスタ（レジスタ表の番号。レジスタの数だけ続く）
    //   ├────────────────────────────
    //   │ 型表: 1 型 16 バイト × 型の数
    //   │   +0  u32 名前（文字列表の位置）。例 "GameContent.Player"
    //   │   +4  u32 インスタンスの大きさ（バイト。C++ 側はこの大きさを 0 で埋めて確保する）
    //   │   +8  u32 最初のフィールド（フィールド表の番号）
    //   │   +12 u32 フィールドの数
    //   ├────────────────────────────
    //   │ フィールド表: 1 フィールド 12 バイト × フィールドの数（型ごとに続けて並ぶ）
    //   │   +0  u32 名前（文字列表の位置）。例 "x"
    //   │   +4  u32 オブジェクトの先頭からの位置（バイト）
    //   │   +8  u8  種類（VmValueKind）
    //   │   +9  u8  予備（0）
    //   │   +10 u16 予備（0）
    //   ├────────────────────────────
    //   │ 行番号表: 1 つ 12 バイト（docs/vm-trace.md）。メソッドごとに命令位置の順に続けて並ぶ。
    //   │   「この命令位置から、C# のこのファイル・この行の処理」。次の行番号の位置までは同じ行
    //   │   +0  u32 命令位置（メソッドの先頭からの 16 ビット単位の位置）
    //   │   +4  u32 ソースのフルパス（文字列表の位置）。例 "D:\work\Marionette\GameContent\Player.cs"
    //   │   +8  u32 行（1 から。0 は「対応する C# の行なし」）
    //   ├────────────────────────────
    //   │ レジスタ表: 1 つ 8 バイト。メソッドごとにレジスタの数だけ続けて並ぶ（トレースの表示用）
    //   │   +0  u32 名前（文字列表の位置）。例 "this" "a" "l0" "st0_i4"
    //   │   +4  u8  種類（VmValueKind）
    //   │   +5  u8  役割（VmRegRole: 0=引数 1=名前のあるローカル変数 2=コンパイラのローカル変数 3=評価スタック用）
    //   │   +6  u16 予備（0）
    //   ├────────────────────────────
    //   │ コード: 全メソッドの命令列（u16 の並び。命令の形は Bytecode.cs）
    //   └────────────────────────────
    //
    // 同じ内容を人が読める形にした一覧（GameContent.mvm.txt）も一緒に書き出す。
    internal sealed class BytecodeWriter
    {
        public const ushort Version = 4;
        private const int HeaderSize = 64;
        private const int MethodRecordSize = 32;
        private const int LineRecordSize = 12;
        private const int RegRecordSize = 8;
        private const int TypeRecordSize = 16;
        private const int FieldRecordSize = 12;

        private sealed record VmType(string Name, int Size, List<VmField> Fields);

        private readonly List<BytecodeCompiler> methods = new();
        private readonly List<VmType> vmTypes = new();

        // 型のフィールドの置き場所を決め、メソッドを全てバイトコードに直して加える
        // debugInfo は PDB（行番号）。無ければ null で、行番号表は空になる
        public void AddType(MetadataReader md, PEReader pe, CppTypeProvider types, DebugInfo? debugInfo, TypeDefinitionHandle handle)
        {
            var td = md.GetTypeDefinition(handle);
            string fullName = Naming.FullName(md, handle);
            if (td.BaseType.Kind != HandleKind.TypeReference || Naming.FullName(md, (TypeReferenceHandle)td.BaseType) != "System.Object")
            {
                throw new NotSupportedException($"{fullName}: object 以外を継承したクラスは VM ではまだ扱えません");
            }

            // フィールドの置き場所: 宣言の順に 4 バイトずつ並べる（int と float だけ）。
            // まだオブジェクトの頭（型情報・GC の印。計画書 5.1）は付けず、先頭から並べる
            var layout = new Dictionary<FieldDefinitionHandle, VmField>();
            var list = new List<VmField>();
            int offset = 0;
            foreach (var fh in td.GetFields())
            {
                var f = md.GetFieldDefinition(fh);
                string name = md.GetString(f.Name);
                if ((f.Attributes & FieldAttributes.Literal) != 0) continue; // 定数は IL に埋め込まれる
                if ((f.Attributes & FieldAttributes.Static) != 0) throw new NotSupportedException($"{fullName} の static フィールド {name} は VM ではまだ扱えません");
                var kind = f.DecodeSignature(types, null).Kind;
                if (kind is not (StackKind.I4 or StackKind.R4)) throw new NotSupportedException($"{fullName} のフィールド {name}: 今の VM は int と float だけを扱えます（{kind}）");
                var vf = new VmField(name, offset, kind);
                offset += 4;
                layout.Add(fh, vf);
                list.Add(vf);
            }
            int size = Math.Max(8, (offset + 7) & ~7);
            vmTypes.Add(new VmType(fullName, size, list));

            foreach (var mh in td.GetMethods())
            {
                var m = md.GetMethodDefinition(mh);
                string name = md.GetString(m.Name);
                if (m.RelativeVirtualAddress == 0) continue; // 本体のないメソッド（abstract・extern）
                if (name == ".ctor") continue;               // 今は C++ 側が 0 で埋めて確保するので、コンストラクタは出さない
                if (name == ".cctor") throw new NotSupportedException($"{fullName} の static コンストラクタは VM ではまだ扱えません");

                var compiler = new BytecodeCompiler(md, pe, types, layout, debugInfo, mh);
                compiler.Compile();
                if (methods.Exists(x => x.FullName == compiler.FullName))
                {
                    throw new NotSupportedException($"{compiler.FullName} が2つあります（オーバーロードは VM ではまだ扱えません）");
                }
                methods.Add(compiler);
            }
        }

        public int MethodCount => methods.Count;
        public int TypeCount => vmTypes.Count;

        public void Write(string path, string sourceName)
        {
            // 文字列表（同じ文字列は1回だけ入れる）
            var strings = new MemoryStream();
            var stringPos = new Dictionary<string, uint>(StringComparer.Ordinal);
            uint AddString(string s)
            {
                if (stringPos.TryGetValue(s, out uint pos)) return pos;
                pos = (uint)strings.Length;
                byte[] bytes = Encoding.UTF8.GetBytes(s);
                strings.Write(bytes);
                strings.WriteByte(0);
                stringPos.Add(s, pos);
                return pos;
            }
            var methodNames = new uint[methods.Count];
            for (int i = 0; i < methods.Count; ++i) methodNames[i] = AddString(methods[i].FullName);
            var typeNames = new uint[vmTypes.Count];
            var fieldNames = new List<uint>();
            for (int i = 0; i < vmTypes.Count; ++i)
            {
                typeNames[i] = AddString(vmTypes[i].Name);
                foreach (var f in vmTypes[i].Fields) fieldNames.Add(AddString(f.Name));
            }

            // 行番号表・レジスタ表の文字列
            var lineFiles = new List<uint>();
            var regNamePos = new List<uint>();
            foreach (var m in methods)
            {
                foreach (var (_, pos) in m.Lines) lineFiles.Add(AddString(pos.HasLine ? pos.File : ""));
                foreach (string n in m.RegNames) regNamePos.Add(AddString(n));
            }

            // 各部分の位置
            int stringsOffset = HeaderSize;
            int stringsSize = (int)strings.Length;
            int methodsOffset = Align4(stringsOffset + stringsSize);
            int typesOffset = methodsOffset + MethodRecordSize * methods.Count;
            int fieldsOffset = typesOffset + TypeRecordSize * vmTypes.Count;
            int linesOffset = fieldsOffset + FieldRecordSize * fieldNames.Count;
            int regsOffset = linesOffset + LineRecordSize * lineFiles.Count;
            int codeOffset = regsOffset + RegRecordSize * regNamePos.Count;
            int codeUnits = 0;
            foreach (var m in methods) codeUnits += m.Code.Count;

            var file = new MemoryStream();
            using (var w = new BinaryWriter(file, Encoding.UTF8, leaveOpen: true))
            {
                // ヘッダ
                w.Write((byte)'M'); w.Write((byte)'V'); w.Write((byte)'M'); w.Write((byte)'B');
                w.Write(Version);
                w.Write((ushort)HeaderSize);
                w.Write((uint)stringsOffset);
                w.Write((uint)stringsSize);
                w.Write((uint)methodsOffset);
                w.Write((uint)methods.Count);
                w.Write((uint)typesOffset);
                w.Write((uint)vmTypes.Count);
                w.Write((uint)fieldsOffset);
                w.Write((uint)fieldNames.Count);
                w.Write((uint)linesOffset);
                w.Write((uint)lineFiles.Count);
                w.Write((uint)regsOffset);
                w.Write((uint)regNamePos.Count);
                w.Write((uint)codeOffset);
                w.Write((uint)codeUnits);

                // 文字列表
                w.Write(strings.ToArray());
                Pad(w, methodsOffset);

                // メソッド表
                uint codeStart = 0, firstLine = 0, firstReg = 0;
                for (int i = 0; i < methods.Count; ++i)
                {
                    var m = methods[i];
                    w.Write(methodNames[i]);
                    w.Write((ushort)m.ArgCount);
                    w.Write((ushort)m.RegCount);
                    w.Write((byte)m.ReturnKind);
                    w.Write((byte)0);
                    w.Write((ushort)0);
                    w.Write(codeStart);
                    w.Write((uint)m.Code.Count);
                    w.Write(firstLine);
                    w.Write((uint)m.Lines.Count);
                    w.Write(firstReg);
                    codeStart += (uint)m.Code.Count;
                    firstLine += (uint)m.Lines.Count;
                    firstReg += (uint)m.RegCount;
                }

                // 型表
                uint firstField = 0;
                for (int i = 0; i < vmTypes.Count; ++i)
                {
                    w.Write(typeNames[i]);
                    w.Write((uint)vmTypes[i].Size);
                    w.Write(firstField);
                    w.Write((uint)vmTypes[i].Fields.Count);
                    firstField += (uint)vmTypes[i].Fields.Count;
                }

                // フィールド表
                int fieldIndex = 0;
                foreach (var t in vmTypes)
                {
                    foreach (var f in t.Fields)
                    {
                        w.Write(fieldNames[fieldIndex++]);
                        w.Write((uint)f.Offset);
                        w.Write((byte)(f.Kind == StackKind.I4 ? VmValueKind.I4 : VmValueKind.R4));
                        w.Write((byte)0);
                        w.Write((ushort)0);
                    }
                }

                // 行番号表
                int lineIndex = 0;
                foreach (var m in methods)
                {
                    foreach (var (pc, pos) in m.Lines)
                    {
                        w.Write((uint)pc);
                        w.Write(lineFiles[lineIndex++]);
                        w.Write((uint)pos.Line);
                    }
                }

                // レジスタ表
                int regIndex = 0;
                foreach (var m in methods)
                {
                    for (int r = 0; r < m.RegCount; ++r)
                    {
                        var kind = m.RegKinds[r];
                        w.Write(regNamePos[regIndex++]);
                        w.Write((byte)(kind switch { StackKind.I4 => VmValueKind.I4, StackKind.R4 => VmValueKind.R4, StackKind.I8 => VmValueKind.I8, StackKind.R8 => VmValueKind.R8, _ => VmValueKind.Ref }));
                        w.Write((byte)m.RegRoles[r]);
                        w.Write((ushort)0);
                    }
                }

                // コード
                foreach (var m in methods)
                {
                    foreach (ushort u in m.Code) w.Write(u);
                }
            }
            File.WriteAllBytes(path, file.ToArray());

            // 人が読む一覧
            var text = new StringBuilder();
            text.AppendLine($"// 自動生成: ILConverter が {sourceName} から生成した {Path.GetFileName(path)} の中身。手で編集しないこと");
            text.AppendLine($"// 型 {vmTypes.Count} 個・メソッド {methods.Count} 個・コード {codeUnits} 単位（16 ビット）・ファイル {file.Length} バイト");
            text.AppendLine("// 左が IL、右が VM の命令（位置はメソッドの先頭からの 16 ビット単位、16 進）");
            foreach (var t in vmTypes)
            {
                text.AppendLine();
                text.AppendLine($"型 {t.Name}  大きさ {t.Size} バイト");
                foreach (var f in t.Fields) text.AppendLine($"  +{f.Offset,-3} {f.Name}（{f.Kind}）");
            }
            foreach (var m in methods)
            {
                text.AppendLine();
                text.Append(m.Listing());
            }
            File.WriteAllText(path + ".txt", text.ToString().ReplaceLineEndings("\r\n"), new UTF8Encoding(false));
        }

        private static int Align4(int value) => (value + 3) & ~3;

        private static void Pad(BinaryWriter w, int position)
        {
            while (w.BaseStream.Position < position) w.Write((byte)0);
        }
    }
}
