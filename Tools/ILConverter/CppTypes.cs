using System;
using System.Collections.Immutable;
using System.Reflection.Metadata;
using System.Text;

namespace ILConverter
{
    // 評価スタック上の値の種類（ECMA-335 の int32 / int64 / F / O に相当。F は float と double に分ける）
    internal enum StackKind { I4, I8, R4, R8, Ref }

    // C++ での型。Kind はスタックに積んだ時の種類、Pointee は参照型の時の指す先の構造体名
    internal sealed record CppType(string Name, StackKind Kind, string? Pointee = null)
    {
        public static readonly CppType Void = new("void", StackKind.I4);
        public bool IsVoid => Name == "void";
        public bool IsBool => Name == "bool";
    }

    internal static class Naming
    {
        // C++ の識別子に使えない文字を _ に置き換える
        public static string Sanitize(string name)
        {
            var sb = new StringBuilder(name.Length);
            foreach (char c in name)
            {
                sb.Append(char.IsLetterOrDigit(c) || c == '_' ? c : '_');
            }
            if (sb.Length == 0 || char.IsDigit(sb[0])) sb.Insert(0, '_');
            return sb.ToString();
        }

        // 名前空間と入れ子の型をつないだ C++ の構造体名（例: GameContent.Player → GameContent_Player）
        public static string CppTypeName(MetadataReader md, TypeDefinitionHandle handle)
        {
            var td = md.GetTypeDefinition(handle);
            string name = md.GetString(td.Name);
            if (td.IsNested)
            {
                return CppTypeName(md, td.GetDeclaringType()) + "_" + Sanitize(name);
            }
            string ns = md.GetString(td.Namespace);
            return Sanitize(ns.Length > 0 ? ns + "_" + name : name);
        }

        public static string FullName(MetadataReader md, TypeDefinitionHandle handle)
        {
            var td = md.GetTypeDefinition(handle);
            string name = md.GetString(td.Name);
            if (td.IsNested) return FullName(md, td.GetDeclaringType()) + "+" + name;
            string ns = md.GetString(td.Namespace);
            return ns.Length > 0 ? ns + "." + name : name;
        }

        public static string FullName(MetadataReader md, TypeReferenceHandle handle)
        {
            var tr = md.GetTypeReference(handle);
            string ns = md.GetString(tr.Namespace);
            string name = md.GetString(tr.Name);
            return ns.Length > 0 ? ns + "." + name : name;
        }
    }

    // メタデータの型シグネチャを C++ の型に読み替える
    internal sealed class CppTypeProvider : ISignatureTypeProvider<CppType, object?>
    {
        public CppType GetPrimitiveType(PrimitiveTypeCode typeCode) => typeCode switch
        {
            PrimitiveTypeCode.Void => CppType.Void,
            PrimitiveTypeCode.Boolean => new("bool", StackKind.I4),
            PrimitiveTypeCode.Char => new("char16_t", StackKind.I4),
            PrimitiveTypeCode.SByte => new("int8_t", StackKind.I4),
            PrimitiveTypeCode.Byte => new("uint8_t", StackKind.I4),
            PrimitiveTypeCode.Int16 => new("int16_t", StackKind.I4),
            PrimitiveTypeCode.UInt16 => new("uint16_t", StackKind.I4),
            PrimitiveTypeCode.Int32 => new("int32_t", StackKind.I4),
            PrimitiveTypeCode.UInt32 => new("uint32_t", StackKind.I4),
            PrimitiveTypeCode.Int64 => new("int64_t", StackKind.I8),
            PrimitiveTypeCode.UInt64 => new("uint64_t", StackKind.I8),
            PrimitiveTypeCode.Single => new("float", StackKind.R4),
            PrimitiveTypeCode.Double => new("double", StackKind.R8),
            PrimitiveTypeCode.IntPtr => new("intptr_t", StackKind.I8),
            PrimitiveTypeCode.UIntPtr => new("uintptr_t", StackKind.I8),
            _ => throw new NotSupportedException($"型 {typeCode} はまだ変換できません"),
        };

        public CppType GetTypeFromDefinition(MetadataReader reader, TypeDefinitionHandle handle, byte rawTypeKind)
        {
            var td = reader.GetTypeDefinition(handle);
            if (IsEnum(reader, td)) return EnumUnderlyingType(reader, td);

            string name = Naming.CppTypeName(reader, handle);
            if (rawTypeKind == (byte)SignatureTypeKind.ValueType)
            {
                throw new NotSupportedException($"構造体 {name} はまだ変換できません");
            }
            return new(name + "*", StackKind.Ref, name);
        }

        public CppType GetTypeFromReference(MetadataReader reader, TypeReferenceHandle handle, byte rawTypeKind)
        {
            throw new NotSupportedException($"外部の型 {Naming.FullName(reader, handle)} はまだ変換できません");
        }

        public CppType GetTypeFromSpecification(MetadataReader reader, object? genericContext, TypeSpecificationHandle handle, byte rawTypeKind)
            => throw new NotSupportedException("ジェネリック型はまだ変換できません");
        public CppType GetSZArrayType(CppType elementType) => throw new NotSupportedException("配列はまだ変換できません");
        public CppType GetArrayType(CppType elementType, ArrayShape shape) => throw new NotSupportedException("配列はまだ変換できません");
        public CppType GetByReferenceType(CppType elementType) => throw new NotSupportedException("ref 引数はまだ変換できません");
        public CppType GetPointerType(CppType elementType) => throw new NotSupportedException("ポインタはまだ変換できません");
        public CppType GetPinnedType(CppType elementType) => throw new NotSupportedException("pinned はまだ変換できません");
        public CppType GetGenericInstantiation(CppType genericType, ImmutableArray<CppType> typeArguments) => throw new NotSupportedException("ジェネリック型はまだ変換できません");
        public CppType GetGenericMethodParameter(object? genericContext, int index) => throw new NotSupportedException("ジェネリックメソッドはまだ変換できません");
        public CppType GetGenericTypeParameter(object? genericContext, int index) => throw new NotSupportedException("ジェネリック型はまだ変換できません");
        public CppType GetFunctionPointerType(MethodSignature<CppType> signature) => throw new NotSupportedException("関数ポインタはまだ変換できません");
        public CppType GetModifiedType(CppType modifier, CppType unmodifiedType, bool isRequired) => unmodifiedType;
        public CppType GetTypeFromSerializedName(string name) => throw new NotSupportedException();

        private static bool IsEnum(MetadataReader reader, TypeDefinition td)
        {
            if (td.BaseType.Kind != HandleKind.TypeReference) return false;
            return Naming.FullName(reader, (TypeReferenceHandle)td.BaseType) == "System.Enum";
        }

        // enum は中身の整数型（value__ フィールドの型）として扱う
        private CppType EnumUnderlyingType(MetadataReader reader, TypeDefinition td)
        {
            foreach (var fh in td.GetFields())
            {
                var field = reader.GetFieldDefinition(fh);
                if (reader.GetString(field.Name) == "value__") return field.DecodeSignature(this, null);
            }
            return new("int32_t", StackKind.I4);
        }
    }
}
