#include "Domains/BlueprintGraph/Code/McpGraphCodeEmit.h"
#include "Domains/Scripts/McpScript.h"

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
                                      "a comparison (== a b) or (< a b), arithmetic (+ a b) (+ joins text and lists too), (range n), (list ...), (nth list i), (len list), (contains text part), (map item list stmt ... value), (filter item list stmt ... cond), (try value instead), "
                                      "(obj :key value ...), a literal or a name");

bool IsKey(const McpGraphCode::FSExpr& Item)
{
    return Item.Type == McpGraphCode::FSExpr::EType::Symbol && Item.Text.StartsWith(TEXT(":")) && Item.Text.Len() > 1;
}

bool IsPlainName(const McpGraphCode::FSExpr& Item)
{
    return Item.Type == McpGraphCode::FSExpr::EType::Symbol && !Item.Text.IsEmpty() && !Item.Text.Contains(TEXT(".")) &&
           !Item.Text.StartsWith(TEXT(":")) && Item.Text != TEXT("null");
}

struct FChecker
{
    const TSet<FString>& Allowed;
    FString& Error;
    FString& Code;

    bool Fail(int32 Line, const TCHAR* InCode, const FString& Message)
    {
        Code = InCode;
        Error = FString::Printf(TEXT("Line %d: %s"), Line, *Message);
        return false;
    }

    bool Stmts(const TArray<McpGraphCode::FSExpr>& Body, int32 From, TSet<FString> Bound)
    {
        for (int32 At = From; At < Body.Num(); ++At)
        {
            if (!Stmt(Body[At], Bound))
            {
                return false;
            }
        }
        return true;
    }

