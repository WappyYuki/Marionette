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
    // 1つのメソッドの IL を C++ の関数に変換する。
    //
    // 評価スタックは「深さ × 種類」ごとの変数（st0_f4 など）で表す。IL では分岐の合流点で
    // スタックの深さと種類が必ず一致するので、どの経路から来ても同じ変数を指すことになる。
    // 分岐は goto とラベル（IL_xxxx）にそのまま置き換える。
    internal sealed class MethodTranslator
    {
        private readonly MetadataReader md;
        private readonly PEReader pe;
        private readonly CppTypeProvider types;
        private readonly MethodDefinitionHandle handle;
        private readonly MethodDefinition method;
        private readonly string ownerType;

        private readonly MethodSignature<CppType> signature;
        private readonly string[] paramNames;
        private ImmutableArray<CppType> locals = ImmutableArray<CppType>.Empty;

        private readonly List<string> body = new();
        private readonly SortedSet<string> stackVars = new(StringComparer.Ordinal);
        private List<StackKind> stack = new();
        private readonly Dictionary<int, List<StackKind>> stateAt = new();

        public MethodTranslator(MetadataReader md, PEReader pe, CppTypeProvider types, MethodDefinitionHandle handle, string ownerType)
        {
            this.md = md;
            this.pe = pe;
            this.types = types;
            this.handle = handle;
            this.ownerType = ownerType;
            method = md.GetMethodDefinition(handle);
            signature = method.DecodeSignature(types, null);

            paramNames = new string[signature.ParameterTypes.Length];
            for (int i = 0; i < paramNames.Length; ++i) paramNames[i] = "a" + i;
            foreach (var ph in method.GetParameters())
            {
                var p = md.GetParameter(ph);
                if (p.SequenceNumber >= 1 && p.SequenceNumber <= paramNames.Length)
                {
                    paramNames[p.SequenceNumber - 1] = "a_" + Naming.Sanitize(md.GetString(p.Name));
                }
            }
        }

        public bool IsStatic => !signature.Header.IsInstance;
        public string CppName => CppMethodName(md, method);

        public static string CppMethodName(MetadataReader md, MethodDefinition m)
        {
            string name = md.GetString(m.Name);
            return name switch
            {
                ".ctor" => "_ctor",
                _ => Naming.Sanitize(name),
            };
        }

        // 構造体の中に書く宣言
        public string Declaration()
        {
            return $"{(IsStatic ? "static " : "")}{signature.ReturnType.Name} {CppName}({ParamList()});";
        }

        // .cpp に書く定義
        public string Definition()
        {
            var bodyBlock = pe.GetMethodBody(method.RelativeVirtualAddress);
            if (!bodyBlock.LocalSignature.IsNil)
            {
                var sig = md.GetStandaloneSignature(bodyBlock.LocalSignature);
                locals = sig.DecodeLocalSignature(types, null);
            }

            var instrs = Decode(bodyBlock.GetILReader());
            var labels = new HashSet<int>();
            foreach (var ins in instrs)
            {
                if (ins.Targets != null) foreach (int t in ins.Targets) labels.Add(t);
            }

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
                    body.Add($"IL_{ins.Offset:X4}:;");
                    reachable = true;
                }
                if (!reachable) continue; // 到達しない命令

                reachable = Translate(ins);
            }

            var sb = new StringBuilder();
            sb.AppendLine($"// {Naming.FullName(md, method.GetDeclaringType())}::{md.GetString(method.Name)}");
            sb.AppendLine($"{signature.ReturnType.Name} {ownerType}::{CppName}({ParamList()})");
            sb.AppendLine("{");
            for (int i = 0; i < locals.Length; ++i)
            {
                sb.AppendLine($"    {locals[i].Name} l{i} = {{}};");
            }
            foreach (string v in stackVars)
            {
                sb.AppendLine($"    {StackVarType(v)} {v} = {{}};");
            }
            foreach (string line in body)
            {
                sb.AppendLine(line.EndsWith(":;", StringComparison.Ordinal) ? line : "    " + line);
            }
            sb.AppendLine("}");
            return sb.ToString();
        }

        private string ParamList()
        {
            return string.Join(", ", signature.ParameterTypes.Select((t, i) => $"{t.Name} {paramNames[i]}"));
        }

        //---------------------------------------------------------------- 命令の読み取り
        // BytecodeCompiler（VM 用の出力）も同じ読み取り結果を使う
        internal sealed record Instr(int Offset, ILOpCode Op, long I, double R, int Token, int[]? Targets);

        internal static List<Instr> Decode(BlobReader il)
        {
            var list = new List<Instr>();
            while (il.RemainingBytes > 0)
            {
                int offset = il.Offset;
                byte b = il.ReadByte();
                var op = b == 0xFE ? (ILOpCode)(0xFE00 | il.ReadByte()) : (ILOpCode)b;
                switch (op)
                {
                    case ILOpCode.Br_s: case ILOpCode.Brfalse_s: case ILOpCode.Brtrue_s:
                    case ILOpCode.Beq_s: case ILOpCode.Bge_s: case ILOpCode.Bgt_s: case ILOpCode.Ble_s: case ILOpCode.Blt_s:
                    case ILOpCode.Bne_un_s: case ILOpCode.Bge_un_s: case ILOpCode.Bgt_un_s: case ILOpCode.Ble_un_s: case ILOpCode.Blt_un_s:
                    {
                        int rel = il.ReadSByte();
                        list.Add(new(offset, op, 0, 0, 0, new[] { il.Offset + rel }));
                        break;
                    }
                    case ILOpCode.Br: case ILOpCode.Brfalse: case ILOpCode.Brtrue:
                    case ILOpCode.Beq: case ILOpCode.Bge: case ILOpCode.Bgt: case ILOpCode.Ble: case ILOpCode.Blt:
                    case ILOpCode.Bne_un: case ILOpCode.Bge_un: case ILOpCode.Bgt_un: case ILOpCode.Ble_un: case ILOpCode.Blt_un:
                    {
                        int rel = il.ReadInt32();
                        list.Add(new(offset, op, 0, 0, 0, new[] { il.Offset + rel }));
                        break;
                    }
                    case ILOpCode.Switch:
                    {
                        int n = (int)il.ReadUInt32();
                        var rels = new int[n];
                        for (int i = 0; i < n; ++i) rels[i] = il.ReadInt32();
                        int end = il.Offset;
                        list.Add(new(offset, op, 0, 0, 0, rels.Select(r => end + r).ToArray()));
                        break;
                    }
                    case ILOpCode.Ldc_i4_s: list.Add(new(offset, op, il.ReadSByte(), 0, 0, null)); break;
                    case ILOpCode.Ldc_i4: list.Add(new(offset, op, il.ReadInt32(), 0, 0, null)); break;
                    case ILOpCode.Ldc_i8: list.Add(new(offset, op, il.ReadInt64(), 0, 0, null)); break;
                    case ILOpCode.Ldc_r4: list.Add(new(offset, op, 0, il.ReadSingle(), 0, null)); break;
                    case ILOpCode.Ldc_r8: list.Add(new(offset, op, 0, il.ReadDouble(), 0, null)); break;
                    case ILOpCode.Ldarg_s: case ILOpCode.Starg_s: case ILOpCode.Ldloc_s: case ILOpCode.Stloc_s:
                        list.Add(new(offset, op, il.ReadByte(), 0, 0, null)); break;
                    case ILOpCode.Ldarg: case ILOpCode.Starg: case ILOpCode.Ldloc: case ILOpCode.Stloc:
                        list.Add(new(offset, op, il.ReadUInt16(), 0, 0, null)); break;
                    case ILOpCode.Call: case ILOpCode.Callvirt: case ILOpCode.Ldfld: case ILOpCode.Stfld:
                        list.Add(new(offset, op, 0, 0, il.ReadInt32(), null)); break;
                    case ILOpCode.Nop:
                    case ILOpCode.Ldarg_0: case ILOpCode.Ldarg_1: case ILOpCode.Ldarg_2: case ILOpCode.Ldarg_3:
                    case ILOpCode.Ldloc_0: case ILOpCode.Ldloc_1: case ILOpCode.Ldloc_2: case ILOpCode.Ldloc_3:
                    case ILOpCode.Stloc_0: case ILOpCode.Stloc_1: case ILOpCode.Stloc_2: case ILOpCode.Stloc_3:
                    case ILOpCode.Ldc_i4_m1: case ILOpCode.Ldc_i4_0: case ILOpCode.Ldc_i4_1: case ILOpCode.Ldc_i4_2:
                    case ILOpCode.Ldc_i4_3: case ILOpCode.Ldc_i4_4: case ILOpCode.Ldc_i4_5: case ILOpCode.Ldc_i4_6:
                    case ILOpCode.Ldc_i4_7: case ILOpCode.Ldc_i4_8:
                    case ILOpCode.Dup: case ILOpCode.Pop: case ILOpCode.Ret:
                    case ILOpCode.Add: case ILOpCode.Sub: case ILOpCode.Mul: case ILOpCode.Div: case ILOpCode.Div_un:
                    case ILOpCode.Rem: case ILOpCode.Rem_un: case ILOpCode.And: case ILOpCode.Or: case ILOpCode.Xor:
                    case ILOpCode.Shl: case ILOpCode.Shr: case ILOpCode.Shr_un: case ILOpCode.Neg: case ILOpCode.Not:
                    case ILOpCode.Conv_i1: case ILOpCode.Conv_i2: case ILOpCode.Conv_i4: case ILOpCode.Conv_i8:
                    case ILOpCode.Conv_u1: case ILOpCode.Conv_u2: case ILOpCode.Conv_u4: case ILOpCode.Conv_u8:
                    case ILOpCode.Conv_r4: case ILOpCode.Conv_r8: case ILOpCode.Conv_r_un:
                    case ILOpCode.Ceq: case ILOpCode.Cgt: case ILOpCode.Cgt_un: case ILOpCode.Clt: case ILOpCode.Clt_un:
                        list.Add(new(offset, op, 0, 0, 0, null)); break;
                    default:
                        throw new NotSupportedException($"IL 命令 {op}（IL_{offset:X4}）はまだ変換できません");
                }
            }
            return list;
        }

        //---------------------------------------------------------------- スタック
        private static string Suffix(StackKind k) => k switch
        {
            StackKind.I4 => "i4", StackKind.I8 => "i8", StackKind.R4 => "f4", StackKind.R8 => "f8", _ => "o",
        };

        private static string StackVarType(string name) => name[(name.LastIndexOf('_') + 1)..] switch
        {
            "i4" => "int32_t", "i8" => "int64_t", "f4" => "float", "f8" => "double", _ => "void*",
        };

        private static string CppTypeOf(StackKind k) => k switch
        {
            StackKind.I4 => "int32_t", StackKind.I8 => "int64_t", StackKind.R4 => "float", StackKind.R8 => "double", _ => "void*",
        };

        private string VarName(int depth, StackKind k)
        {
            string name = $"st{depth}_{Suffix(k)}";
            stackVars.Add(name);
            return name;
        }

        private void Push(StackKind kind, string expr)
        {
            string v = VarName(stack.Count, kind);
            body.Add($"{v} = {expr};");
            stack.Add(kind);
        }

        private (StackKind Kind, string Var) Pop()
        {
            if (stack.Count == 0) throw new InvalidOperationException("評価スタックが空です");
            var k = stack[^1];
            stack.RemoveAt(stack.Count - 1);
            return (k, VarName(stack.Count, k));
        }

        private void Record(int target)
        {
            if (stateAt.TryGetValue(target, out var s))
            {
                if (!s.SequenceEqual(stack)) throw new InvalidOperationException($"IL_{target:X4} で評価スタックの形が合いません");
            }
            else
            {
                stateAt[target] = new List<StackKind>(stack);
            }
        }

        // スタックの値を、指定した C++ の型の値として読む
        private static string As(StackKind kind, string v, CppType type)
        {
            if (type.IsBool) return kind == StackKind.Ref ? $"({v} != nullptr)" : $"({v} != 0)";
            if (type.Kind == StackKind.Ref) return $"static_cast<{type.Name}>({v})";
            return $"static_cast<{type.Name}>({v})";
        }

        // C++ の型の値を、スタックに積む形に直す
        private static string ToStack(CppType type, string expr)
        {
            if (type.Kind == StackKind.Ref) return $"static_cast<void*>({expr})";
            return $"static_cast<{CppTypeOf(type.Kind)}>({expr})";
        }

        private static string FloatLiteral(double value, bool single)
        {
            if (double.IsNaN(value)) return single ? "std::numeric_limits<float>::quiet_NaN()" : "std::numeric_limits<double>::quiet_NaN()";
            if (double.IsInfinity(value))
            {
                string inf = single ? "std::numeric_limits<float>::infinity()" : "std::numeric_limits<double>::infinity()";
                return value < 0 ? "-" + inf : inf;
            }
            string s = single ? ((float)value).ToString("R", CultureInfo.InvariantCulture)
                              : value.ToString("R", CultureInfo.InvariantCulture);
            if (!s.Contains('.') && !s.Contains('E')) s += ".0";
            return single ? s + "f" : s;
        }

        //---------------------------------------------------------------- 命令の変換
        // 次の命令に流れるなら true（ret・br などの後は false）
        private bool Translate(Instr ins)
        {
            switch (ins.Op)
            {
                case ILOpCode.Nop: return true;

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

                case ILOpCode.Ldc_i4_m1: Push(StackKind.I4, "-1"); return true;
                case ILOpCode.Ldc_i4_0: case ILOpCode.Ldc_i4_1: case ILOpCode.Ldc_i4_2: case ILOpCode.Ldc_i4_3:
                case ILOpCode.Ldc_i4_4: case ILOpCode.Ldc_i4_5: case ILOpCode.Ldc_i4_6: case ILOpCode.Ldc_i4_7:
                case ILOpCode.Ldc_i4_8:
                    Push(StackKind.I4, ((int)ins.Op - (int)ILOpCode.Ldc_i4_0).ToString(CultureInfo.InvariantCulture)); return true;
                case ILOpCode.Ldc_i4_s: case ILOpCode.Ldc_i4:
                    Push(StackKind.I4, ins.I == int.MinValue ? "INT32_MIN" : ins.I.ToString(CultureInfo.InvariantCulture)); return true;
                case ILOpCode.Ldc_i8:
                    Push(StackKind.I8, ins.I == long.MinValue ? "INT64_MIN" : $"INT64_C({ins.I.ToString(CultureInfo.InvariantCulture)})"); return true;
                case ILOpCode.Ldc_r4: Push(StackKind.R4, FloatLiteral(ins.R, true)); return true;
                case ILOpCode.Ldc_r8: Push(StackKind.R8, FloatLiteral(ins.R, false)); return true;

                case ILOpCode.Dup:
                {
                    var (k, v) = Pop();
                    stack.Add(k);
                    Push(k, v);
                    return true;
                }
                case ILOpCode.Pop: Pop(); return true;

                case ILOpCode.Ret:
                    if (signature.ReturnType.IsVoid) body.Add("return;");
                    else { var (k, v) = Pop(); body.Add($"return {As(k, v, signature.ReturnType)};"); }
                    return false;

                case ILOpCode.Add: Arith("+"); return true;
                case ILOpCode.Sub: Arith("-"); return true;
                case ILOpCode.Mul: Arith("*"); return true;
                case ILOpCode.Div: Arith("/"); return true;
                case ILOpCode.Div_un: IntUnsigned("/"); return true;
                case ILOpCode.Rem: Rem(); return true;
                case ILOpCode.Rem_un: IntUnsigned("%"); return true;
                case ILOpCode.And: Bitwise("&"); return true;
                case ILOpCode.Or: Bitwise("|"); return true;
                case ILOpCode.Xor: Bitwise("^"); return true;
                case ILOpCode.Shl: Shift(false, false); return true;
                case ILOpCode.Shr: Shift(true, false); return true;
                case ILOpCode.Shr_un: Shift(true, true); return true;
                case ILOpCode.Neg:
                {
                    var (k, v) = Pop();
                    Push(k, k switch
                    {
                        StackKind.I4 => $"static_cast<int32_t>(0u - static_cast<uint32_t>({v}))",
                        StackKind.I8 => $"static_cast<int64_t>(0ull - static_cast<uint64_t>({v}))",
                        _ => $"-{v}",
                    });
                    return true;
                }
                case ILOpCode.Not:
                {
                    var (k, v) = Pop();
                    Push(k, $"~{v}");
                    return true;
                }

                case ILOpCode.Conv_i1: Conv(StackKind.I4, "int8_t"); return true;
                case ILOpCode.Conv_i2: Conv(StackKind.I4, "int16_t"); return true;
                case ILOpCode.Conv_i4: Conv(StackKind.I4, "int32_t"); return true;
                case ILOpCode.Conv_u1: Conv(StackKind.I4, "uint8_t"); return true;
                case ILOpCode.Conv_u2: Conv(StackKind.I4, "uint16_t"); return true;
                case ILOpCode.Conv_u4: Conv(StackKind.I4, "uint32_t"); return true;
                case ILOpCode.Conv_i8: Conv(StackKind.I8, "int64_t"); return true;
                case ILOpCode.Conv_u8: Conv(StackKind.I8, "uint64_t"); return true;
                case ILOpCode.Conv_r4: Conv(StackKind.R4, "float"); return true;
                case ILOpCode.Conv_r8: Conv(StackKind.R8, "double"); return true;
                case ILOpCode.Conv_r_un:
                {
                    var (k, v) = Pop();
                    string u = k == StackKind.I8 ? "uint64_t" : "uint32_t";
                    Push(StackKind.R8, $"static_cast<double>(static_cast<{u}>({v}))");
                    return true;
                }

                case ILOpCode.Ceq: Compare("==", false); return true;
                case ILOpCode.Cgt: Compare(">", false); return true;
                case ILOpCode.Cgt_un: Compare(">", true); return true;
                case ILOpCode.Clt: Compare("<", false); return true;
                case ILOpCode.Clt_un: Compare("<", true); return true;

                case ILOpCode.Br: case ILOpCode.Br_s:
                    Record(ins.Targets![0]);
                    body.Add($"goto IL_{ins.Targets[0]:X4};");
                    return false;
                case ILOpCode.Brtrue: case ILOpCode.Brtrue_s:
                case ILOpCode.Brfalse: case ILOpCode.Brfalse_s:
                {
                    var (k, v) = Pop();
                    bool isTrue = ins.Op is ILOpCode.Brtrue or ILOpCode.Brtrue_s;
                    string zero = k == StackKind.Ref ? "nullptr" : "0";
                    Record(ins.Targets![0]);
                    body.Add($"if ({v} {(isTrue ? "!=" : "==")} {zero}) goto IL_{ins.Targets[0]:X4};");
                    return true;
                }
                case ILOpCode.Beq: case ILOpCode.Beq_s: Branch(ins, "==", false); return true;
                case ILOpCode.Bne_un: case ILOpCode.Bne_un_s: Branch(ins, "!=", true); return true;
                case ILOpCode.Bge: case ILOpCode.Bge_s: Branch(ins, ">=", false); return true;
                case ILOpCode.Bgt: case ILOpCode.Bgt_s: Branch(ins, ">", false); return true;
                case ILOpCode.Ble: case ILOpCode.Ble_s: Branch(ins, "<=", false); return true;
                case ILOpCode.Blt: case ILOpCode.Blt_s: Branch(ins, "<", false); return true;
                case ILOpCode.Bge_un: case ILOpCode.Bge_un_s: Branch(ins, ">=", true); return true;
                case ILOpCode.Bgt_un: case ILOpCode.Bgt_un_s: Branch(ins, ">", true); return true;
                case ILOpCode.Ble_un: case ILOpCode.Ble_un_s: Branch(ins, "<=", true); return true;
                case ILOpCode.Blt_un: case ILOpCode.Blt_un_s: Branch(ins, "<", true); return true;
                case ILOpCode.Switch:
                {
                    var (_, v) = Pop();
                    var targets = ins.Targets!;
                    foreach (int t in targets) Record(t);
                    var sb = new StringBuilder($"switch ({v}) {{");
                    for (int i = 0; i < targets.Length; ++i) sb.Append($" case {i}: goto IL_{targets[i]:X4};");
                    sb.Append(" default: break; }");
                    body.Add(sb.ToString());
                    return true;
                }

                case ILOpCode.Ldfld:
                {
                    var (owner, name, type) = Field(ins.Token);
                    var (_, obj) = Pop();
                    Push(type.Kind, ToStack(type, $"static_cast<{owner}*>({obj})->{name}"));
                    return true;
                }
                case ILOpCode.Stfld:
                {
                    var (owner, name, type) = Field(ins.Token);
                    var (k, value) = Pop();
                    var (_, obj) = Pop();
                    body.Add($"static_cast<{owner}*>({obj})->{name} = {As(k, value, type)};");
                    return true;
                }

                case ILOpCode.Call: case ILOpCode.Callvirt:
                    Call(ins.Token);
                    return true;
            }
            throw new NotSupportedException($"IL 命令 {ins.Op} はまだ変換できません");
        }

        private void LoadArg(int index)
        {
            if (!IsStatic)
            {
                if (index == 0) { Push(StackKind.Ref, "static_cast<void*>(this)"); return; }
                index -= 1;
            }
            var t = signature.ParameterTypes[index];
            Push(t.Kind, ToStack(t, paramNames[index]));
        }

        private void StoreArg(int index)
        {
            if (!IsStatic)
            {
                if (index == 0) throw new NotSupportedException("this への代入はまだ変換できません");
                index -= 1;
            }
            var (k, v) = Pop();
            body.Add($"{paramNames[index]} = {As(k, v, signature.ParameterTypes[index])};");
        }

        private void LoadLocal(int index)
        {
            var t = locals[index];
            Push(t.Kind, ToStack(t, $"l{index}"));
        }

        private void StoreLocal(int index)
        {
            var (k, v) = Pop();
            body.Add($"l{index} = {As(k, v, locals[index])};");
        }

        // 2つの値の種類をそろえる（float と double が混ざった時は double）
        private static (StackKind Kind, string A, string B) Unify(StackKind ka, string a, StackKind kb, string b)
        {
            if (ka == kb) return (ka, a, b);
            bool fa = ka is StackKind.R4 or StackKind.R8, fb = kb is StackKind.R4 or StackKind.R8;
            if (fa && fb) return (StackKind.R8, $"static_cast<double>({a})", $"static_cast<double>({b})");
            if (ka == StackKind.I8 || kb == StackKind.I8) return (StackKind.I8, $"static_cast<int64_t>({a})", $"static_cast<int64_t>({b})");
            throw new NotSupportedException($"{ka} と {kb} の演算はまだ変換できません");
        }

        private void Arith(string op)
        {
            var (kb, b) = Pop();
            var (ka, a) = Pop();
            var (k, x, y) = Unify(ka, a, kb, b);
            // 整数の + - * は C++ の符号付きオーバーフロー（未定義動作）を避け、符号なしで計算して折り返す
            if (op != "/" && k == StackKind.I4) Push(k, $"static_cast<int32_t>(static_cast<uint32_t>({x}) {op} static_cast<uint32_t>({y}))");
            else if (op != "/" && k == StackKind.I8) Push(k, $"static_cast<int64_t>(static_cast<uint64_t>({x}) {op} static_cast<uint64_t>({y}))");
            else Push(k, $"{x} {op} {y}");
        }

        private void Rem()
        {
            var (kb, b) = Pop();
            var (ka, a) = Pop();
            var (k, x, y) = Unify(ka, a, kb, b);
            Push(k, k switch
            {
                StackKind.R4 => $"std::fmod({x}, {y})",
                StackKind.R8 => $"std::fmod({x}, {y})",
                _ => $"{x} % {y}",
            });
        }

        private void IntUnsigned(string op)
        {
            var (kb, b) = Pop();
            var (ka, a) = Pop();
            var (k, x, y) = Unify(ka, a, kb, b);
            string u = k == StackKind.I8 ? "uint64_t" : "uint32_t";
            Push(k, $"static_cast<{CppTypeOf(k)}>(static_cast<{u}>({x}) {op} static_cast<{u}>({y}))");
        }

        private void Bitwise(string op)
        {
            var (kb, b) = Pop();
            var (ka, a) = Pop();
            var (k, x, y) = Unify(ka, a, kb, b);
            Push(k, $"{x} {op} {y}");
        }

        private void Shift(bool right, bool unsigned)
        {
            var (_, amount) = Pop();
            var (k, v) = Pop();
            string mask = k == StackKind.I8 ? "63" : "31";
            string u = k == StackKind.I8 ? "uint64_t" : "uint32_t";
            if (!right) Push(k, $"static_cast<{CppTypeOf(k)}>(static_cast<{u}>({v}) << ({amount} & {mask}))");
            else if (unsigned) Push(k, $"static_cast<{CppTypeOf(k)}>(static_cast<{u}>({v}) >> ({amount} & {mask}))");
            else Push(k, $"{v} >> ({amount} & {mask})");
        }

        private void Conv(StackKind result, string cppType)
        {
            var (_, v) = Pop();
            Push(result, $"static_cast<{CppTypeOf(result)}>(static_cast<{cppType}>({v}))");
        }

        // 比較式。unordered が true の時、整数は符号なしで、浮動小数点は「NaN を含む時も真」で比べる
        private static string CompareExpr(string op, bool unordered, StackKind ka, string a, StackKind kb, string b)
        {
            var (k, x, y) = Unify(ka, a, kb, b);
            bool isFloat = k is StackKind.R4 or StackKind.R8;
            if (!unordered || op == "!=") return $"{x} {op} {y}";
            if (isFloat)
            {
                string inverse = op switch { "<" => ">=", "<=" => ">", ">" => "<=", ">=" => "<", _ => op };
                return $"!({x} {inverse} {y})";
            }
            if (k == StackKind.Ref) return $"{x} {op} {y}";
            string u = k == StackKind.I8 ? "uint64_t" : "uint32_t";
            return $"static_cast<{u}>({x}) {op} static_cast<{u}>({y})";
        }

        private void Compare(string op, bool unordered)
        {
            var (kb, b) = Pop();
            var (ka, a) = Pop();
            Push(StackKind.I4, $"({CompareExpr(op, unordered, ka, a, kb, b)}) ? 1 : 0");
        }

        private void Branch(Instr ins, string op, bool unordered)
        {
            var (kb, b) = Pop();
            var (ka, a) = Pop();
            Record(ins.Targets![0]);
            body.Add($"if ({CompareExpr(op, unordered, ka, a, kb, b)}) goto IL_{ins.Targets[0]:X4};");
        }

        private (string Owner, string Name, CppType Type) Field(int token)
        {
            var h = MetadataTokens.EntityHandle(token);
            if (h.Kind != HandleKind.FieldDefinition) throw new NotSupportedException("外部の型のフィールドはまだ変換できません");
            var f = md.GetFieldDefinition((FieldDefinitionHandle)h);
            if ((f.Attributes & System.Reflection.FieldAttributes.Static) != 0) throw new NotSupportedException("static フィールドはまだ変換できません");
            return (Naming.CppTypeName(md, f.GetDeclaringType()), Naming.Sanitize(md.GetString(f.Name)), f.DecodeSignature(types, null));
        }

        // .NET の関数のうち、C の数学関数に置き換えられるもの
        private static readonly Dictionary<string, string> Intrinsics = new()
        {
            ["System.MathF::Sin"] = "sinf", ["System.MathF::Cos"] = "cosf", ["System.MathF::Tan"] = "tanf",
            ["System.MathF::Sqrt"] = "sqrtf", ["System.MathF::Abs"] = "fabsf", ["System.MathF::Pow"] = "powf",
            ["System.MathF::Atan2"] = "atan2f", ["System.MathF::Floor"] = "floorf", ["System.MathF::Ceiling"] = "ceilf",
            ["System.Math::Sin"] = "sin", ["System.Math::Cos"] = "cos", ["System.Math::Tan"] = "tan",
            ["System.Math::Sqrt"] = "sqrt", ["System.Math::Pow"] = "pow", ["System.Math::Atan2"] = "atan2",
            ["System.Math::Floor"] = "floor", ["System.Math::Ceiling"] = "ceil",
        };

        private void Call(int token)
        {
            var h = MetadataTokens.EntityHandle(token);
            if (h.Kind == HandleKind.MethodDefinition)
            {
                var target = md.GetMethodDefinition((MethodDefinitionHandle)h);
                var sig = target.DecodeSignature(types, null);
                var args = PopArgs(sig.ParameterTypes);
                string owner = Naming.CppTypeName(md, target.GetDeclaringType());
                string name = CppMethodName(md, target);
                string callee = sig.Header.IsInstance ? $"static_cast<{owner}*>({Pop().Var})->{name}" : $"{owner}::{name}";
                EmitCall(sig.ReturnType, $"{callee}({string.Join(", ", args)})");
                return;
            }
            if (h.Kind == HandleKind.MemberReference)
            {
                var mr = md.GetMemberReference((MemberReferenceHandle)h);
                string parent = mr.Parent.Kind == HandleKind.TypeReference ? Naming.FullName(md, (TypeReferenceHandle)mr.Parent) : "?";
                string key = $"{parent}::{md.GetString(mr.Name)}";
                if (key == "System.Object::.ctor")
                {
                    Pop(); // this。基底の object には初期化する物がない
                    return;
                }
                if (Intrinsics.TryGetValue(key, out string? cfunc))
                {
                    var sig = mr.DecodeMethodSignature(types, null);
                    var args = PopArgs(sig.ParameterTypes);
                    EmitCall(sig.ReturnType, $"{cfunc}({string.Join(", ", args)})");
                    return;
                }
                throw new NotSupportedException($"{key} の呼び出しはまだ変換できません");
            }
            throw new NotSupportedException($"{h.Kind} の呼び出しはまだ変換できません");
        }

        private List<string> PopArgs(ImmutableArray<CppType> parameterTypes)
        {
            var args = new string[parameterTypes.Length];
            for (int i = parameterTypes.Length - 1; i >= 0; --i)
            {
                var (k, v) = Pop();
                args[i] = As(k, v, parameterTypes[i]);
            }
            return args.ToList();
        }

        private void EmitCall(CppType returnType, string call)
        {
            if (returnType.IsVoid) body.Add(call + ";");
            else Push(returnType.Kind, ToStack(returnType, call));
        }
    }
}
