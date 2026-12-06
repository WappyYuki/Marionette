using System;
using System.Collections.Generic;
using System.Collections.Immutable;
using System.Globalization;
using System.Linq;
using System.Reflection.Metadata;
using System.Reflection.Metadata.Ecma335;
using System.Reflection.PortableExecutable;
using System.Text;

namespace ILConverter
{
    // 1つのメソッドの IL を、VM のレジスタ型命令（Bytecode.cs）に直す。
    //
    // 考え方は MethodTranslator（C++ 出力）と同じ。IL の評価スタックを「深さ × 種類」ごとの
    // 置き場所で表す。C++ 出力ではそれが変数 st0_i4 などだったが、ここではレジスタ番号になる。
    //
    //   レジスタの並び（1つのメソッドの中で）
    //     r0 .. r(引数の数-1)          引数。インスタンスメソッドなら r0 = this
    //     続けて ローカル変数の数だけ   ローカル変数 l0, l1, ...
    //     その後ろ                      評価スタック用（st0_i4, st1_i4, st0_f4 ... 初めて使った順に番号を振る）
    //
    // 引数を先頭に置くのは、後で CALL を作る時に「呼び出し側が引数を並べた所から、呼ばれた側の
    // レジスタが始まる」形（Lua 方式、計画書 4.2）にしやすくするため。
    //
    // 扱う IL（それ以外が出てきたら NotSupportedException で止める）
    //   第一歩: nop / ldarg / starg / ldloc / stloc / ldc.i4 / ldc.r4 / add / sub / mul / div / rem /
    //           neg / conv.i4 / conv.r4 / ret / br
    //   第二歩: dup / pop / ldfld / stfld / ceq / clt / cgt（.un 付きも）/ brtrue / brfalse /
    //           beq / bne.un / blt / ble / bgt / bge（.un 付きも）/ switch / call（MathF の関数だけ）
    // 値の種類は int（I4）と float（R4）、それと this などのオブジェクトの参照（Ref）だけ。
    internal sealed class BytecodeCompiler
    {
        private readonly MetadataReader md;
        private readonly MethodDefinition method;
        private readonly MethodSignature<CppType> signature;
        private readonly PEReader pe;
        private readonly CppTypeProvider types;
        private readonly IReadOnlyDictionary<FieldDefinitionHandle, VmField> fields;

        // 引数（this を含む）とローカル変数の種類と、一覧表示用の名前
        private readonly List<StackKind> argKinds = new();
        private readonly List<string> regNames = new();
        private readonly List<StackKind> regKinds = new();   // レジスタごとの値の種類（トレース表示用）
        private readonly List<VmRegRole> regRoles = new();   // レジスタごとの役割（デバッガが「C# の変数」だけを出すため）
        private readonly MethodDefinitionHandle handle;
        private ImmutableArray<CppType> locals = ImmutableArray<CppType>.Empty;

        // 評価スタック。stack[i] は深さ i の値の種類
        private List<StackKind> stack = new();
        private readonly Dictionary<(int Depth, StackKind Kind), int> stackRegs = new();
        // 分岐先の IL 位置での評価スタックの形（合流点で形が合うかの確認用）
        private readonly Dictionary<int, List<StackKind>> stateAt = new();

        // IL の位置 → VM の命令の位置（16 ビット単位）。分岐先の解決に使う
        private readonly Dictionary<int, int> pcAt = new();
        // 後で分岐先を書き込む場所（Code の添字）と、その IL の分岐先
        private readonly List<(int Pos, int IlTarget)> fixups = new();
        // 一覧表示用: IL 命令ごとに、出した VM 命令の範囲
        private readonly List<(string Il, int IlOffset, int Begin, int End)> listing = new();

        // C# の行番号（docs/vm-trace.md）。PDB が無ければ null
        private readonly DebugInfo? debugInfo;
        private List<(int IlOffset, SourcePos Pos)> sequencePoints = new();

        public string FullName { get; }
        public int ArgCount => argKinds.Count;
        public int LocalCount => locals.Length;
        public int RegCount => regNames.Count;
        public VmValueKind ReturnKind { get; }
        public List<ushort> Code { get; } = new();

