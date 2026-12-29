#include "Domains/BlueprintGraph/Code/McpGraphCodeEmit.h"
#include "Domains/BlueprintGraph/Code/McpGraphCodeParse.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeParseTest, "EngineWire.BlueprintGraph.Code.Parse",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers from Epic's tokenizer, parser and literal tests (test_blueprint_dsl.py), and the one deliberate
// difference: a backslash in a string value is escaped, so the tokenizer reads the value back unchanged.
bool FMcpGraphCodeParseTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCode;
    using namespace McpGraphCode::Emit;
    const auto Parse = [](const FString& Text, FString& Error)
    {
        TArray<FSExpr> Forms;
        return ParseSExpr(Text, Forms, Error) ? Forms : TArray<FSExpr>();
    };
    // The text of item At in the first form, empty when the text does not parse that far.
    const auto ItemText = [&Parse](const FString& Text, int32 At)
    {
        FString Unused;
        const TArray<FSExpr> Forms = Parse(Text, Unused);
        return Forms.Num() > 0 && Forms[0].Items.IsValidIndex(At) ? Forms[0].Items[At].Text : FString();
    };
    FString Error;
    const TArray<FSExpr> Call = Parse(TEXT("(Math|Float|sin(degrees) angle :\"Array Element\" -3 3.14 true \"say \\\"hi\\\"\") ; gone"), Error);
    TestTrue(TEXT("one form"), Call.Num() == 1 && Call[0].Type == FSExpr::EType::List && Call[0].Items.Num() == 7);
    if (Call.Num() == 1 && Call[0].Items.Num() == 7)
    {
        const TArray<FSExpr>& Items = Call[0].Items;
        TestEqual(TEXT("a symbol keeps the balanced parens it runs into"), Items[0].Text, FString(TEXT("Math|Float|sin(degrees)")));
        TestTrue(TEXT("a plain symbol"), Items[1].Type == FSExpr::EType::Symbol && Items[1].Text == TEXT("angle"));
        TestEqual(TEXT(":\"Pin Name\" is one keyword"), Items[2].Text, FString(TEXT(":Array Element")));
        TestTrue(TEXT("negative integer"), Items[3].Type == FSExpr::EType::Int && Items[3].Text == TEXT("-3"));
        TestTrue(TEXT("float"), Items[4].Type == FSExpr::EType::Float);
        TestTrue(TEXT("bool"), Items[5].Type == FSExpr::EType::Bool && Items[5].bTrue);
        TestTrue(TEXT("escaped quotes"), Items[6].Type == FSExpr::EType::String && Items[6].Text == TEXT("say \"hi\""));
    }
    TestEqual(TEXT("\\n and \\t in a string are a line break and a tab"), ItemText(TEXT("(f \"a;\\nb\\tc\")"), 1), FString(TEXT("a;\nb\tc")));
    TestEqual(TEXT("an escaped backslash before an n is a backslash"), ItemText(TEXT("(f \"C:\\\\new\")"), 1), FString(TEXT("C:\\new")));
    TestEqual(TEXT("a Windows path written as it is keeps its own"), ItemText(TEXT("(f \"C:\\new\\tree.fbx\")"), 1), FString(TEXT("C:\\new\\tree.fbx")));
    TestEqual(TEXT("any other backslash stays"), ItemText(TEXT("(f \"\\d+\")"), 1), FString(TEXT("\\d+")));
    TestEqual(TEXT("Equal(==) stays one symbol"), ItemText(TEXT("(Utilities|Operators|Equal(==) a b)"), 0), FString(TEXT("Utilities|Operators|Equal(==)")));
    TestEqual(TEXT("a formula that starts with a bracket goes on after it"), ItemText(TEXT("(|((A>B)&&(C<D))&&(E>(0-1)) x)"), 0), FString(TEXT("|((A>B)&&(C<D))&&(E>(0-1))")));
    TestEqual(TEXT("and its argument follows"), ItemText(TEXT("(|(A-B)*2 x)"), 1), FString(TEXT("x")));
    TestEqual(TEXT("a formula written with blanks is one formula"), ItemText(TEXT("(|A + B*2 - (C / 2) && D x 3)"), 0), FString(TEXT("|A+B*2-(C/2)&&D")));
    TestEqual(TEXT("and its arguments follow"), ItemText(TEXT("(|A + B x 3)"), 2), FString(TEXT("3")));
    TestEqual(TEXT("a number with its sign after a formula is an argument"), ItemText(TEXT("(|A*2 -5)"), 1), FString(TEXT("-5")));
    const TArray<FSExpr> Case = Parse(TEXT("(switch int 1\n  (:1 (Development|PrintString \"one\")) ; n1a2b3c\n  (:2\n    (f)))"), Error);
    TestTrue(TEXT("an id beside a case on one line is its statement's"), Case.Num() == 1 && Case[0].Items.Num() == 5 && Case[0].Items[3].Tag.IsEmpty()
             && Case[0].Items[3].Items.Num() == 2 && Case[0].Items[3].Items[1].Tag == TEXT("n1a2b3c"));
    // Escaped once more than meant, as a model writes JSON by hand: all in one line, its breaks and its quotes with a backslash.
    const TCHAR* const Meant = TEXT("(event A ; n1a2b3c\n  (Print \"one\\ntwo; say \\\"hi\\\"\"))\n(event B)");
    TestEqual(TEXT("line breaks written as \\n are line breaks, but in a text"),
              AsMeant(TEXT("(event A ; n1a2b3c\\n  (Print \"one\\ntwo; say \\\"hi\\\"\"))\\n(event B)")), FString(Meant));
    TestEqual(TEXT("and with its quotes escaped too, one level comes off all of it"),
              AsMeant(TEXT("(event A ; n1a2b3c\\n  (Print \\\"one\\\\ntwo; say \\\\\\\"hi\\\\\\\"\\\"))\\n(event B)")), FString(Meant));
    TestEqual(TEXT("a text with real line breaks is left as it is"), AsMeant(TEXT("(a \\n)\n(b)")), FString(TEXT("(a \\n)\n(b)")));
    TestEqual(TEXT("and one line without any"), AsMeant(TEXT("(Print \"a\\nb\")")), FString(TEXT("(Print \"a\\nb\")")));
    const TArray<FSExpr> Both = Parse(TEXT("(event A ; n1a2b3c\\n  (f))\\n(event B)"), Error);
    TestTrue(TEXT("it parses, each statement with its id"), Both.Num() == 2 && Both[0].Tag == TEXT("n1a2b3c") && Both[0].Items.Num() == 3);
    const TArray<FSExpr> Beside = Parse(TEXT("(if a (x) (elif b (y)) (elif c (z)) (else (w)))"), Error);
    const FSExpr* Branch = Beside.Num() == 1 && Beside[0].Items.Num() == 4 ? &Beside[0].Items[3] : nullptr;
    TestTrue(TEXT("branches side by side are nested, each last in the one before it"), Branch && Branch->Items.Num() == 4 && Branch->Items[1].Text == TEXT("b")
             && Branch->Items[3].Items.Num() == 4 && Branch->Items[3].Items[1].Text == TEXT("c") && Branch->Items[3].Items[3].Items[0].Text == TEXT("else"));
    TestTrue(TEXT("two top-level forms, comment lines skipped"), Parse(TEXT("; only a comment\n(event A)\n(event B)"), Error).Num() == 2);
    TestTrue(TEXT("an unclosed paren is refused"), Parse(TEXT("(event A"), Error).Num() == 0 && Error == TEXT("Line 1: unclosed parenthesis: the form begun on line 1 lacks 1 ) at its end"));
    TestTrue(TEXT("one that runs into the next form is told where it should have ended"), Parse(TEXT("(a)\n(let r (f \"(\\\"(\" (g b)) ; (((\n  (h)\n(return r)"), Error).Num() == 0 &&
             Error == TEXT("Line 2: unclosed parenthesis: the form begun on line 2 lacks 1 ) before line 4, where another begins"));
    TArray<FSExpr> Script;
    TestTrue(TEXT("nothing may be written nil in a script"), ParseScript(TEXT("(== a nil)"), Script, Error) && Script[0].Items[2].Text == TEXT("null"));
    TestTrue(TEXT("a script's value may be called inf"), ParseScript(TEXT("(let inf 1)"), Script, Error) && Script[0].Items[1].Type == FSExpr::EType::Symbol);
    TestTrue(TEXT("a stray close paren is refused"), Parse(TEXT(")"), Error).Num() == 0 && Error == TEXT("Line 1: unexpected )"));
    TestTrue(TEXT("one behind a finished form is told of with that form"), Parse(TEXT("(let a 1)\n(return (list a 2)))"), Error).Num() == 0 &&
             Error == TEXT("Line 2: one ) too many: (return ...), begun on line 2, was closed before it"));
    TestTrue(TEXT("an unterminated string is refused with its line"), Parse(TEXT("(a\n\"open)"), Error).Num() == 0 && Error.StartsWith(TEXT("Line 2: unterminated string")));
    TestTrue(TEXT("lists nested past the bound are refused, not recursed into"),
             Parse(FString::ChrN(5000, TEXT('(')) + FString::ChrN(5000, TEXT(')')), Error).Num() == 0 && Error.Contains(TEXT("nested deeper")));

    FPin Pin;
    Pin.bBool = true;
    Pin.Value = TEXT("True");
    TestEqual(TEXT("bool"), FormatDefault(Pin), FString(TEXT("true")));
    Pin = FPin();
    Pin.bText = true;
    Pin.Value = TEXT("MyName");
    TestEqual(TEXT("names and strings are quoted"), FormatDefault(Pin), FString(TEXT("\"MyName\"")));
    Pin.Value.Reset();
    TestEqual(TEXT("an empty quoted value (an object reference that holds none) is \"\""), FormatDefault(Pin), FString(TEXT("\"\"")));
    Pin.Value = TEXT("C:\\Temp\\");
    TestEqual(TEXT("a backslash is escaped"), FormatDefault(Pin), FString(TEXT("\"C:\\\\Temp\\\\\"")));
    TestEqual(TEXT("and reads back as it was"), ItemText(TEXT("(f ") + FormatDefault(Pin) + TEXT(")"), 1), FString(TEXT("C:\\Temp\\")));
    Pin = FPin();
    TestEqual(TEXT("an empty number is 0"), FormatDefault(Pin), FString(TEXT("0")));
    Pin.Value = TEXT("3.14");
    TestEqual(TEXT("numbers pass through"), FormatDefault(Pin), FString(TEXT("3.14")));
    Pin.Value = TEXT("AlwaysSpawn");
    TestEqual(TEXT("an enum value is quoted"), FormatDefault(Pin), FString(TEXT("\"AlwaysSpawn\"")));
    Pin.Value = TEXT("/Script/Engine.StaticMeshActor");
    TestEqual(TEXT("a class path is quoted"), FormatDefault(Pin), FString(TEXT("\"/Script/Engine.StaticMeshActor\"")));
    Pin.Value = TEXT("0, 0, 100");
    TestEqual(TEXT("a vector is quoted"), FormatDefault(Pin), FString(TEXT("\"0, 0, 100\"")));
    TestEqual(TEXT("a whole number range stop"), IncrementExpr(TEXT("4")), FString(TEXT("5")));
    TestEqual(TEXT("any other range stop"), IncrementExpr(TEXT("n")), FString(TEXT("(+ n 1)")));
    TestEqual(TEXT("(not x) turns back to x"), InvertExpr(TEXT("(not x)")), FString(TEXT("x")));
    TestEqual(TEXT("pin names become variable names"), SanitizePinName(TEXT("As Static Mesh Actor")), FString(TEXT("as_static_mesh_actor")));
    TestEqual(TEXT("a pin name with a space is quoted"), FormatPinName(TEXT("Is Valid")), FString(TEXT("\"Is Valid\"")));

    // Node ids: n and the GUID's first hex digits, across every graph read, 6 at least.
    TArray<FGraph> Graphs;
    Graphs.AddDefaulted(2);
    const TCHAR* const Guids[] = {TEXT("ABCDEF0123456789ABCDEF0123456789"), TEXT("ABCDEF0199999999ABCDEF0123456789"), TEXT("1234567890ABCDEF1234567890ABCDEF")};
    for (int32 At = 0; At < 3; ++At)
    {
        Graphs[At == 2 ? 1 : 0].Nodes.AddDefaulted_GetRef().Guid = Guids[At];
    }
    ShortenIds(Graphs);
    TestEqual(TEXT("ids sharing 8 digits take 9"), Graphs[0].Nodes[0].Id, FString(TEXT("nabcdef012")));
    TestEqual(TEXT("and differ there"), Graphs[0].Nodes[1].Id, FString(TEXT("nabcdef019")));
    TestEqual(TEXT("an id in another graph shares nothing and keeps 6"), Graphs[1].Nodes[0].Id, FString(TEXT("n123456")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeMenuIdTest, "EngineWire.BlueprintGraph.Code.MenuIds",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What refusing an id the menu lacks names: the ids with its title (spaces, underscores and case ignored), else those whose
// title starts with it, its own category first, 8 at most. When only other categories hold the title, its own category's
// titles that start with it are named too.
bool FMcpGraphCodeMenuIdTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCode;
    const auto Picked = [](const TArray<FString>& Ids, const TCHAR* TypeId) { return FString::Join(PickOffered(Ids, TypeId), TEXT(", ")); };
    const TArray<FString> Menu = {TEXT("Collision|SingleSweep"), TEXT("Math|Trig|Sin(Degrees)"), TEXT("Math|Trig|Sin(Radians)"), TEXT("Math|Trig|Cos(Radians)")};
    TestEqual(TEXT("no entry titled Sin: those that start with it, Math|Trig first"), Picked(Menu, TEXT("Math|Trig|Sin")),
              FString(TEXT("Math|Trig|Sin(Degrees), Math|Trig|Sin(Radians), Collision|SingleSweep")));
    TestEqual(TEXT("entries with the title are named, and not the longer titles"),
              Picked({TEXT("Math|Trig|Sin(Degrees)"), TEXT("Math|Trig|Sin"), TEXT("Math|Float|Sin")}, TEXT("Math|Trig|Sin")),
              FString(TEXT("Math|Trig|Sin, Math|Float|Sin")));
    TestEqual(TEXT("an entry with the title elsewhere also offers its own category's titles that start with it"),
              Picked({TEXT("Math|Trig|Sin(Degrees)"), TEXT("Math|Float|Sin")}, TEXT("Math|Trig|Sin")),
              FString(TEXT("Math|Trig|Sin(Degrees), Math|Float|Sin")));
    TestEqual(TEXT("and only its own category's: other categories' longer titles stay hidden"),
              Picked({TEXT("Math|Float|Sin"), TEXT("Math|Float|SinH")}, TEXT("Math|Trig|Sin")), FString(TEXT("Math|Float|Sin")));
    TestEqual(TEXT("a title differing in spaces, underscores and case is that title"),
              Picked({TEXT("Input|SetInputModeGameAndUI"), TEXT("Input|SetInputModeGameOnly")}, TEXT("Input|Set_input_mode_game_only")),
              FString(TEXT("Input|SetInputModeGameOnly")));
    TestEqual(TEXT("nothing near it names nothing"), Picked(Menu, TEXT("Math|Trig|Tangent")), FString());
    TArray<FString> Many;
    for (int32 At = 0; At < 12; ++At)
    {
        Many.Add(FString::Printf(TEXT("Utilities|Set%d"), At));
    }
    TestEqual(TEXT("8 at most"), PickOffered(Many, TEXT("Utilities|Set")).Num(), 8);
    return true;
}
#endif
