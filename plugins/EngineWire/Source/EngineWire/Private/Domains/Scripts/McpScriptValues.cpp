#include "Domains/Scripts/McpScript.h"

namespace McpScript
{
namespace ScriptValueParts
{
const TCHAR* const Operators[] = {TEXT("=="), TEXT("!="), TEXT("<"), TEXT("<="), TEXT(">"), TEXT(">="),
                                  TEXT("+"),  TEXT("-"),  TEXT("*"), TEXT("/"), TEXT("%")};

// Equal by value: numbers by number, arrays and objects member by member.
bool Same(const TSharedPtr<FJsonValue>& A, const TSharedPtr<FJsonValue>& B)
{
    if (A == B) // one value bound twice: equal without walking it
    {
        return true;
    }
    const EJson TypeA = A.IsValid() ? A->Type : EJson::Null;
    const EJson TypeB = B.IsValid() ? B->Type : EJson::Null;
    if (TypeA != TypeB)
    {
        return false;
    }
    switch (TypeA)
    {
    case EJson::Number: return A->AsNumber() == B->AsNumber();
    case EJson::String: return A->AsString().Equals(B->AsString(), ESearchCase::CaseSensitive);
    case EJson::Boolean: return A->AsBool() == B->AsBool();
    case EJson::Array:
    {
        const TArray<TSharedPtr<FJsonValue>>& ItemsA = A->AsArray();
        const TArray<TSharedPtr<FJsonValue>>& ItemsB = B->AsArray();
        for (int32 Index = 0; ItemsA.Num() == ItemsB.Num() && Index < ItemsA.Num(); ++Index)
        {
            if (!Same(ItemsA[Index], ItemsB[Index]))
            {
                return false;
            }
        }
        return ItemsA.Num() == ItemsB.Num();
    }
    case EJson::Object:
    {
        const auto& FieldsA = A->AsObject()->Values; // keyed by FString before 5.8, a shared string from 5.8
        const auto& FieldsB = B->AsObject()->Values;
        for (const auto& Field : FieldsA)
        {
            const TSharedPtr<FJsonValue>* Other = FieldsB.Find(Field.Key);
            if (!Other || !Same(Field.Value, *Other))
            {
                return false;
            }
        }
        return FieldsA.Num() == FieldsB.Num();
    }
    default: return true; // both null
    }
}

// A value as text, for + with a string: whole numbers without a decimal point (Crate_3, not Crate_3.0).
FString Text(const TSharedPtr<FJsonValue>& Value)
{
    if (!Value.IsValid() || Value->Type == EJson::Null)
    {
        return TEXT("null");
    }
    if (Value->Type == EJson::Number)
    {
        const double Number = Value->AsNumber();
        return FMath::Abs(Number) < 1e15 && Number == FMath::RoundToDouble(Number)
            ? FString::Printf(TEXT("%lld"), static_cast<long long>(Number)) : FString::SanitizeFloat(Number);
    }
    return Value->Type == EJson::Boolean ? FString(Value->AsBool() ? TEXT("true") : TEXT("false")) : Value->AsString();
}

TSharedPtr<FJsonValue> ReadPath(const FString& Path, const FNames& Names, FString& OutError)
{
    TArray<FString> Parts;
    Path.ParseIntoArray(Parts, TEXT("."));
    const TSharedPtr<FJsonValue>* Root = Parts.Num() > 0 ? Named(Names, Parts[0]) : nullptr;
    if (!Root)
    {
        OutError = FString::Printf(TEXT("%s is not bound."), *Path);
        return nullptr;
    }
    TSharedPtr<FJsonValue> At = *Root;
    TSharedPtr<FJsonObject> Outer; // the object At was read from
    for (int32 Step = 1; Step < Parts.Num(); ++Step)
    {
        const FString& Part = Parts[Step];
        TSharedPtr<FJsonValue> Next;
        if (At.IsValid() && At->Type == EJson::Array && Part.IsNumeric())
        {
            const TArray<TSharedPtr<FJsonValue>>& Items = At->AsArray();
            const int32 Index = FCString::Atoi(*Part);
            Next = Items.IsValidIndex(Index) ? Items[Index] : nullptr;
        }
        else if (At.IsValid() && At->Type == EJson::Object)
        {
            // Wherever its contract puts a field: one a capability does not declare is folded under details, and one it
            // comes to declare moves out of there. A path that names either place finds the other.
            const TSharedPtr<FJsonObject> Own = At->AsObject();
            const TSharedPtr<FJsonObject>* Folded = nullptr;
            Next = Own->TryGetField(Part);
            if (!Next.IsValid() && Own->TryGetObjectField(TEXT("details"), Folded)) Next = (*Folded)->TryGetField(Part);
            if (!Next.IsValid() && Outer.IsValid() && Parts[Step - 1] == TEXT("details")) Next = Outer->TryGetField(Part);
            if (!Next.IsValid() && Part == TEXT("details") && Step + 1 < Parts.Num()) Next = At;
            Outer = Own;
        }
        if (!Next.IsValid())
        {
            TArray<FString> Fields;
            if (At.IsValid() && At->Type == EJson::Object)
            {
                // What details folds is read by its own name too, so it is named here.
                const TSharedPtr<FJsonObject>* Folded = nullptr;
                for (const auto& Field : At->AsObject()->Values) Fields.Emplace(*Field.Key);
                if (At->AsObject()->TryGetObjectField(TEXT("details"), Folded))
                    for (const auto& Field : (*Folded)->Values) Fields.AddUnique(FString(*Field.Key));
                Fields.Sort();
            }
            OutError = FString::Printf(TEXT("%s has no %s%s"), *FString::Join(TArray<FString>(Parts.GetData(), Step), TEXT(".")), *Part,
                                       Fields.Num() > 0 ? *FString::Printf(TEXT("; it has: %s."), *FString::Join(Fields, TEXT(", ")))
                                       : At.IsValid() && At->Type == EJson::Array
                                           ? *FString::Printf(TEXT(" (a list of %d)."), At->AsArray().Num()) : TEXT("."));
            return nullptr;
        }
        At = Next;
    }
    return At;
}
} // namespace ScriptValueParts

bool HeadIs(const McpGraphCode::FSExpr& Form, const TCHAR* Word)
{
    using McpGraphCode::FSExpr;
    return Form.Type == FSExpr::EType::List && Form.Items.Num() > 0 && Form.Items[0].Type == FSExpr::EType::Symbol &&
           Form.Items[0].Text.Equals(Word, ESearchCase::CaseSensitive);
}

bool IsCall(const McpGraphCode::FSExpr& Form)
{
    using McpGraphCode::FSExpr;
    if (Form.Type != FSExpr::EType::List || Form.Items.Num() == 0 || Form.Items[0].Type != FSExpr::EType::Symbol)
    {
        return false;
    }
    const FString& Head = Form.Items[0].Text;
    return Head.Contains(TEXT(".")) && !Head.StartsWith(TEXT(".")) && !Head.StartsWith(TEXT(":")) && !Head.Contains(TEXT("|"));
}

bool IsOperator(const McpGraphCode::FSExpr& Form)
{
    for (const TCHAR* Op : ScriptValueParts::Operators)
    {
        if (HeadIs(Form, Op))
        {
            return true;
        }
    }
    return false;
}

bool EvalAtom(const McpGraphCode::FSExpr& Expr, const FNames& Names, TSharedPtr<FJsonValue>& Out, FString& OutError)
{
    using McpGraphCode::FSExpr;
    switch (Expr.Type)
    {
    case FSExpr::EType::String: Out = MakeShared<FJsonValueString>(Expr.Text); return true;
    case FSExpr::EType::Int:
    case FSExpr::EType::Float: Out = MakeShared<FJsonValueNumber>(FCString::Atod(*Expr.Text)); return true;
    case FSExpr::EType::Bool: Out = MakeShared<FJsonValueBoolean>(Expr.bTrue); return true;
    case FSExpr::EType::Symbol:
        if (Expr.Text == TEXT("null"))
        {
            Out = MakeShared<FJsonValueNull>();
            return true;
        }
        Out = ScriptValueParts::ReadPath(Expr.Text, Names, OutError);
        return Out.IsValid();
    default:
        OutError = TEXT("a value is a literal, null, a name or a path into one.");
        return false;
    }
}

TSharedPtr<FJsonValue> Apply(const FString& Op, const TSharedPtr<FJsonValue>& A, const TSharedPtr<FJsonValue>& B)
{
    using namespace ScriptValueParts;
    if (Op == TEXT("==") || Op == TEXT("!="))
    {
        return MakeShared<FJsonValueBoolean>(Same(A, B) == (Op == TEXT("==")));
    }
    const bool bText = (A.IsValid() && A->Type == EJson::String) || (B.IsValid() && B->Type == EJson::String);
    if (Op == TEXT("+") && bText)
    {
        return MakeShared<FJsonValueString>(Text(A) + Text(B));
    }
    // Two lists join into one, in order: what two reads found goes to one loop or one call.
    if (Op == TEXT("+") && A.IsValid() && B.IsValid() && A->Type == EJson::Array && B->Type == EJson::Array)
    {
        TArray<TSharedPtr<FJsonValue>> Joined = A->AsArray();
        Joined.Append(B->AsArray());
        return MakeShared<FJsonValueArray>(Joined);
    }
    double X = 0.0;
    double Y = 0.0;
    if (!A.IsValid() || !B.IsValid() || A->Type != EJson::Number || B->Type != EJson::Number || !A->TryGetNumber(X) || !B->TryGetNumber(Y))
    {
        return nullptr;
    }
    if (Op == TEXT("<")) return MakeShared<FJsonValueBoolean>(X < Y);
    if (Op == TEXT("<=")) return MakeShared<FJsonValueBoolean>(X <= Y);
    if (Op == TEXT(">")) return MakeShared<FJsonValueBoolean>(X > Y);
    if (Op == TEXT(">=")) return MakeShared<FJsonValueBoolean>(X >= Y);
    if (Op == TEXT("+")) return MakeShared<FJsonValueNumber>(X + Y);
    if (Op == TEXT("-")) return MakeShared<FJsonValueNumber>(X - Y);
    if (Op == TEXT("*")) return MakeShared<FJsonValueNumber>(X * Y);
    if (Y == 0.0) return nullptr;
    return MakeShared<FJsonValueNumber>(Op == TEXT("%") ? X - Y * FMath::FloorToDouble(X / Y) : X / Y);
}

bool IsTrue(const TSharedPtr<FJsonValue>& Value)
{
    if (!Value.IsValid())
    {
        return false;
    }
    switch (Value->Type)
    {
    case EJson::Boolean: return Value->AsBool();
    case EJson::Number: return Value->AsNumber() != 0.0;
    case EJson::String: return !Value->AsString().IsEmpty();
    case EJson::Array: return Value->AsArray().Num() > 0;
    case EJson::Object: return Value->AsObject()->Values.Num() > 0;
    default: return false;
    }
}
// Held here, beside the values it measures, to keep the runner under its line cap.
int64 FRunner::SizeOf(const TSharedPtr<FJsonValue>& Value)
{
    if (const int64* Known = Sizes.Find(Value))
    {
        return *Known;
    }
    const EJson Type = Value.IsValid() ? Value->Type : EJson::Null;
    int64 Nodes = Type == EJson::String ? 1 + Value->AsString().Len() / 16 : 1;
    if (Type == EJson::Array)
    {
        for (const TSharedPtr<FJsonValue>& Item : Value->AsArray())
        {
            Nodes += SizeOf(Item);
        }
    }
    else if (Type == EJson::Object)
    {
        for (const auto& Field : Value->AsObject()->Values)
        {
            Nodes += SizeOf(Field.Value);
        }
    }
    if (Type == EJson::Array || Type == EJson::Object)
    {
        Sizes.Add(Value, Nodes);
    }
    return Nodes;
}

} // namespace McpScript