        // VM の命令位置 → C# の位置の表。行が変わる所だけを、命令位置の順に並べる（.mvm の行番号表）
        public List<(int Pc, SourcePos Pos)> Lines { get; } = new();
        // レジスタごとの名前（this・a・l0・st0_i4 など）と種類（.mvm のレジスタ表。トレースの表示に使う）
        public IReadOnlyList<string> RegNames => regNames;
        public IReadOnlyList<StackKind> RegKinds => regKinds;
        public IReadOnlyList<VmRegRole> RegRoles => regRoles;

        // fields は .mvm に入れる型のフィールドの置き場所（BytecodeWriter が決める）
        public BytecodeCompiler(MetadataReader md, PEReader pe, CppTypeProvider types,
                                IReadOnlyDictionary<FieldDefinitionHandle, VmField> fields, DebugInfo? debugInfo,
                                MethodDefinitionHandle handle)
        {
            this.debugInfo = debugInfo;
            if (debugInfo != null) sequencePoints = debugInfo.SequencePoints(handle);
            this.handle = handle;
            this.md = md;
            this.pe = pe;
            this.types = types;
            this.fields = fields;
            method = md.GetMethodDefinition(handle);
            signature = method.DecodeSignature(types, null);
            FullName = $"{Naming.FullName(md, method.GetDeclaringType())}::{md.GetString(method.Name)}";
            ReturnKind = signature.ReturnType.IsVoid ? VmValueKind.Void : ToValueKind(signature.ReturnType.Kind);

            // 引数の名前（パラメータ表に名前があれば使う）
            var names = new string[signature.ParameterTypes.Length];
            for (int i = 0; i < names.Length; ++i) names[i] = "a" + i;
            foreach (var ph in method.GetParameters())
            {
                var p = md.GetParameter(ph);
                if (p.SequenceNumber >= 1 && p.SequenceNumber <= names.Length) names[p.SequenceNumber - 1] = md.GetString(p.Name);
            }

            if (signature.Header.IsInstance)
            {
                argKinds.Add(StackKind.Ref);
                regNames.Add("this");
                regKinds.Add(StackKind.Ref);
                regRoles.Add(VmRegRole.Arg);
            }
            for (int i = 0; i < signature.ParameterTypes.Length; ++i)
            {
                argKinds.Add(CheckKind(signature.ParameterTypes[i].Kind, $"引数 {names[i]}"));
                regNames.Add(names[i]);
                regKinds.Add(argKinds[^1]);
                regRoles.Add(VmRegRole.Arg);
            }
        }

        //---------------------------------------------------------------- 全体
        public void Compile()
        {
            var body = pe.GetMethodBody(method.RelativeVirtualAddress);
            if (!body.LocalSignature.IsNil)
            {
                locals = md.GetStandaloneSignature(body.LocalSignature).DecodeLocalSignature(types, null);
            }
            var localNames = debugInfo?.LocalNames(handle) ?? new Dictionary<int, string>();
            for (int i = 0; i < locals.Length; ++i)
            {
                CheckKind(locals[i].Kind, $"ローカル変数 l{i}");
                // C# での名前が PDB にあれば使う（lift など）。無いのはコンパイラが足した変数で、l0 のまま
                if (localNames.TryGetValue(i, out string? localName))
                {
                    regNames.Add(localName);
                    regRoles.Add(VmRegRole.Local);
                }
                else
                {
                    regNames.Add("l" + i);
                    regRoles.Add(VmRegRole.Hidden);
                }
                regKinds.Add(locals[i].Kind);
            }

            var instrs = MethodTranslator.Decode(body.GetILReader());
            var labels = new HashSet<int>();
            foreach (var ins in instrs)
            {
                if (ins.Targets != null) foreach (int t in ins.Targets) labels.Add(t);
            }

            // MethodTranslator.Definition と同じ流れ。ret・br の後ろは、分岐先になっていなければ到達しない
            bool reachable = true;
            foreach (var ins in instrs)
            {
                if (labels.Contains(ins.Offset))
                {
                    if (!reachable)
                    {
                        stack = stateAt.TryGetValue(ins.Offset, out var s) ? new List<StackKind>(s) : new List<StackKind>();
                    }
                    else
                    {
                        Record(ins.Offset);
                    }
                    reachable = true;
                }
                if (!reachable) continue;

                int begin = Code.Count;
                pcAt[ins.Offset] = begin;
                reachable = Translate(ins);
                listing.Add((IlText(ins), ins.Offset, begin, Code.Count));
            }

            // 行番号表: VM 命令を出した IL 命令ごとに C# の位置を調べ、前と変わった所だけ記録する
            SourcePos last = SourcePos.None;
            foreach (var (_, ilOffset, begin, end) in listing)
            {
                if (begin == end) continue; // VM 命令を出していない（nop など）
                var pos = PosAt(ilOffset);
                if (Lines.Count > 0 && pos == last) continue;
                Lines.Add((begin, pos));
                last = pos;
            }

            // 分岐先を、IL の位置から VM の命令の位置に書き換える
            foreach (var (pos, target) in fixups)
            {
                Code[pos] = checked((ushort)pcAt[target]);
            }
            if (Code.Count > ushort.MaxValue) throw new NotSupportedException($"{FullName} は長すぎます（分岐先が 16 ビットに収まらない）");
            if (RegCount > ushort.MaxValue) throw new NotSupportedException($"{FullName} はレジスタが多すぎます");
        }

