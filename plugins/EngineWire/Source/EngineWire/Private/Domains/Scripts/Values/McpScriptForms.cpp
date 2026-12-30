// Copyright (c) 2025 EngineWire Contributors
//
// What a script (McpScript.h) means where it is written as other languages of its kind have it: (map (lambda (item) ...) list), a (let
// name value form ...) whose forms use the name, and a field asked for by a neighbouring name.

#include "Domains/Scripts/Values/McpScriptForms.h"

namespace McpScript
{
namespace ScriptFormParts
{
bool Mentions(const McpGraphCode::FSExpr& Form, const FString& Name)
{
    using McpGraphCode::FSExpr;
    return Form.Type == FSExpr::EType::List ? Form.Items.ContainsByPredicate([&Name](const FSExpr& Each) { return Mentions(Each, Name); })
                                            : Form.Type == FSExpr::EType::Symbol && (Form.Text == Name || Form.Text.StartsWith(Name + TEXT("."), ESearchCase::CaseSensitive));
}

// (lambda (item) stmt ... value), or (fn item stmt ... value): the name it gives what it is called with; null for another form.
const McpGraphCode::FSExpr* TakesOne(const McpGraphCode::FSExpr& Form)
{
    if ((!HeadIs(Form, TEXT("lambda")) && !HeadIs(Form, TEXT("fn"))) || Form.Items.Num() < 3)
    {
        return nullptr;
    }
    const McpGraphCode::FSExpr& Takes = Form.Items[1];
    return Takes.Type != McpGraphCode::FSExpr::EType::List ? &Takes : Takes.Items.Num() == 1 ? &Takes.Items[0] : nullptr;
}
} // namespace ScriptFormParts

bool IsPlainName(const McpGraphCode::FSExpr& Item)
{
    return Item.Type == McpGraphCode::FSExpr::EType::Symbol && !Item.Text.IsEmpty() && !Item.Text.Contains(TEXT(".")) &&
           !Item.Text.StartsWith(TEXT(":")) && Item.Text != TEXT("null");
}

bool IsNothing(const FString& Word)
{
    return Word.Equals(TEXT("null"), ESearchCase::IgnoreCase) || Word.Equals(TEXT("none"), ESearchCase::IgnoreCase) || Word.Equals(TEXT("nil"), ESearchCase::IgnoreCase);
}

bool GivesNone(const McpGraphCode::FSExpr& Form)
{
    return HeadIs(Form, TEXT("let")) || HeadIs(Form, TEXT("for")) || HeadIs(Form, TEXT("expect")) || HeadIs(Form, TEXT("return")) || HeadIs(Form, TEXT("wait"));
}

FOver Over(const McpGraphCode::FSExpr& Form)
{
    FOver Out;
    for (int32 At = 1; Form.Items.Num() == 3 && At < 3 && !Out.Item; ++At)
    {
        Out = {ScriptFormParts::TakesOne(Form.Items[At]), &Form.Items[3 - At], &Form.Items[At].Items, 2};
    }
    if (!Out.Item && Form.Items.Num() > 3)
    {
        Out = {&Form.Items[1], &Form.Items[2], &Form.Items, 3};
    }
    return Out.Item && IsPlainName(*Out.Item) ? Out : FOver();
}

bool IsScoped(const McpGraphCode::FSExpr& Let)
{
    for (int32 At = 3; At < Let.Items.Num() && !GivesNone(Let.Items[2]) && Let.Tag != FileBlock; ++At)
    {
        if (ScriptFormParts::Mentions(Let.Items[At], Let.Items[1].Text)) return true;
    }
    return false;
}

int32 FirstSideEnds(const McpGraphCode::FSExpr& If)
{
    using McpGraphCode::FSExpr;
    const TArray<FSExpr>& Items = If.Items;
    const int32 Last = Items.Num() - 1;
    if (HeadIs(Items.Last(), TEXT("else")))
    {
        return Last;
    }
    const auto PastLets = [&Items](int32 From, int32 To)
    {
        while (From < To && HeadIs(Items[From], TEXT("let")))
        {
            ++From;
        }
        return From;
    };
    const int32 First = PastLets(2, Last - 1), Ends = First + 1;
    if (Ends > Last || (First > 2 && HeadIs(Items[First], TEXT("let"))))
    {
        return 0;
    }
    // Steps between a and b are b's where they are lets, and where a is plain: that can be no step.
    return PastLets(Ends, Last) == Last || (Items[First].Type != FSExpr::EType::List && Items[Ends].Type == FSExpr::EType::List) ? Ends : 0;
}

TSharedPtr<FJsonValue> FieldAlike(const FJsonObject& Object, const FString& Name)
{
    const auto Bare = [](const FString& Each) { return Each.Replace(TEXT("_"), TEXT("")).ToLower(); };
    const FString Asked = Bare(Name);
    for (const auto& Field : Object.Values)
    {
        if (Bare(FString(*Field.Key)) == Asked) return Field.Value;
    }
    const bool bPath = Asked == TEXT("path") || Asked == TEXT("packagepath") || Asked == TEXT("packagename") || Asked == TEXT("objectpath");
    return bPath ? Object.TryGetField(TEXT("assetPath")) : Asked == TEXT("name") ? Object.TryGetField(TEXT("assetName")) : nullptr;
}
} // namespace McpScript
