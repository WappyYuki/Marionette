using System;
using System.Collections.Generic;
using System.IO;
using System.Reflection.Metadata;
using System.Reflection.Metadata.Ecma335;

namespace ILConverter
{
    // C# のソースの位置（ファイル名と行）。Line が 0 の時は「対応する行がない」（コンパイラが足した命令など）
    internal readonly record struct SourcePos(string File, int Line)
    {
        public static readonly SourcePos None = new("", 0);
        public bool HasLine => Line > 0;
        public string FileName => Path.GetFileName(File);
        public override string ToString() => HasLine ? $"{FileName}:{Line}" : "-";
    }

    // Portable PDB（GameContent.pdb）から「IL の位置 → C# のファイルと行」を読む（docs/vm-trace.md）。
    //
    // C# のコンパイラは、各メソッドの IL に「シーケンスポイント」を付けて PDB に書く。
    // シーケンスポイントは「IL のこの位置から、ソースのこの行の処理が始まる」という印で、
    // 次のシーケンスポイントまでの IL は同じ行のもの。デバッガのステップ実行もこれを使っている。
    //
    // 行番号 0xFEEFEE の印は「隠し」で、コンパイラが足した命令（switch の行き先の準備など）を表す。
    internal sealed class DebugInfo : IDisposable
    {
        private const int HiddenLine = 0xFEEFEE;

        private readonly MetadataReaderProvider provider;
        private readonly MetadataReader pdb;
        private readonly Dictionary<string, string[]?> sourceCache = new(StringComparer.OrdinalIgnoreCase);

        private DebugInfo(MetadataReaderProvider provider)
        {
            this.provider = provider;
            pdb = provider.GetMetadataReader();
        }

        // dll の隣の .pdb を開く。無い・Portable PDB でない時は警告を出して null（行番号なしで続ける）
        public static DebugInfo? TryOpen(string dllPath)
        {
            string path = Path.ChangeExtension(dllPath, ".pdb");
            if (!File.Exists(path))
            {
                Console.Error.WriteLine($"警告: {path} がないので、C# の行番号なしで書き出します");
                return null;
            }
            try
            {
                var provider = MetadataReaderProvider.FromPortablePdbStream(File.OpenRead(path));
                return new DebugInfo(provider);
            }
            catch (BadImageFormatException)
            {
                Console.Error.WriteLine($"警告: {path} は Portable PDB ではないので、C# の行番号なしで書き出します");
                return null;
            }
        }

        public void Dispose() => provider.Dispose();

        // メソッドのシーケンスポイントを IL の位置の順に返す（無ければ空）
        public List<(int IlOffset, SourcePos Pos)> SequencePoints(MethodDefinitionHandle method)
        {
            var list = new List<(int, SourcePos)>();
            // PDB の MethodDebugInformation 表は、dll の MethodDef 表と同じ行番号で対応している
            var info = pdb.GetMethodDebugInformation(method.ToDebugInformationHandle());
            foreach (var sp in info.GetSequencePoints())
            {
                if (sp.IsHidden || sp.StartLine == HiddenLine)
                {
                    list.Add((sp.Offset, SourcePos.None));
                    continue;
                }
                string file = pdb.GetString(pdb.GetDocument(sp.Document).Name);
                list.Add((sp.Offset, new SourcePos(file, sp.StartLine)));
            }
            list.Sort((a, b) => a.Item1.CompareTo(b.Item1));
            return list;
        }

        // ローカル変数の番号 → C# での名前（docs/vm-debugger-plan.md 2.4）。
        // PDB の LocalScope（IL の範囲ごとの変数のまとまり）を全て見て、名前のある変数を集める。
        // コンパイラが足した変数（switch の値の置き場など）は名前が無いので入らない。
        // 同じ番号が別の範囲で別の名前に使われる時は、最初に見つけた名前にする（範囲ごとの区別は D2）
        public Dictionary<int, string> LocalNames(MethodDefinitionHandle method)
        {
            var names = new Dictionary<int, string>();
            foreach (var scopeHandle in pdb.GetLocalScopes(method))
            {
                var scope = pdb.GetLocalScope(scopeHandle);
                foreach (var varHandle in scope.GetLocalVariables())
                {
                    var v = pdb.GetLocalVariable(varHandle);
                    if ((v.Attributes & LocalVariableAttributes.DebuggerHidden) != 0) continue;
                    names.TryAdd(v.Index, pdb.GetString(v.Name));
                }
            }
            return names;
        }

        // ソースの1行（一覧表示用）。ファイルが読めなければ null
        public string? SourceLine(SourcePos pos)
        {
            if (!pos.HasLine) return null;
            if (!sourceCache.TryGetValue(pos.File, out var lines))
            {
                lines = File.Exists(pos.File) ? File.ReadAllLines(pos.File) : null;
                sourceCache[pos.File] = lines;
            }
            return lines != null && pos.Line <= lines.Length ? lines[pos.Line - 1].Trim() : null;
        }
    }
}