        //---------------------------------------------------------------- 命令の変換
        // 次の命令に流れるなら true（ret・br の後は false）
        private bool Translate(MethodTranslator.Instr ins)
        {
            switch (ins.Op)
            {
                case ILOpCode.Nop: return true; // 何も出さない

                // 引数・ローカル変数 → スタック（MOV でスタック用のレジスタに写す）
                case ILOpCode.Ldarg_0: LoadArg(0); return true;
                case ILOpCode.Ldarg_1: LoadArg(1); return true;
                case ILOpCode.Ldarg_2: LoadArg(2); return true;
                case ILOpCode.Ldarg_3: LoadArg(3); return true;
                case ILOpCode.Ldarg_s: case ILOpCode.Ldarg: LoadArg((int)ins.I); return true;
                case ILOpCode.Starg_s: case ILOpCode.Starg: StoreArg((int)ins.I); return true;

                case ILOpCode.Ldloc_0: LoadLocal(0); return true;
                case ILOpCode.Ldloc_1: LoadLocal(1); return true;
                case ILOpCode.Ldloc_2: LoadLocal(2); return true;
                case ILOpCode.Ldloc_3: LoadLocal(3); return true;
                case ILOpCode.Ldloc_s: case ILOpCode.Ldloc: LoadLocal((int)ins.I); return true;
                case ILOpCode.Stloc_0: StoreLocal(0); return true;
                case ILOpCode.Stloc_1: StoreLocal(1); return true;
                case ILOpCode.Stloc_2: StoreLocal(2); return true;
                case ILOpCode.Stloc_3: StoreLocal(3); return true;
                case ILOpCode.Stloc_s: case ILOpCode.Stloc: StoreLocal((int)ins.I); return true;

                // 定数
                case ILOpCode.Ldc_i4_m1: LoadInt(-1); return true;
                case ILOpCode.Ldc_i4_0: case ILOpCode.Ldc_i4_1: case ILOpCode.Ldc_i4_2: case ILOpCode.Ldc_i4_3:
                case ILOpCode.Ldc_i4_4: case ILOpCode.Ldc_i4_5: case ILOpCode.Ldc_i4_6: case ILOpCode.Ldc_i4_7:
                case ILOpCode.Ldc_i4_8:
                    LoadInt((int)ins.Op - (int)ILOpCode.Ldc_i4_0); return true;
                case ILOpCode.Ldc_i4_s: case ILOpCode.Ldc_i4: LoadInt((int)ins.I); return true;
                case ILOpCode.Ldc_r4:
                {
                    int d = PushReg(StackKind.R4);
                    EmitI32(VmOp.LdcR4, d, BitConverter.SingleToUInt32Bits((float)ins.R));
                    return true;
                }

                // 算術（スタックの上2つを取り、結果を同じ深さに積む）
                case ILOpCode.Add: Binary(VmOp.AddI4, VmOp.AddR4); return true;
                case ILOpCode.Sub: Binary(VmOp.SubI4, VmOp.SubR4); return true;
                case ILOpCode.Mul: Binary(VmOp.MulI4, VmOp.MulR4); return true;
                case ILOpCode.Div: Binary(VmOp.DivI4, VmOp.DivR4); return true;
                case ILOpCode.Rem: Binary(VmOp.RemI4, VmOp.RemR4); return true;
                case ILOpCode.Neg:
                {
                    var (k, s) = Pop();
                    CheckArith(k);
                    int d = PushReg(k);
                    Emit(k == StackKind.I4 ? VmOp.NegI4 : VmOp.NegR4, d, s);
                    return true;
                }

                // 変換
                case ILOpCode.Conv_i4: Convert(StackKind.I4); return true;
                case ILOpCode.Conv_r4: Convert(StackKind.R4); return true;

                // 戻る・分岐
                case ILOpCode.Ret:
                    if (ReturnKind == VmValueKind.Void)
                    {
                        Emit(VmOp.RetVoid);
                    }
                    else
                    {
                        var (k, s) = Pop();
                        if (ToValueKind(k) != ReturnKind) throw new NotSupportedException($"{FullName}: 戻り値の種類が合いません（{k}）");
                        Emit(VmOp.Ret, s);
                    }
                    return false;
                case ILOpCode.Br: case ILOpCode.Br_s:
                    Record(ins.Targets![0]);
                    Emit(VmOp.Br, 0);                                  // 分岐先は全部出し終えてから書き込む
                    fixups.Add((Code.Count - 1, ins.Targets[0]));
                    return false;

                //======== ここから第二歩（docs/vm-step2.md）

                // スタックの操作
                case ILOpCode.Dup:
                {
                    var (k, s) = Pop();
                    stack.Add(k);              // 元の値はそのまま（同じレジスタ）
                    int d = PushReg(k);        // 1段上にコピーを積む
                    Emit(VmOp.Mov, d, s);
                    return true;
                }
                case ILOpCode.Pop: Pop(); return true;

                // フィールド。オブジェクトの先頭から何バイト目かは BytecodeWriter が決めてある
                case ILOpCode.Ldfld:
                {
                    var f = Field(ins.Token);
                    var (ko, obj) = Pop();
                    if (ko != StackKind.Ref) throw new NotSupportedException($"{FullName}: ldfld の対象がオブジェクトではありません");
                    int d = PushReg(f.Kind);
                    Emit(f.Kind == StackKind.I4 ? VmOp.LdfldI4 : VmOp.LdfldR4, d, obj, f.Offset);
                    return true;
                }
                case ILOpCode.Stfld:
                {
                    var f = Field(ins.Token);
                    var (kv, value) = Pop();
                    var (ko, obj) = Pop();
                    if (ko != StackKind.Ref) throw new NotSupportedException($"{FullName}: stfld の対象がオブジェクトではありません");
                    if (kv != f.Kind) throw new NotSupportedException($"{FullName}: フィールド {f.Name} に違う種類の値を入れています");
                    Emit(f.Kind == StackKind.I4 ? VmOp.StfldI4 : VmOp.StfldR4, value, obj, f.Offset);
                    return true;
                }

                // 比較（結果は int の 0 か 1）
                case ILOpCode.Ceq: Compare(VmOp.CeqI4, VmOp.CeqR4); return true;
                case ILOpCode.Clt: Compare(VmOp.CltI4, VmOp.CltR4); return true;
                case ILOpCode.Cgt: Compare(VmOp.CgtI4, VmOp.CgtR4); return true;
                case ILOpCode.Clt_un: Compare(VmOp.CltUnI4, VmOp.CltUnR4); return true;
                case ILOpCode.Cgt_un: Compare(VmOp.CgtUnI4, VmOp.CgtUnR4); return true;

                // 条件分岐
                case ILOpCode.Brtrue: case ILOpCode.Brtrue_s:
                case ILOpCode.Brfalse: case ILOpCode.Brfalse_s:
                {
                    var (k, s) = Pop();
                    if (k != StackKind.I4) throw new NotSupportedException($"{FullName}: {k} での brtrue / brfalse は VM ではまだ扱えません");
                    bool onTrue = ins.Op is ILOpCode.Brtrue or ILOpCode.Brtrue_s;
                    EmitBranch(onTrue ? VmOp.BrTrue : VmOp.BrFalse, s, ins.Targets![0]);
                    return true;
                }
                case ILOpCode.Beq: case ILOpCode.Beq_s:
                case ILOpCode.Bne_un: case ILOpCode.Bne_un_s:
                case ILOpCode.Blt: case ILOpCode.Blt_s: case ILOpCode.Blt_un: case ILOpCode.Blt_un_s:
                case ILOpCode.Ble: case ILOpCode.Ble_s: case ILOpCode.Ble_un: case ILOpCode.Ble_un_s:
                case ILOpCode.Bgt: case ILOpCode.Bgt_s: case ILOpCode.Bgt_un: case ILOpCode.Bgt_un_s:
                case ILOpCode.Bge: case ILOpCode.Bge_s: case ILOpCode.Bge_un: case ILOpCode.Bge_un_s:
                    CompareBranch(ins);
                    return true;
                case ILOpCode.Switch:
                {
                    var (k, s) = Pop();
                    if (k != StackKind.I4) throw new NotSupportedException($"{FullName}: switch の値が int ではありません");
                    var targets = ins.Targets!;
                    Code.Add((ushort)VmOp.Switch);
                    Code.Add(checked((ushort)s));
                    Code.Add(checked((ushort)targets.Length));
                    foreach (int t in targets)
                    {
                        Record(t);
                        Code.Add(0);
                        fixups.Add((Code.Count - 1, t));
                    }
                    return true; // どれにも当たらなければ次の命令へ進む
                }

                // 呼び出し（今は MathF の関数だけ）
                case ILOpCode.Call:
                    Call(ins.Token);
                    return true;
            }
            throw new NotSupportedException($"{FullName}: IL 命令 {ins.Op}（IL_{ins.Offset:X4}）は VM ではまだ扱えません");
        }