    bool Name(const McpGraphCode::FSExpr& Symbol, const TSet<FString>& Bound)
    {
        FString Root = Symbol.Text;
        Symbol.Text.Split(TEXT("."), &Root, nullptr);
        if (Symbol.Text == TEXT("null") || Bound.Contains(Root))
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
        return Fail(Symbol.Line, TEXT("SCRIPT_UNBOUND_NAME"), FString::Printf(TEXT("%s is not bound here; bound: %s."), *Root,
                    Known.Num() > 0 ? *FString::Join(Known, TEXT(", ")) : TEXT("nothing yet")));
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
    if (!Record)
    {
        return Fail(Form.Line, TEXT("UNKNOWN_CAPABILITY"), UnknownCapability(Head));
    }
    const TSharedPtr<FJsonObject> Properties = McpHandlerUtils::GetObjectFieldOrNull(Record->InputSchema, TEXT("properties"));
    const int32 Chosen = Form.Items.IndexOfByPredicate([Record](const McpGraphCode::FSExpr& Each) { return IsKey(Each) && Each.Text.Mid(1) == Record->DispatchBySelector; });
    const TSharedPtr<FJsonObject> Pinned = MakeShared<FJsonObject>(); // by an old name: blueprint.find_functions is info "functions"
    McpApplyFoldedPins(*Record, FPaths::GetExtension(Head), Pinned);
    const FString Variant = Chosen > 0 && Chosen + 1 < Form.Items.Num() ? Form.Items[Chosen + 1].Text : GetJsonStringField(Pinned, Record->DispatchBySelector);
    TSet<FString> Sent;
    const TSharedPtr<FJsonObject> Values = MakeShared<FJsonObject>();
    for (int32 At = 1; At < Form.Items.Num(); At += 2)
    {
        const McpGraphCode::FSExpr& Key = Form.Items[At];
        const FString Param = McpDeclaredName(*Record, Key.Text.Mid(1), Variant); // as the gateway takes the step's parameters
        if (!IsKey(Key) || At + 1 >= Form.Items.Num())
        {
            return Fail(Key.Line, TEXT("SCRIPT_INVALID"), FString::Printf(TEXT("(%s :param value ...) takes :param and value pairs."), *Head));
        }
        if (Param == TEXT("action") || Param == TEXT("subAction") || !Properties.IsValid() || !Properties->HasField(Param))
        {
            return Fail(Key.Line, TEXT("UNDECLARED_PARAMETER"), FString::Printf(TEXT("%s takes no parameter %s; it takes: %s."), *Id, *Param,
                        *FString::Join(ParamNames(&Properties), TEXT(", "))));
        }
        if (Sent.Contains(Param))
        {
            return Fail(Key.Line, TEXT("SCRIPT_INVALID"), FString::Printf(TEXT("%s is given twice."), *Key.Text));
        }
        Sent.Add(Param);
        if (!Expr(Form.Items[At + 1], Bound))
        {
            return false;
        }
        // A literal as it stands: replace false asks for nothing. A value worked out as the script runs may ask, so it does.
        TSharedPtr<FJsonValue> Value;
        FString Unknown;
        Values->SetField(Param, EvalAtom(Form.Items[At + 1], FNames(), Value, Unknown) ? Value : MakeShared<FJsonValueBoolean>(true));
    }
    FString StepCode;
    const FString Why = StepRefusal(Id, Values, Allowed, StepCode);
    if (!Why.IsEmpty())
    {
        return Fail(Form.Line, *StepCode, Why);
    }
    // A folded family's selector is left to the gateway: an old name pins it (find_by_name: findBy name), and the
    // parameters sent can imply it.
    const TArray<TSharedPtr<FJsonValue>>* Required = nullptr;
    if (Record->InputSchema.IsValid() && Record->InputSchema->TryGetArrayField(TEXT("required"), Required))
    {
        for (const TSharedPtr<FJsonValue>& Value : *Required)
        {
            const FString Param = Value.IsValid() ? Value->AsString() : FString();
            if (!Param.IsEmpty() && Param != TEXT("action") && Param != Record->DispatchBySelector && !Sent.Contains(Param))
            {
                return Fail(Form.Line, TEXT("MISSING_REQUIRED_PARAMETER"), FString::Printf(TEXT("%s needs :%s."), *Id, *Param));
            }
        }
    }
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
        return true; // a literal
    }
    if (IsCall(Form))
    {
        return CallForm(Form, Bound);
    }
    // (map item list stmt ... value) and (filter item list cond): the last once per item of the list, item and what the
    // statements bind bound there only.
    if (HeadIs(Form, TEXT("map")) || HeadIs(Form, TEXT("filter")))
    {
        TSet<FString> Inner = Bound;
        const bool bShaped = Form.Items.Num() >= 4 && IsPlainName(Form.Items[1]);
        Inner.Add(bShaped ? Form.Items[1].Text : FString());
        bool bOk = bShaped ? Expr(Form.Items[2], Bound)
                           : Fail(Form.Line, TEXT("SCRIPT_INVALID"), TEXT("(map item list stmt ... value) takes a plain name, a list and, last, the value to make of each item; (filter item list stmt ... cond) the condition an item is kept by."));
        for (int32 At = 3; bOk && At < Form.Items.Num() - 1; ++At)
        {
            bOk = Stmt(Form.Items[At], Inner);
        }
        return bOk && Expr(Form.Items.Last(), Inner);
    }
    const int32 Args = Form.Items.Num() - 1;
    // Stmt takes the statement (if ...); in a value's place it is (if cond a b), the names in both values checked
    // below though only one of them is evaluated.
    if (HeadIs(Form, TEXT("if")) && (Args != 3 || HeadIs(Form.Items.Last(), TEXT("else"))))
    {
        return Fail(Form.Line, TEXT("SCRIPT_INVALID"), TEXT("(if cond a b) used as a value needs both values: a when cond is true, b when it "
                                                            "is not (only the statement form takes (else ...))."));
    }
    const bool bObj = HeadIs(Form, TEXT("obj"));
    const bool bShape = HeadIs(Form, TEXT("not")) || HeadIs(Form, TEXT("len")) ? Args == 1
                      : (HeadIs(Form, TEXT("and")) || HeadIs(Form, TEXT("or")) || IsOperator(Form))
                          ? Args == 2 || (Args > 2 && McpGraphCode::Emit::TakesMany(*Form.Items[0].Text))
                      : HeadIs(Form, TEXT("nth")) || HeadIs(Form, TEXT("contains")) ? Args == 2
                      : HeadIs(Form, TEXT("range")) || HeadIs(Form, TEXT("try")) ? (Args == 1 || Args == 2)
                      : bObj ? Args % 2 == 0
                      : HeadIs(Form, TEXT("list")) || HeadIs(Form, TEXT("if"));
    if (!bShape)
    {
        const FString Head = Form.Items.Num() > 0 && Form.Items[0].Type == FSExpr::EType::Symbol ? Form.Items[0].Text : FString(TEXT("()"));
        return Fail(Form.Line, TEXT("SCRIPT_INVALID"), Head == TEXT("let") || Head == TEXT("for") || Head == TEXT("expect") || Head == TEXT("return")
            ? FString::Printf(TEXT("(%s ...) is a statement and gives no value. Write it before the value and the value after it, as in (filter a list (let r (try (some.call) (obj :value 0))) r.value)."), *Head)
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
    if (HeadIs(Form, TEXT("let")))
    {
        if (Form.Items.Num() != 3 || !IsPlainName(Form.Items[1]))
        {
            return Fail(Form.Line, TEXT("SCRIPT_INVALID"), TEXT("(let name expr) binds one plain name (no dots) to a value."));
        }
        if (!Expr(Form.Items[2], Bound))
        {
            return false;
        }
        Bound.Add(Form.Items[1].Text);
        return true;
    }
    if (HeadIs(Form, TEXT("for")))
    {
        if (Form.Items.Num() < 4 || !IsPlainName(Form.Items[1]))
        {
            return Fail(Form.Line, TEXT("SCRIPT_INVALID"), TEXT("(for item list stmt ...) goes over a list with a plain name and a statement."));
        }
        TSet<FString> Inner = Bound;
        Inner.Add(Form.Items[1].Text);
        return Expr(Form.Items[2], Bound) && Stmts(Form.Items, 3, Inner);
    }
    if (HeadIs(Form, TEXT("if")))
    {
        const bool bElse = Form.Items.Num() > 3 && HeadIs(Form.Items.Last(), TEXT("else"));
        if (Form.Items.Num() < 3 || HeadIs(Form.Items[2], TEXT("else")))
        {
            return Fail(Form.Line, TEXT("SCRIPT_INVALID"), TEXT("(if cond stmt ... (else stmt ...)) needs a condition and a statement."));
        }
        const TArray<FSExpr> Then(Form.Items.GetData(), Form.Items.Num() - (bElse ? 1 : 0));
        return Expr(Form.Items[1], Bound) && Stmts(Then, 2, Bound) && (!bElse || Stmts(Form.Items.Last().Items, 1, Bound));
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
    if (HeadIs(Form, TEXT("return")))
    {
        return Form.Items.Num() > 2 ? Fail(Form.Line, TEXT("SCRIPT_INVALID"), TEXT("(return value) returns one value."))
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
    return Checker.Stmts(Forms, 0, TSet<FString>());
}
} // namespace McpScript
