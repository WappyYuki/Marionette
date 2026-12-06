using System;
using System.Collections.Generic;
using System.IO;
using System.Linq;
using System.Reflection;
using System.Reflection.Metadata;
using System.Reflection.PortableExecutable;
using System.Text;

namespace ILConverter
{
    // GameContent.dll などの IL を読み、指定した型を C++ の構造体とメンバー関数に変換する（実験中）。
    //
    // 今の対応範囲: 数値型のフィールドとローカル変数、四則演算・比較・分岐・switch、
    // 同じアセンブリ内のメソッド呼び出し、MathF / Math の数学関数。
    // GC・文字列・配列・例外・仮想関数・static フィールドは未対応で、出てきたらエラーで止まる。
    public static class Program
    {
        public static int Main(string[] args)
        {
            // 3つ目に --mvm があれば、C++ の代わりに VM 用のバイトコード（.mvm）を書き出す
            bool mvm = args.Length >= 3 && args[2] == "--mvm";
            if (args.Length < (mvm ? 4 : 3))
            {
                Console.Error.WriteLine("使い方: ILConverter <入力.dll> <出力フォルダ> <型の完全名>...");
                Console.Error.WriteLine("        ILConverter <入力.dll> <出力フォルダ> --mvm <型の完全名>...   （VM 用の .mvm を書き出す）");
                return 2;
            }
            string input = args[0];
            string outDir = args[1];
            var typeNames = args.Skip(mvm ? 3 : 2).ToHashSet(StringComparer.Ordinal);

            try
            {
                using var stream = File.OpenRead(input);
                using var pe = new PEReader(stream);
                var md = pe.GetMetadataReader();
                string module = Naming.Sanitize(Path.GetFileNameWithoutExtension(input));

                var targets = md.TypeDefinitions.Where(h => typeNames.Contains(Naming.FullName(md, h))).ToList();
                foreach (string missing in typeNames.Except(targets.Select(h => Naming.FullName(md, h))))
                {
                    throw new InvalidOperationException($"型 {missing} が {input} にありません");
                }

                if (mvm)
                {
                    var writer = new BytecodeWriter();
                    using var debugInfo = DebugInfo.TryOpen(input); // C# の行番号（無くても続ける）
                    foreach (var h in targets) writer.AddType(md, pe, new CppTypeProvider(), debugInfo, h);
                    Directory.CreateDirectory(outDir);
                    string mvmPath = Path.Combine(outDir, module + ".mvm");
                    writer.Write(mvmPath, Path.GetFileName(input));
                    Console.WriteLine($"{writer.TypeCount} 個の型・{writer.MethodCount} 個のメソッドを {mvmPath}（一覧は .mvm.txt）に書き出しました");
                    return 0;
                }

                var header = new StringBuilder();
                var source = new StringBuilder();
                var types = new CppTypeProvider();

                header.AppendLine($"// 自動生成: ILConverter が {Path.GetFileName(input)} から生成。手で編集しないこと");
                header.AppendLine("#pragma once");
                header.AppendLine();
                header.AppendLine("#include <cstdint>");
                header.AppendLine();
                foreach (var h in targets) header.AppendLine($"struct {Naming.CppTypeName(md, h)};");

                source.AppendLine($"// 自動生成: ILConverter が {Path.GetFileName(input)} から生成。手で編集しないこと");
                source.AppendLine($"#include \"{module}.gen.h\"");
                source.AppendLine();
                source.AppendLine("#include <cmath>");
                source.AppendLine("#include <limits>");

                foreach (var h in targets)
                {
                    WriteType(md, pe, types, h, header, source);
                }

                Directory.CreateDirectory(outDir);
                var utf8 = new UTF8Encoding(false);
                File.WriteAllText(Path.Combine(outDir, module + ".gen.h"), header.ToString().ReplaceLineEndings("\r\n"), utf8);
                File.WriteAllText(Path.Combine(outDir, module + ".gen.cpp"), source.ToString().ReplaceLineEndings("\r\n"), utf8);
                Console.WriteLine($"{targets.Count} 個の型を {Path.Combine(outDir, module)}.gen.h / .gen.cpp に書き出しました");
                return 0;
            }
            catch (Exception e) when (e is NotSupportedException or InvalidOperationException or IOException or BadImageFormatException)
            {
                Console.Error.WriteLine("エラー: " + e.Message);
                return 1;
            }
        }

        private static void WriteType(MetadataReader md, PEReader pe, CppTypeProvider types, TypeDefinitionHandle handle,
                                      StringBuilder header, StringBuilder source)
        {
            var td = md.GetTypeDefinition(handle);
            string name = Naming.CppTypeName(md, handle);
            string fullName = Naming.FullName(md, handle);

            header.AppendLine();
            header.AppendLine($"// {fullName}");
            header.AppendLine($"struct {name}");
            header.AppendLine("{");

            // フィールド（定数は IL に値が埋め込まれるので出さない）
            foreach (var fh in td.GetFields())
            {
                var f = md.GetFieldDefinition(fh);
                if ((f.Attributes & FieldAttributes.Literal) != 0) continue;
                if ((f.Attributes & FieldAttributes.Static) != 0)
                {
                    throw new NotSupportedException($"{fullName} の static フィールド {md.GetString(f.Name)} はまだ変換できません");
                }
                var t = f.DecodeSignature(types, null);
                header.AppendLine($"    {t.Name} {Naming.Sanitize(md.GetString(f.Name))} = {{}};");
            }

            // メソッド
            var methods = new List<MethodTranslator>();
            foreach (var mh in td.GetMethods())
            {
                var m = md.GetMethodDefinition(mh);
                if (m.RelativeVirtualAddress == 0) continue; // 本体のないメソッド（abstract・extern）
                if (md.GetString(m.Name) == ".cctor") throw new NotSupportedException($"{fullName} の static コンストラクタはまだ変換できません");
                methods.Add(new MethodTranslator(md, pe, types, mh, name));
            }
            if (methods.Count > 0) header.AppendLine();
            foreach (var m in methods)
            {
                header.AppendLine("    " + m.Declaration());
            }
            header.AppendLine("};");

            foreach (var m in methods)
            {
                source.AppendLine();
                source.Append(m.Definition());
            }
        }
    }
}