        //---------------------------------------------------------------- 第二歩で足した変換
        private VmField Field(int token)
        {
            var h = MetadataTokens.EntityHandle(token);
            if (h.Kind == HandleKind.FieldDefinition && fields.TryGetValue((FieldDefinitionHandle)h, out var f)) return f;
            throw new NotSupportedException($"{FullName}: .mvm に入れていない型のフィールドは VM ではまだ扱えません");
        }

        // ceq / clt / cgt。結果は int（0 か 1）で、取り出した2つの値の深さに積む
        private void Compare(VmOp opI4, VmOp opR4)
        {
            var (kb, b) = Pop();
            var (ka, a) = Pop();
            if (ka != kb) throw new NotSupportedException($"{FullName}: {ka} と {kb} の比較は VM ではまだ扱えません");
            CheckArith(ka);
            int d = PushReg(StackKind.I4);
            Emit(ka == StackKind.I4 ? opI4 : opR4, d, a, b);
        }

        // beq・blt などの「比べて分岐」は、比較命令 + BRTRUE / BRFALSE の2命令にする。
        // 結果は取り出した2つの値の深さの int レジスタに一時的に置く（分岐先ではもう使わない場所）。
        //
        // 「以上」「以下」は「より小さい」「より大きい」の否定で作る。float では NaN の扱いに注意:
        //   bge a, b（NaN なら分岐しない）    = !(a < b または NaN) = !clt.un
        //   bge.un a, b（NaN でも分岐する）   = !(a < b)            = !clt
        // int では .un は「符号なしで比べる」意味なので、否定の作り方が float と逆になる。
        private void CompareBranch(MethodTranslator.Instr ins)
        {
            var (kb, b) = Pop();
            var (ka, a) = Pop();
            if (ka != kb) throw new NotSupportedException($"{FullName}: {ka} と {kb} の比較は VM ではまだ扱えません");
            CheckArith(ka);
            bool isFloat = ka == StackKind.R4;

            // (比較, 比較が真の時に分岐するか)
            (VmOp I4, VmOp R4, bool OnTrue) plan = ins.Op switch
            {
                ILOpCode.Beq or ILOpCode.Beq_s => (VmOp.CeqI4, VmOp.CeqR4, true),
                ILOpCode.Bne_un or ILOpCode.Bne_un_s => (VmOp.CeqI4, VmOp.CeqR4, false),
                ILOpCode.Blt or ILOpCode.Blt_s => (VmOp.CltI4, VmOp.CltR4, true),
                ILOpCode.Bgt or ILOpCode.Bgt_s => (VmOp.CgtI4, VmOp.CgtR4, true),
                ILOpCode.Blt_un or ILOpCode.Blt_un_s => (VmOp.CltUnI4, VmOp.CltUnR4, true),
                ILOpCode.Bgt_un or ILOpCode.Bgt_un_s => (VmOp.CgtUnI4, VmOp.CgtUnR4, true),
                ILOpCode.Ble or ILOpCode.Ble_s => (VmOp.CgtI4, VmOp.CgtUnR4, false),
                ILOpCode.Bge or ILOpCode.Bge_s => (VmOp.CltI4, VmOp.CltUnR4, false),
                ILOpCode.Ble_un or ILOpCode.Ble_un_s => (VmOp.CgtUnI4, VmOp.CgtR4, false),
                ILOpCode.Bge_un or ILOpCode.Bge_un_s => (VmOp.CltUnI4, VmOp.CltR4, false),
                _ => throw new InvalidOperationException(ins.Op.ToString()),
            };
            int t = StackReg(stack.Count, StackKind.I4);
            Emit(isFloat ? plan.R4 : plan.I4, t, a, b);
            EmitBranch(plan.OnTrue ? VmOp.BrTrue : VmOp.BrFalse, t, ins.Targets![0]);
        }

