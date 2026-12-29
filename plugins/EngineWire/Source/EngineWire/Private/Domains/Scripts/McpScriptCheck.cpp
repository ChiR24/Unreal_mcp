#include "Domains/BlueprintGraph/Code/McpGraphCodeEmit.h"
#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"
#include "Domains/Scripts/McpScript.h"
#include "Domains/Scripts/Values/McpScriptForms.h"

#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"
#include "MCP/Execute/McpNativeGatewayCanonicalRecords.h"
#include "MCP/Gateway/McpNativeGatewayCapabilityStore.h"
#include "MCP/Gateway/McpNativeGatewayFolding.h"

namespace McpScript
{
namespace ScriptCheckParts
{
const TCHAR* const Expressions = TEXT("a call (capability.id :param value ...), (not a), (and a b), (or a b), (if cond a b), "
                                      "a comparison (== a b) or (< a b), arithmetic (+ a b) (+ joins text and lists too), (range n), (list ...), (nth list i), (nth list i instead), (nth row \"a field\"), (len list), (contains text part), (split text by), (join list by), (round n), abs, floor, ceil, sqrt, min, max and sum, (map item list stmt ... value), (filter item list stmt ... cond), (try value instead), "
                                      "(obj :key value ...), (value).field.0, a literal or a name");

// How that list writes one word, "(contains text part)"; empty for one it lacks.
FString WrittenAs(const FString& Head)
{
    const FString All = Expressions;
    FString Own;
    for (int32 At = 0; (At = All.Find(TEXT("(") + Head + TEXT(" "), ESearchCase::CaseSensitive, ESearchDir::FromStart, At)) != INDEX_NONE; ++At)
    {
        Own += (Own.IsEmpty() ? TEXT("") : TEXT(" or ")) + All.Mid(At, All.Find(TEXT(")"), ESearchCase::CaseSensitive, ESearchDir::FromStart, At) - At + 1);
    }
    return Own;
}

bool IsKey(const McpGraphCode::FSExpr& Item)
{
    return Item.Type == McpGraphCode::FSExpr::EType::Symbol && Item.Text.StartsWith(TEXT(":")) && Item.Text.Len() > 1;
}

struct FChecker
{
    const TSet<FString>& Allowed;
    FString& Error;
    FString& Code;
    FString Said; // every text checked so far, a line each: what the steps before a write of code name

    bool Fail(int32 Line, const TCHAR* InCode, const FString& Message)
    {
        Code = InCode;
        Error = FString::Printf(TEXT("Line %s: %s"), *LineOf(Line), *Message);
        return false;
    }

    // Statements up to To, what they bind theirs alone; bValue: the last is a value, as in (map ...), (let ...) and a side of an (if ...).
    bool Stmts(const TArray<McpGraphCode::FSExpr>& Body, int32 From, int32 To, TSet<FString> Bound, bool bValue = false)
    {
        for (int32 At = From; At < To; ++At)
        {
            if (!(bValue && At == To - 1 ? Expr(Body[At], Bound) : Stmt(Body[At], Bound))) return false;
        }
        return true;
    }

    bool Name(const McpGraphCode::FSExpr& Symbol, const TSet<FString>& Bound)
    {
        FString Root = Symbol.Text;
        Symbol.Text.Split(TEXT("."), &Root, nullptr);
        if (IsNothing(Symbol.Text) || Bound.Contains(Root))
        {
            return true;
        }
        if (IsKey(Symbol))
        {
            return Fail(Symbol.Line, TEXT("SCRIPT_INVALID"),
                        FString::Printf(TEXT("%s names a parameter: it goes before its value in a call or (obj ...)."), *Symbol.Text));
        }
        TArray<FString> Known = Bound.Array();
        Known.Sort();
        return Fail(Symbol.Line, TEXT("SCRIPT_UNBOUND_NAME"), FString::Printf(TEXT("%s is not bound here; bound: %s."), *(Root.IsEmpty() ? Symbol.Text : Root),
                    Known.Num() > 0 ? *FString::Join(Known, TEXT(", ")) : TEXT("nothing yet")));
    }