        private void EmitBranch(VmOp op, int reg, int ilTarget)
        {
            Record(ilTarget);
            Emit(op, reg, 0);
            fixups.Add((Code.Count - 1, ilTarget));
        }

        // .NET の関数のうち、VM の MATHF 命令で計算するもの（MethodTranslator.Intrinsics の float 版と同じ範囲）
        private static readonly Dictionary<string, VmMathF> MathFunctions = new()
        {
            ["System.MathF::Sin"] = VmMathF.Sin, ["System.MathF::Cos"] = VmMathF.Cos, ["System.MathF::Tan"] = VmMathF.Tan,
            ["System.MathF::Sqrt"] = VmMathF.Sqrt, ["System.MathF::Abs"] = VmMathF.Abs,
            ["System.MathF::Floor"] = VmMathF.Floor, ["System.MathF::Ceiling"] = VmMathF.Ceiling,
        };

        private void Call(int token)
        {
            var h = MetadataTokens.EntityHandle(token);
            if (h.Kind == HandleKind.MemberReference)
            {
                var mr = md.GetMemberReference((MemberReferenceHandle)h);
                string parent = mr.Parent.Kind == HandleKind.TypeReference ? Naming.FullName(md, (TypeReferenceHandle)mr.Parent) : "?";
                string key = $"{parent}::{md.GetString(mr.Name)}";
                if (MathFunctions.TryGetValue(key, out var func))
                {
                    var (k, s) = Pop();
                    if (k != StackKind.R4) throw new NotSupportedException($"{FullName}: {key} の引数が float ではありません");
                    int d = PushReg(StackKind.R4);
                    Emit(VmOp.MathF, d, s, (int)func);
                    return;
                }
                throw new NotSupportedException($"{FullName}: {key} の呼び出しは VM ではまだ扱えません");
            }
            throw new NotSupportedException($"{FullName}: 同じアセンブリのメソッドの呼び出し（CALL）は VM ではまだ扱えません");
        }

        private int ArgReg(int index) => index;                    // 引数はレジスタの先頭から
        private int LocalReg(int index) => ArgCount + index;      // ローカル変数は引数の後ろ

        private void LoadArg(int index)
        {
            int d = PushReg(argKinds[index]);
            Emit(VmOp.Mov, d, ArgReg(index));
        }

        private void StoreArg(int index)
        {
            var (k, s) = Pop();
            if (k != argKinds[index]) throw new NotSupportedException($"{FullName}: 引数 {index} に違う種類の値を入れています");
            Emit(VmOp.Mov, ArgReg(index), s);
        }

        private void LoadLocal(int index)
        {
            int d = PushReg(locals[index].Kind);
            Emit(VmOp.Mov, d, LocalReg(index));
        }

        private void StoreLocal(int index)
        {
            var (k, s) = Pop();
            if (k != locals[index].Kind) throw new NotSupportedException($"{FullName}: ローカル変数 {index} に違う種類の値を入れています");
            Emit(VmOp.Mov, LocalReg(index), s);
        }

        private void LoadInt(int value)
        {
            int d = PushReg(StackKind.I4);
            EmitI32(VmOp.LdcI4, d, unchecked((uint)value));
        }

        private void Binary(VmOp opI4, VmOp opR4)
        {
            var (kb, b) = Pop();
            var (ka, a) = Pop();
            if (ka != kb) throw new NotSupportedException($"{FullName}: {ka} と {kb} の演算は VM ではまだ扱えません");
            CheckArith(ka);
            int d = PushReg(ka);
            Emit(ka == StackKind.I4 ? opI4 : opR4, d, a, b);
        }

        private void Convert(StackKind to)
        {
            var (from, s) = Pop();
            int d = PushReg(to);
            if (from == to) return; // 同じ種類への変換は何もしない（深さも種類も同じなので d == s）
            if (to == StackKind.I4 && from == StackKind.R4) Emit(VmOp.ConvI4FromR4, d, s);
            else if (to == StackKind.R4 && from == StackKind.I4) Emit(VmOp.ConvR4FromI4, d, s);
            else throw new NotSupportedException($"{FullName}: {from} から {to} への変換は VM ではまだ扱えません");
        }