    // (let name value), (let name step ... value) and (let name value form ...); bValue: the last form gives the value of it all.
    bool Let(const McpGraphCode::FSExpr& Form, TSet<FString>& Bound, bool bValue)
    {
        const bool bScoped = IsScoped(Form);
        if (Form.Items.Num() < 3 || !IsPlainName(Form.Items[1]) || (Form.Items.Num() > 3 && !bScoped && !GivesNone(Form.Items[2]) && Form.Tag != FileBlock))
        {
            return Fail(Form.Line, TEXT("SCRIPT_INVALID"), TEXT("(let name expr) binds one plain name (no dots) to one value; what that takes first goes before it, (let name (let a ...) ... value)."));
        }
        if (!(bScoped ? Expr(Form.Items[2], Bound) : Stmts(Form.Items, 2, Form.Items.Num(), Bound, true))) return false;
        Bound.Add(Form.Items[1].Text);
        return !bScoped || Stmts(Form.Items, 3, Form.Items.Num(), Bound, bValue);
    }

    // (map ...), (filter ...) and (for ...): the item, and what the forms bind, bound there only; bValue: the last of them is a value.
    bool Goes(const McpGraphCode::FSExpr& Form, TSet<FString> Bound, bool bValue)
    {
        const FOver To = Over(Form);
        if (!To.Item)
        {
            return Fail(Form.Line, TEXT("SCRIPT_INVALID"), !bValue ? TEXT("(for item list stmt ...) goes over a list with a plain name and a statement.")
                : TEXT("(map item list stmt ... value) takes a plain name, a list and, last, the value to make of each item; (filter item list stmt ... cond) the condition an item is kept by."));
        }
        if (!Expr(*To.List, Bound)) return false;
        Bound.Add(To.Item->Text);
        return Stmts(*To.Body, To.From, To.Body->Num(), Bound, bValue);
    }