        //---------------------------------------------------------------- 評価スタックとレジスタ
        // 深さ × 種類 のレジスタを返す。初めて使う組み合わせなら、後ろに新しいレジスタを足す
        private int StackReg(int depth, StackKind kind)
        {
            if (!stackRegs.TryGetValue((depth, kind), out int reg))
            {
                reg = regNames.Count;
                regNames.Add($"st{depth}_{kind switch { StackKind.R4 => "f4", StackKind.Ref => "o", _ => "i4" }}");
                regKinds.Add(kind);
                regRoles.Add(VmRegRole.Stack);
                stackRegs.Add((depth, kind), reg);
            }
            return reg;
        }

        private int PushReg(StackKind kind)
        {
            int reg = StackReg(stack.Count, kind);
            stack.Add(kind);
            return reg;
        }

        private (StackKind Kind, int Reg) Pop()
        {
            if (stack.Count == 0) throw new InvalidOperationException($"{FullName}: 評価スタックが空です");
            var k = stack[^1];
            stack.RemoveAt(stack.Count - 1);
            return (k, StackReg(stack.Count, k));
        }

        private void Record(int target)
        {
            if (stateAt.TryGetValue(target, out var s))
            {
                if (!s.SequenceEqual(stack)) throw new InvalidOperationException($"{FullName}: IL_{target:X4} で評価スタックの形が合いません");
            }
            else
            {
                stateAt[target] = new List<StackKind>(stack);
            }
        }

        private StackKind CheckKind(StackKind kind, string what)
        {
            if (kind is StackKind.I4 or StackKind.R4) return kind;
            throw new NotSupportedException($"{FullName} の{what}: 今の VM は int と float だけを扱えます（{kind}）");
        }

        // 算術命令は int と float だけ（this などの参照は計算に使えない）
        private void CheckArith(StackKind kind)
        {
            if (kind is not (StackKind.I4 or StackKind.R4)) throw new NotSupportedException($"{FullName}: {kind} の算術は VM ではまだ扱えません");
        }

        private static VmValueKind ToValueKind(StackKind kind) => kind switch
        {
            StackKind.I4 => VmValueKind.I4,
            StackKind.I8 => VmValueKind.I8,
            StackKind.R4 => VmValueKind.R4,
            StackKind.R8 => VmValueKind.R8,
            _ => VmValueKind.Ref,
        };

        //---------------------------------------------------------------- 命令を書く
        private void Emit(VmOp op, params int[] operands)
        {
            if (operands.Length != VmOpInfo.FixedUnits(VmOpInfo.Format(op)) - 1) throw new InvalidOperationException($"{op} のオペランドの数が違います");
            Code.Add((ushort)op);
            foreach (int x in operands) Code.Add(checked((ushort)x));
        }

        // 32 ビットの即値は、下位 16 ビット → 上位 16 ビットの順に置く
        private void EmitI32(VmOp op, int rd, uint value)
        {
            Code.Add((ushort)op);
            Code.Add(checked((ushort)rd));
            Code.Add((ushort)(value & 0xFFFF));
            Code.Add((ushort)(value >> 16));
        }

        //---------------------------------------------------------------- C# の行番号
        // IL の位置を含むシーケンスポイント（その位置より前で一番近いもの）の C# の位置
        private SourcePos PosAt(int ilOffset)
        {
            var pos = SourcePos.None;
            foreach (var (offset, p) in sequencePoints)
            {
                if (offset > ilOffset) break;
                pos = p;
            }
            return pos;
        }

        //---------------------------------------------------------------- 一覧表示（GameContent.mvm.txt）
        // C# の行が変わる所に「── Player.cs:56  y += 0.05f;」のような見出しを入れ、
        // 各行の右端にも C# の位置を出す
        public string Listing()
        {
            var sb = new StringBuilder();
            sb.AppendLine($"{FullName}  引数 {ArgCount}・ローカル {LocalCount}・レジスタ {RegCount}・戻り値 {ReturnKind}・コード {Code.Count} 単位");
            sb.AppendLine("  レジスタ: " + string.Join("  ", regNames.Select((n, i) => $"r{i}={n}")));
            SourcePos? shown = null;
            foreach (var (il, ilOffset, begin, end) in listing)
            {
                var pos = PosAt(ilOffset);
                if (shown != pos)
                {
                    string? source = debugInfo?.SourceLine(pos);
                    sb.AppendLine(pos.HasLine ? $"  ── {pos}  {source}" : "  ── （対応する C# の行なし）");
                    shown = pos;
                }
                if (begin == end)
                {
                    sb.AppendLine($"  {il,-30}|");
                    continue;
                }
                bool first = true;
                for (int pc = begin; pc < end;)
                {
                    string text = Disassemble(Code, pc, out int units);
                    sb.AppendLine($"  {(first ? il : ""),-30}| {pc:X4}  {text,-40} {pos}");
                    pc += units;
                    first = false;
                }
            }
            return sb.ToString();
        }