    bool CallForm(const McpGraphCode::FSExpr& Form, const TSet<FString>& Bound);
    bool Expr(const McpGraphCode::FSExpr& Form, const TSet<FString>& Bound);
    bool Stmt(const McpGraphCode::FSExpr& Form, TSet<FString>& Bound);
};

bool FChecker::CallForm(const McpGraphCode::FSExpr& Form, const TSet<FString>& Bound)
{
    const FString& Head = Form.Items[0].Text;
    const FString Id = ResolveCapability(Head);
    const FMcpCapabilityRecord* Record = Id.IsEmpty() ? nullptr : FMcpCanonicalRecordIndex::Get().FindById(Id);
    if (!Record) return Fail(Form.Line, TEXT("UNKNOWN_CAPABILITY"), UnknownCapability(Head));
    const int32 Before = Said.Len();
    const TSharedPtr<FJsonObject> Properties = McpHandlerUtils::GetObjectFieldOrNull(Record->InputSchema, TEXT("properties"));
    const int32 Chosen = Form.Items.IndexOfByPredicate([Record](const McpGraphCode::FSExpr& Each) { return IsKey(Each) && Each.Text.Mid(1) == Record->DispatchBySelector; });
    const TSharedPtr<FJsonObject> Pinned = MakeShared<FJsonObject>(); // by an old name: blueprint.find_functions is info "functions"
    McpApplyFoldedPins(*Record, FPaths::GetExtension(Head), Pinned);
    const FString Variant = Chosen > 0 && Chosen + 1 < Form.Items.Num() ? Form.Items[Chosen + 1].Text : GetJsonStringField(Pinned, Record->DispatchBySelector);
    TSet<FString> Given, Sent;
    for (const McpGraphCode::FSExpr& Each : Form.Items) if (IsKey(Each)) Given.Add(Each.Text.Mid(1));
    const TSharedPtr<FJsonObject> Values = MakeShared<FJsonObject>();
    for (int32 At = 1; At < Form.Items.Num(); At += 2)
    {
        const McpGraphCode::FSExpr& Key = Form.Items[At];
        if (!IsKey(Key) || At + 1 >= Form.Items.Num())
        {
            return Fail(Key.Line, TEXT("SCRIPT_INVALID"), FString::Printf(TEXT("(%s :param value ...) takes :param and value pairs."), *Head));
        }
        const FString Param = McpNameTaken(*Record, Key.Text.Mid(1), Form.Items[At + 1].Type == McpGraphCode::FSExpr::EType::String ? Form.Items[At + 1].Text : FString(), Given, Variant);
        if (Param == TEXT("action") || Param == TEXT("subAction") || !Properties.IsValid() || !Properties->HasField(Param))
        {
            return Fail(Key.Line, TEXT("UNDECLARED_PARAMETER"), FString::Printf(TEXT("%s takes no parameter %s; it takes: %s."), *Id, *Param,
                        *FString::Join(ParamNames(&Properties), TEXT(", "))));
        }
        if (Sent.Contains(Param)) return Fail(Key.Line, TEXT("SCRIPT_INVALID"), FString::Printf(TEXT("%s is given twice."), *Key.Text));
        Sent.Add(Param);
        if (!Expr(Form.Items[At + 1], Bound)) return false;
        // A literal as it stands: replace false asks for nothing. A value worked out as the script runs may ask, so it does: a name the
        // script gave one too, though it be none.
        TSharedPtr<FJsonValue> Value;
        FString Unknown;
        const bool bNamed = Form.Items[At + 1].Type == McpGraphCode::FSExpr::EType::Symbol && Bound.Contains(Form.Items[At + 1].Text), bStands = !bNamed && EvalAtom(Form.Items[At + 1], FNames(), Value, Unknown);
        if (Unknown = bStands ? WrongChoice(*Record, Param, Value) : FString(); !Unknown.IsEmpty()) return Fail(Key.Line, TEXT("INVALID_PARAMETER_VALUE"), Id + TEXT(": ") + Unknown.TrimEnd());
        Values->SetField(Param, bStands ? Value : MakeShared<FJsonValueBoolean>(true));
    }
    FString StepCode;
    FString Why = StepRefusal(Id, Values, Allowed, StepCode);
    if (Why.IsEmpty() && Id == TEXT("blueprint.write_graph_from_code") && Values->HasTypedField<EJson::String>(TEXT("code")))
    {
        Why = McpGraphCode::Write::RefusedAsWritten(Values->GetStringField(TEXT("code")), GetJsonStringField(Values, TEXT("blueprintPath")), Said.Left(Before), StepCode);
        Why = Why.IsEmpty() ? Why : Id + TEXT(": ") + Why;
    }
    if (!Why.IsEmpty()) return Fail(Form.Line, *StepCode, Why);
    const FString Lacks = Lacking(*Record, Values, Pinned);
    if (!Lacks.IsEmpty()) return Fail(Form.Line, TEXT("MISSING_REQUIRED_PARAMETER"), Lacks);
    return true;
}

bool FChecker::Expr(const McpGraphCode::FSExpr& Form, const TSet<FString>& Bound)
{
    using McpGraphCode::FSExpr;
    if (Form.Type == FSExpr::EType::Symbol)
    {
        return Name(Form, Bound);
    }
    if (Form.Type != FSExpr::EType::List)
    {
        Said += Form.Type == FSExpr::EType::String ? Form.Text + TEXT("\n") : FString(); // a literal
        return true;
    }
    if (IsCall(Form))
    {
        return CallForm(Form, Bound);
    }
    if (HeadIs(Form, TEXT("let")))
    {
        TSet<FString> Inner = Bound;
        return Let(Form, Inner, true);
    }
    // A (for ...) where a value is wanted gives one for each item, as (map ...) does.
    if (HeadIs(Form, TEXT("map")) || HeadIs(Form, TEXT("filter")) || HeadIs(Form, TEXT("for"))) return Goes(Form, Bound, true);
    const int32 Args = Form.Items.Num() - 1;
    // Stmt takes the statement (if ...); in a value's place it is (if cond a b), both values checked though one is evaluated. Steps go
    // before a and, in (else step ... b), before b; without (else ...) those after a are b's, where a is plain and can be no
    // step itself: (if c (one) (two) 0) may mean (two) for either side.
    if (HeadIs(Form, TEXT("if")))
    {
        const bool bElse = HeadIs(Form.Items.Last(), TEXT("else"));
        const TArray<FSExpr>& Other = bElse ? Form.Items.Last().Items : Form.Items;
        const bool bTold = bElse || Args == 3 || (Args > 3 && Form.Items[2].Type != FSExpr::EType::List && Form.Items[3].Type == FSExpr::EType::List);
        if (Args < 3 || Other.Num() < 2 || !bTold)
        {
            return Fail(Form.Line, TEXT("SCRIPT_INVALID"), TEXT("(if cond a b) used as a value needs both values: a when cond is true, b when it is not. With steps before them it is (if cond step ... a (else step ... b))."));
        }
        return Expr(Form.Items[1], Bound) && Stmts(Form.Items, 2, bElse ? Args : 3, Bound, true) && Stmts(Other, bElse ? 1 : 3, Other.Num(), Bound, true);
    }
    const bool bObj = HeadIs(Form, TEXT("obj"));
    const FIntPoint Figure = FigureArgs(Form);
    const bool bShape = HeadIs(Form, TEXT("not")) || HeadIs(Form, TEXT("len")) ? Args == 1
                      : (HeadIs(Form, TEXT("and")) || HeadIs(Form, TEXT("or")) || IsOperator(Form))
                          ? Args == 2 || (Args > 2 && McpGraphCode::Emit::TakesMany(*Form.Items[0].Text)) || (Args == 1 && (HeadIs(Form, TEXT("+")) || HeadIs(Form, TEXT("-"))))
                      : HeadIs(Form, TEXT("contains")) || HeadIs(Form, TEXT("split")) ? Args == 2
                      : HeadIs(Form, TEXT("nth")) || HeadIs(Form, TEXT("get")) ? (Args == 2 || Args == 3) : HeadIs(Form, TEXT("range")) ? (Args > 0 && Args < 4) : HeadIs(Form, TEXT("try")) ? Args > 0
                      : bObj ? Args % 2 == 0 : Figure.Y > 0 ? Args >= Figure.X && Args <= Figure.Y
                      : HeadIs(Form, TEXT("list")) || IsPathOff(Form);
    if (!bShape)
    {
        const FString Head = Form.Items.Num() > 0 && Form.Items[0].Type == FSExpr::EType::Symbol ? Form.Items[0].Text : FString(TEXT("()"));
        return Fail(Form.Line, TEXT("SCRIPT_INVALID"), GivesNone(Form)
            ? FString::Printf(TEXT("(%s ...) is a statement and gives no value. Write it before the value and the value after it, as in (filter a list (let r (try (some.call) (obj :value 0))) r.value), or read the field straight off the call: (some.call).value."), *Head)
            : !WrittenAs(Head).IsEmpty() ? FString::Printf(TEXT("(%s ...) was given %d argument(s); it is written %s."), *Head, Args, *WrittenAs(Head))
            : FString::Printf(TEXT("(%s ...) is not an expression with %d argument(s); an expression is %s."), *Head, Args, Expressions));
    }
    for (int32 At = 1; At < Form.Items.Num(); ++At)
    {
        const bool bKey = bObj && At % 2 == 1;
        if (bKey ? !IsKey(Form.Items[At]) : !Expr(Form.Items[At], Bound))
        {
            return bKey ? Fail(Form.Line, TEXT("SCRIPT_INVALID"), TEXT("(obj :key value ...) takes :key and value pairs.")) : false;
        }
    }
    return true;
}

bool FChecker::Stmt(const McpGraphCode::FSExpr& Form, TSet<FString>& Bound)
{
    using McpGraphCode::FSExpr;
    if (HeadIs(Form, TEXT("let")) || HeadIs(Form, TEXT("for"))) return HeadIs(Form, TEXT("let")) ? Let(Form, Bound, false) : Goes(Form, Bound, false);
    if (HeadIs(Form, TEXT("if")))
    {
        const bool bElse = Form.Items.Num() > 3 && HeadIs(Form.Items.Last(), TEXT("else"));
        // Two calls and no (else ...) are one or the other in every Lisp, and here in a value's place; run as statements it is both or
        // none, which a script that meant the first is not told: it goes on with half its work undone.
        const auto Acts = [](const FSExpr& Each) { return IsCall(Each) || HeadIs(Each, TEXT("try")); };
        const bool bEither = Form.Items.Num() == 4 && Acts(Form.Items[2]) && Acts(Form.Items[3]);
        if (bEither || Form.Items.Num() < 3 || HeadIs(Form.Items[2], TEXT("else")))
        {
            return Fail(Form.Line, TEXT("SCRIPT_INVALID"), bEither ? TEXT("(if cond a b) with two calls does not say whether b is the other choice. Write (if cond a (else b)) to run one of them, or (if cond a b (else)) to run both when cond is true.")
                                                                   : TEXT("(if cond stmt ... (else stmt ...)) needs a condition and a statement."));
        }
        const TArray<FSExpr>& Other = Form.Items.Last().Items;
        return Expr(Form.Items[1], Bound) && Stmts(Form.Items, 2, Form.Items.Num() - (bElse ? 1 : 0), Bound) && (!bElse || Stmts(Other, 1, Other.Num(), Bound));
    }
    if (HeadIs(Form, TEXT("expect")))
    {
        TSharedPtr<McpPratt::FNode> Root;
        FString Why;
        if (Form.Items.Num() != 2)
        {
            return Fail(Form.Line, TEXT("SCRIPT_INVALID"), TEXT("(expect \"assertion\") takes one assertion text, in execute's expect language."));
        }
        // Text made while running ((+ c.label " on Floor")) is parsed when it runs.
        if (Form.Items[1].Type != FSExpr::EType::String)
        {
            return Expr(Form.Items[1], Bound);
        }
        return McpPratt::Parse(Form.Items[1].Text, Root, Why) ||
               Fail(Form.Line, TEXT("SCRIPT_INVALID"), FString::Printf(TEXT("'%s': %s"), *Form.Items[1].Text, *Why));
    }
    const bool bWait = HeadIs(Form, TEXT("wait"));
    if (bWait || HeadIs(Form, TEXT("return")))
    {
        return Form.Items.Num() > 2 || (bWait && Form.Items.Num() == 1) ? Fail(Form.Line, TEXT("SCRIPT_INVALID"), bWait ? TEXT("(wait seconds) takes one number.") : TEXT("(return value) returns one value."))
                                                                        : Form.Items.Num() == 1 || Expr(Form.Items[1], Bound);
    }
    if (HeadIs(Form, TEXT("else")))
    {
        return Fail(Form.Line, TEXT("SCRIPT_INVALID"), TEXT("(else ...) goes last inside an (if ...)."));
    }
    return Expr(Form, Bound);
}
} // namespace ScriptCheckParts

bool Check(const TArray<McpGraphCode::FSExpr>& Forms, const TSet<FString>& Allowed, FString& OutError, FString& OutCode)
{
    ScriptCheckParts::FChecker Checker{Allowed, OutError, OutCode};
    return Checker.Stmts(Forms, 0, Forms.Num(), TSet<FString>());
}
} // namespace McpScript