        public static string Disassemble(IReadOnlyList<ushort> code, int pc, out int units)
        {
            var op = (VmOp)code[pc];
            var format = VmOpInfo.Format(op);
            units = VmOpInfo.Units(code, pc);
            string name = VmOpInfo.Name(op).PadRight(16);
            uint Imm() => (uint)(code[pc + 2] | (code[pc + 3] << 16));
            return format switch
            {
                VmFormat.None => name.TrimEnd(),
                VmFormat.R => $"{name}r{code[pc + 1]}",
                VmFormat.RR => $"{name}r{code[pc + 1]}, r{code[pc + 2]}",
                VmFormat.RRR => $"{name}r{code[pc + 1]}, r{code[pc + 2]}, r{code[pc + 3]}",
                VmFormat.RI32 when op == VmOp.LdcR4 =>
                    $"{name}r{code[pc + 1]}, {BitConverter.UInt32BitsToSingle(Imm()).ToString("R", CultureInfo.InvariantCulture)}f",
                VmFormat.RI32 => $"{name}r{code[pc + 1]}, {unchecked((int)Imm())}",
                VmFormat.Target => $"{name}@{code[pc + 1]:X4}",
                VmFormat.RTarget => $"{name}r{code[pc + 1]}, @{code[pc + 2]:X4}",
                VmFormat.RRK when op == VmOp.MathF => $"{name}r{code[pc + 1]}, r{code[pc + 2]}, {(VmMathF)code[pc + 3]}",
                VmFormat.RRK => $"{name}r{code[pc + 1]}, r{code[pc + 2]}, +{code[pc + 3]}",
                VmFormat.Switch => $"{name}r{code[pc + 1]}, " + string.Join(", ", Enumerable.Range(0, code[pc + 2]).Select(i => $"@{code[pc + 3 + i]:X4}")),
                _ => name,
            };
        }

        // IL 命令の表示（例: ldarg.1、ldc.r4 0.5、br.s IL_000D）
        private string IlText(MethodTranslator.Instr ins) => IlText(md, ins);

        private static string TokenName(MetadataReader md, int token)
        {
            var h = MetadataTokens.EntityHandle(token);
            return h.Kind switch
            {
                HandleKind.FieldDefinition => md.GetString(md.GetFieldDefinition((FieldDefinitionHandle)h).Name),
                HandleKind.MemberReference => md.GetString(md.GetMemberReference((MemberReferenceHandle)h).Name),
                HandleKind.MethodDefinition => md.GetString(md.GetMethodDefinition((MethodDefinitionHandle)h).Name),
                _ => $"0x{token:X8}",
            };
        }

        private static string IlText(MetadataReader md, MethodTranslator.Instr ins)
        {
            string name = ins.Op.ToString().ToLowerInvariant().Replace('_', '.');
            string operand = ins.Op switch
            {
                ILOpCode.Ldc_i4_s or ILOpCode.Ldc_i4 or ILOpCode.Ldarg_s or ILOpCode.Ldarg or ILOpCode.Starg_s or ILOpCode.Starg
                    or ILOpCode.Ldloc_s or ILOpCode.Ldloc or ILOpCode.Stloc_s or ILOpCode.Stloc
                    => " " + ins.I.ToString(CultureInfo.InvariantCulture),
                ILOpCode.Ldc_r4 => " " + ((float)ins.R).ToString("R", CultureInfo.InvariantCulture),
                ILOpCode.Ldfld or ILOpCode.Stfld or ILOpCode.Call => " " + TokenName(md, ins.Token),
                _ when ins.Targets != null => " " + string.Join(", ", ins.Targets.Select(t => $"IL_{t:X4}")),
                _ => "",
            };
            return $"IL_{ins.Offset:X4}  {name}{operand}";
        }
    }
}
