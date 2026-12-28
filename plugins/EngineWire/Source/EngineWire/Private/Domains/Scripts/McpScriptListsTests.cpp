// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Scripts/McpScript.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Editor.h"
#include "EngineWireSubsystem.h"
#include "HAL/PlatformTime.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpScriptListsTest, "EngineWire.Scripts.Joins",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// An operator over more than two operands, a list read at a counted place, and what joining may not outgrow.
bool FMcpScriptListsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpScript;
    UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!TestNotNull(TEXT("subsystem"), Subsystem))
    {
        return false;
    }
    FString Code, Warned, Said;
    TSharedPtr<FJsonObject> Held;
    int32 Gathered = 0;
    const auto Picks = [&](const FString& Text)
    {
        TArray<McpGraphCode::FSExpr> Script;
        FString Error;
        FRunLimits Limits;
        Limits.DeadlineSeconds = FPlatformTime::Seconds() + 10.0;
        const TSet<FString> None;
        FRunner Runner(*Subsystem, TEXT("script-lists-test"), nullptr, FMcpCapabilityPrincipal(), None, Limits);
        double Picked = -1.0;
        if (McpGraphCode::ParseScript(Text, Script, Error) && Runner.Run(Script) && Runner.Returned.IsValid())
        {
            Runner.Returned->TryGetNumber(Picked);
        }
        Code = Runner.ErrorCode;
        Said = Runner.Error;
        Warned = FString::Join(Runner.Warnings, TEXT(" "));
        Held = PlainValues(Runner.Bound);
        Gathered = Runner.Gathered.Num();
        return Picked;
    };
    TestEqual(TEXT("operators take more than two; or stops at the first true, and needs all"),
              Picks(TEXT("(return (+ 1 (* 2 2 2) (- 10 1 2) (if (or false (> 2 1) (/ 1 0)) 4 0) (if (and true (> 2 1) false) 100 0)))")), 20.0);
    TestEqual(TEXT("text is joined whole"), Picks(TEXT("(return (if (== (+ \"Crate_\" 3 \"_top\") \"Crate_3_top\") 1 0))")), 1.0);
    TestEqual(TEXT("with a list or an object in it as JSON"), Picks(TEXT("(let o (obj :a (list 1 2) :on false))\n(return (+ (if (contains (+ \"\" o) \"\\\"on\\\":false\") 1 0) (if (contains (join (list 5 o) \" \") \"[1,2]\") 2 0)))")), 3.0);
    TestEqual(TEXT("and lists"), Picks(TEXT("(let xs (+ (list 1) (list 2 3) (list 4)))\n(return xs.3)")), 4.0);
    TestEqual(TEXT("(nth list i) reads by a number made as it runs"), Picks(TEXT("(let xs (list 5 6 7))\n(let i (+ 1 1))\n(return (nth xs i))")), 7.0);
    TestEqual(TEXT("(len list) counts it, and the characters of a text"), Picks(TEXT("(return (+ (len (list 5 6 7)) (len \"door\") (len (list))))")), 7.0);
    TestEqual(TEXT("but no number"), Picks(TEXT("(let n (len 5))\n(return n)")), -1.0);
    TestEqual(TEXT("and says so"), Code, FString(TEXT("SCRIPT_TYPE")));
    TestEqual(TEXT("(round n), (round n digits), abs, floor, ceil, sqrt, and min, max and sum of several or of one list"),
              Picks(TEXT("(return (+ (round 2.5) (round 1.26 1) (abs -4) (floor -1.5) (ceil 1.2) (sqrt 9) (min 3 2) (max (list 1 7 5)) (sum (map a (list 1 2 3) (* a 2)))))")), 32.3);
    TestEqual(TEXT("(join list by) makes one text, either way round"), Picks(TEXT("(let l (list \"a\" 2 true))\n(return (+ (if (== (join l \"-\") \"a-2-true\") 1 0) (if (== (join \", \" l) \"a, 2, true\") 2 0)))")), 3.0);
    TestEqual(TEXT("the largest of nothing is none"), Picks(TEXT("(let n (max (list)))\n(return n)")), -1.0);
    TestEqual(TEXT("and says so"), Code, FString(TEXT("SCRIPT_TYPE")));
    TArray<McpGraphCode::FSExpr> Bare;
    FString Why;
    TestFalse(TEXT("(round) of nothing is refused before anything runs"), McpGraphCode::ParseScript(TEXT("(return (round))"), Bare, Why) && Check(Bare, TSet<FString>(), Why, Code));
    TestEqual(TEXT("(contains text part) finds it in any case, a value in a list, and nothing in null"),
              Picks(TEXT("(let xs (filter a (list \"/Game/OLD/A\" \"/Game/B\" null) (not (contains a \"/old/\"))))\n(return (+ (* 10 (len xs)) (if (contains (list 5 6) 6) 1 0) (if (contains (list 5 6) \"6\") 5 0)))")), 21.0);
    // One reply gives a place as a list, another as x, y and z: a script reads both by name.
    TestEqual(TEXT("a place and a turn given as lists are read by name"),
              Picks(TEXT("(let at (obj :place (list 10 20 30) :turn (list 1 2 3)))\n(return (+ at.place.x at.place.z at.turn.yaw))")), 42.0);
    TestEqual(TEXT("a list of something else is not"), Picks(TEXT("(let at (list \"a\" \"b\"))\n(return at.x)")), -1.0);
    // A field read straight off what gives it, as it is written: a call, a pick from a list.
    TestEqual(TEXT("(value).field.path reads into any value"),
              Picks(TEXT("(return (+ (obj :a (list 5 6) :b 3).b (nth (list (obj :n 40)) 0).n (obj :a (list 500 600)).a.1 (* (len (list 1 2)) .5)))")), 644.0);
    TestEqual(TEXT("one that is not there takes a try's other value"), Picks(TEXT("(let n (try (obj :b 3).c 7))\n(return n)")), 7.0);
    TestEqual(TEXT("and stops the script without one"), Picks(TEXT("(let n (obj :b 3).c)\n(return n)")), -1.0);
    TestEqual(TEXT("as a name's does"), Code, FString(TEXT("SCRIPT_VALUE")));
    const FString Branches = TEXT("(let n %d)\n(if (== n 1) (return 10) (elif (== n 2) (return 20)) (elif (== n 3) (return 30)) (else (return 40)))");
    for (int32 Each = 1; Each <= 4; ++Each)
    {
        TestEqual(FString::Printf(TEXT("an if with two (elif ...) and an (else ...) takes branch %d"), Each), Picks(Branches.Replace(TEXT("%d"), *FString::FromInt(Each))), 10.0 * Each);
    }
    TestEqual(TEXT("names that differ in case alone are two"), Picks(TEXT("(let T 5)\n(let t 7)\n(return (- T t))")), -2.0);
    TestEqual(TEXT("one written in the other case is found all the same"), Picks(TEXT("(let Speed 4)\n(return speed)")), 4.0);
    // One script that tries settings: what an item takes goes before its value, bound for that item alone.
    TestEqual(TEXT("a map runs statements for each item before its value"),
              Picks(TEXT("(let xs (map a (list 1 2 3) (let b (* a a)) (let c (+ b 1)) (* c 2)))\n(return xs.2)")), 20.0);
    TestEqual(TEXT("one that stops in its third turn"), Picks(TEXT("(let xs (map a (range 5) (nth (list 7 8) a)))\n(return xs.0)")), -1.0);
    TestEqual(TEXT("keeps what the first two gave"), Gathered, 2);
    TestEqual(TEXT("a return among them ends the script"), Picks(TEXT("(let xs (map a (list 1 2 3) (if (> a 1) (return a)) a))\n(return 0)")), 2.0);
    TestEqual(TEXT("one inside what is returned gives its own value, not the list begun"), Picks(TEXT("(return (map a (list 1 2 3) (if (> a 1) (return a)) a))")), 2.0);
    TestEqual(TEXT("steps go before a name's value, and before either side's of an (if ...)"),
              Picks(TEXT("(let n (let a 2) (+ a 1))\n(return (+ n (if (== n 3) (let b 10) (* b 2) (else (let c 7) c)) (if (> n 5) 0 (let d 100) (+ d 1))))")), 124.0);
    TestEqual(TEXT("(split text by) gives the parts, (+ a) is a itself and (- a) its negative"),
              Picks(TEXT("(let p (split \"/Game/Props/SM_A\" \"/\"))\n(return (+ (* 10 (len p)) (if (== (nth p 3) \"SM_A\") 1 0) (len (+ (map a (list 1 2) a))) (- 3)))")), 40.0);
    const auto Checked = [](const TCHAR* Text)
    {
        TArray<McpGraphCode::FSExpr> Script;
        FString Error, Refused;
        return McpGraphCode::ParseScript(Text, Script, Error) && Check(Script, TSet<FString>(), Error, Refused) ? FString(TEXT("ok")) : Refused;
    };
    TestEqual(TEXT("which the check takes"), Checked(TEXT("(let xs (map a (range 3) (let b a) (+ a b)))")), FString(TEXT("ok")));
    TestEqual(TEXT("steps of an (if ...) too, where they can be of one side alone"), Checked(TEXT("(let n (let a 1) (if true a (let b 2) b))")), FString(TEXT("ok")));
    TestEqual(TEXT("not where they may be of either"), Checked(TEXT("(let n (if true (list 1) (list 2) 3))")), FString(TEXT("SCRIPT_INVALID")));
    // Written as other languages of its kind have it, it means the same.
    TestEqual(TEXT("a map and a filter with a lambda, before the list or after it"),
              Picks(TEXT("(let xs (map (lambda (a) (let b (* a a)) (+ b 1)) (list 1 2 3)))\n(return (+ (sum xs) (len (filter (list 1 2 3) (fn (a) (> a 1))))))")), 19.0);
    TestEqual(TEXT("a (let name value ...) whose forms use the name, as a value and as a step, and one that ends a list"),
              Picks(TEXT("(let n (sum (map a (list 1 2) (let b (* a 10) (+ b a)))))\n(let k 5 (expect (== k 5)))\n(return (+ n k (sum (map a (list 1 2) (let b a)))))")), 41.0);
    TestEqual(TEXT("a (for ...) whose values are kept"), Picks(TEXT("(let xs (for a (list 1 2 3) (* a 2)))\n(return (sum xs))")), 12.0);
    TestEqual(TEXT("(nth list i instead), (try a b instead) and (str a b)"),
              Picks(TEXT("(let o (obj :a 1))\n(return (+ (nth (list 5) 3 40) (try o.b o.c 2) (if (== (str \"SM_\" 4 \"_\" (nth (list true) 0)) \"SM_4_true\") 100 0)))")), 142.0);
    TestEqual(TEXT("(range a b step) up and down, a written -1 for the last item, none and nil"),
              Picks(TEXT("(let xs (range 0 10 4))\n(let gone (list none nil null))\n(return (+ (sum xs) (* 100 (nth (range 5 0 -2) -1)) (* 1000 (len (range 1 1.3 0.1))) (* 10000 (len (filter g gone (== g null))))))")), 33112.0);
    TestEqual(TEXT("a name the script gave comes before that"), Picks(TEXT("(let none 4)\n(return none)")), 4.0);
    TestEqual(TEXT("(nth row name): a name with a blank and a point, one worked out, and one the row lacks with something instead"),
              Picks(TEXT("(let o (obj :a 1))\n(let r (obj :b 5 :c (obj :d 30)))\n(let k \"c\")\n(return (+ (nth o \"a\") (nth (nth r k) \"d\") (get r (+ \"c\" \".d\")) (nth o \"no such\" 100)))")), 161.0);
    TestEqual(TEXT("a -1 worked out is a slip"), Picks(TEXT("(let i 0)\n(let n (nth (list 5 6 7) (- i 1)))\n(return n)")), -1.0);
    TestEqual(TEXT("and a step of 0 none"), Picks(TEXT("(let xs (range 0 10 0))\n(return 1)")), -1.0);
    TestEqual(TEXT("(concat a b), (append a b) and (length list)"),
              Picks(TEXT("(let xs (concat (list 1 2) (append (list 3) (list 4))))\n(return (+ (length xs) (sum (map (lambda (length) (* length 10)) xs))))")), 104.0);
    TestEqual(TEXT("a field asked for by a neighbouring name"),
              Picks(TEXT("(let row (obj :assetPath \"/Game/A\" :assetName \"A\" :classPath \"C\" :componentName 7))\n(return (+ row.component_name (if (== (+ row.path row.packagePath row.name) \"/Game/A/Game/AA\") 10 0)))")), 17.0);
    TestEqual(TEXT("all of which the check takes"),
              Checked(TEXT("(let xs (map (lambda (a) (let b a (+ a b))) (range 0 3 1)))\n(let gone none)\n(let v (for x xs (control_actor.list :limit x)))\n(let k 5 (expect (== k 5)))\n(return (try (nth v 7).actors (nth v 0 0) (str k)))")), FString(TEXT("ok")));
    TestEqual(TEXT("a bare none is no word a parameter chooses from"), Checked(TEXT("(asset.import :sourcePath \"Saved/a.glb\" :collisionType none)")), FString(TEXT("INVALID_PARAMETER_VALUE")));
    TestEqual(TEXT("unless the script named a value so"), Checked(TEXT("(let none \"box\")\n(asset.import :sourcePath \"Saved/a.glb\" :destinationPath \"/Game/A\" :collisionType none)")), FString(TEXT("ok")));
    TestEqual(TEXT("not a lambda of two, which (map ...) has no second for"), Checked(TEXT("(let xs (map (lambda (a b) a) (range 3)))")), FString(TEXT("SCRIPT_INVALID")));
    TestEqual(TEXT("nor two values for one name"), Checked(TEXT("(let n (list 1) (list 2))")), FString(TEXT("SCRIPT_INVALID")));
    TestEqual(TEXT("and a list read off its call"), Checked(TEXT("(let r (map a (control_actor.list :limit 5).actors a.name))")), FString(TEXT("ok")));
    TestEqual(TEXT("whose parameters are checked as anywhere"), Checked(TEXT("(let r (control_actor.list :nosuchparam 5).actors)")), FString(TEXT("UNDECLARED_PARAMETER")));
    TestEqual(TEXT("a family's choice left out stops it before anything runs, where nothing sent tells it"), Checked(TEXT("(control_actor.edit_component :actorName \"A\" :componentName \"B\" :properties (obj :bVisible false))")), FString(TEXT("MISSING_REQUIRED_PARAMETER")));
    TestEqual(TEXT("so does what the choice needs"), Checked(TEXT("(control_actor.edit_component :edit \"set_properties\" :actorName \"A\" :properties (obj :bVisible false))")), FString(TEXT("MISSING_REQUIRED_PARAMETER")));
    TestEqual(TEXT("not where a parameter of one choice alone does"), Checked(TEXT("(control_actor.edit_component :actorName \"A\" :componentType \"PointLightComponent\")")), FString(TEXT("ok")));
    TestEqual(TEXT("nor where an old name is the choice"), Checked(TEXT("(control_actor.set_component_property :actorName \"A\" :componentName \"B\" :properties (obj :bVisible false))")), FString(TEXT("ok")));
    TestEqual(TEXT("not a field of nothing"), Checked(TEXT("(let n 1)\n(return (+ n .label))")), FString(TEXT("SCRIPT_UNBOUND_NAME")));
    TestEqual(TEXT("and an (elif ...) with no (else ...)"), Checked(TEXT("(let n 1)\n(if (== n 1) (let a n) (elif (== n 2) (let b n)))")), FString(TEXT("ok")));
    TestEqual(TEXT("their names unknown after it"), Checked(TEXT("(let xs (map a (range 3) (let b a) b))\n(return b)")), FString(TEXT("SCRIPT_UNBOUND_NAME")));
    TestEqual(TEXT("and its last form a value"), Checked(TEXT("(let xs (map a (range 3) (wait 1)))")), FString(TEXT("SCRIPT_INVALID")));
    TestEqual(TEXT("past the end it stops the script"), Picks(TEXT("(let n (nth (list 5 6 7) 3))\n(return n)")), -1.0);
    TestEqual(TEXT("saying so"), Code, FString(TEXT("SCRIPT_VALUE")));
    // What a script returns is only read: all it had done was undone for a field that was not there.
    TestEqual(TEXT("in what is returned a field that is not there is null, the rest as it is"),
              Picks(TEXT("(let r (obj :a 1))\n(let n 0)\n(let back (map x (list r) (list x.a)))\n(return (+ 5 (len (list r.missing (nth back 7) (- r.a \"b\") n.end))))")), 9.0);
    TestTrue(FString::Printf(TEXT("each said in a warning, and no error (%s)"), *Warned), Code.IsEmpty() && Warned.Contains(TEXT("r has no missing")) && Warned.Contains(TEXT("n has no end: it is 0.")) &&
             Warned.Contains(TEXT("the list holds 1 items")) && Warned.Contains(TEXT("takes two numbers")));
    Warned.Reset();
    TestEqual(TEXT("(try value instead) takes the other value for it, in a (return ...) as before one"),
              Picks(TEXT("(let r (obj :a 1))\n(let kept (try r.b 20))\n(return (+ kept (try r.b 7) (try r.a 0) (len (list (try r.b)))))")), 29.0);
    TestTrue(FString::Printf(TEXT("with nothing said of it (%s)"), *Warned), Code.IsEmpty() && Warned.IsEmpty());
    TestEqual(TEXT("and for what cannot be counted or gone over"), Picks(TEXT("(let r (obj :a 1 :b null))\n(return (+ (try (len r.b) 3) (len (try (map x r.a x) (list 1 2)))))")), 5.0);
    Picks(TEXT("(let r (obj :rows 1 :kind \"x\"))\n(for x r (let y x))"));
    TestTrue(FString::Printf(TEXT("which is described where nothing tries it (%s)"), *Said), Code == TEXT("SCRIPT_TYPE") && Said.EndsWith(TEXT("this is an object with kind, rows.")));
    Picks(TEXT("(let r (obj :a 1))\n(return (map x (list r) (let y x.b) y))"));
    TestEqual(TEXT("a statement inside it stops as anywhere"), Code, FString(TEXT("SCRIPT_VALUE")));
    Picks(TEXT("(let r (obj :a 1))\n(return (list 1 (control_actor.delete :actorName r.name)))"));
    TestEqual(TEXT("and so does a call: it is not left out unsaid"), Code, FString(TEXT("SCRIPT_VALUE")));
    TestEqual(TEXT("(filter item list cond) keeps the items the condition holds for, = is =="),
              Picks(TEXT("(let xs (filter e (list (obj :t \"a\" :n 1) (obj :t \"b\" :n 2) (obj :t \"a\" :n 4)) (= e.t \"a\")))\n(return (+ (* 10 (len xs)) xs.1.n))")), 24.0);
    TestEqual(TEXT("a \\n in a text is a line break, a doubled backslash one"),
              Picks(TEXT("(let two \"a\\nb\")\n(let path \"C:\\\\new\")\n(return (+ (* 10 (len two)) (len path)))")), 36.0);
    // What is joined is counted first, as a made list is: a thousand items, a long text and a list that holds one, each
    // doubled sixteen times, are past what a value may hold.
    const FString Long = TEXT("\"") + FString::ChrN(1000, TEXT('x')) + TEXT("\"");
    for (const FString& Seed : {FString(TEXT("(range 1000)")), Long, TEXT("(list ") + Long + TEXT(")")})
    {
        FString Doubling = TEXT("(let a0 ") + Seed + TEXT(")\n");
        for (int32 Step = 1; Step <= 16; ++Step)
        {
            Doubling += FString::Printf(TEXT("(let a%d (+ a%d a%d))\n"), Step, Step - 1, Step - 1);
        }
        TestEqual(Seed.Left(12) + TEXT(" doubled past the limit stops the script"), Picks(Doubling + TEXT("(return 1)")), -1.0);
        TestEqual(TEXT("at its size, not the editor"), Code, FString(TEXT("SCRIPT_BUDGET")));
    }
    // A loop that plays the game was cut at its deadline with no word of how far it got.
    Picks(TEXT("(let n 3)\n(for i (range 5)\n  (let at (obj :place (list 1 2 3) :key \"a text\" :hit true))\n  (if (> i 1) (let x (/ 1 0))))"));
    TestEqual(TEXT("a run that stops"), Code, FString(TEXT("SCRIPT_TYPE")));
    const TSharedPtr<FJsonObject>* At = nullptr;
    if (TestTrue(TEXT("tells what its names held"), Held.IsValid() && Held->TryGetObjectField(TEXT("at"), At) && At))
    {
        TestEqual(TEXT("the loop's own"), Held->GetNumberField(TEXT("i")), 2.0);
        TestEqual(TEXT("one bound before the loop"), Held->GetNumberField(TEXT("n")), 3.0);
        TestTrue(TEXT("a place and a flag of an object"), (*At)->HasTypedField<EJson::Array>(TEXT("place")) && (*At)->HasTypedField<EJson::Boolean>(TEXT("hit")));
        TestFalse(TEXT("no text: it is masked only as a reply leaves"), (*At)->HasField(TEXT("key")));
    }
    // The editor stands still while plain lines run, with no call to rest at: they stop however far off the deadline is.
    TArray<McpGraphCode::FSExpr> One;
    FString Error;
    FRunLimits Far;
    Far.DeadlineSeconds = FPlatformTime::Seconds() + 100.0;
    Far.HoldSeconds = -3.0;
    const TSet<FString> None;
    FRunner Holding(*Subsystem, TEXT("script-hold-test"), nullptr, FMcpCapabilityPrincipal(), None, Far);
    TestTrue(TEXT("parses"), McpGraphCode::ParseSExpr(TEXT("(return 1)"), One, Error));
    TestFalse(TEXT("a script that held the editor too long stops"), Holding.Run(One));
    TestTrue(TEXT("and says so, not that its deadline passed: ") + Holding.Error, Holding.ErrorCode == TEXT("SCRIPT_DEADLINE") && Holding.Error.Contains(TEXT("held the editor")));
    for (const TCHAR* Mesh : {TEXT("SM_A"), TEXT("SM_B"), TEXT("SM_B"), TEXT("SM_C")})
    {
        Holding.Warn(FString::Printf(TEXT("line 3 (asset.import): /Game/Props/%s keeps the file's normals now."), Mesh));
    }
    Holding.Warn(TEXT("line 4 (asset.import): /Game/Props/SM_A keeps the file's normals now."));
    TestEqual(TEXT("what a loop's steps say alike is one line, with the others' names"), FString::Join(Holding.Warnings, TEXT("|")),
              FString(TEXT("line 3 (asset.import): /Game/Props/SM_A keeps the file's normals now. The same for: SM_B, SM_C|line 4 (asset.import): /Game/Props/SM_A keeps the file's normals now.")));
    FStep Moved;
    Moved.Line = 3;
    Moved.Capability = TEXT("a.move");
    Moved.bSuccess = true;
    FStep Looked = Moved;
    Looked.Line = 6;
    FStep Failed = Looked;
    Failed.bSuccess = false;
    Failed.ErrorCode = TEXT("NOT_FOUND");
    Failed.Message = TEXT("gone");
    TestEqual(TEXT("a loop of two calls is two rows, and its failure one"), FString::Join(StepRows({Moved, Looked, Moved, Looked, Moved, Failed}), TEXT("; ")),
              FString(TEXT("line 3 a.move ok x3; line 6 a.move ok x2; line 6 a.move NOT_FOUND: gone")));
    TArray<FStep> InARow;
    for (int32 Line = 1; Line < 6; ++Line)
    {
        InARow.Add_GetRef(Moved).Line = Line;
    }
    InARow.Append({Failed, Moved});
    TestEqual(TEXT("many good ones in a row are one, line 3 of which ran twice"), FString::Join(StepRows(InARow), TEXT("; ")), FString(TEXT("line 1 to line 5: 6 calls ok; line 6 a.move NOT_FOUND: gone")));
    return true;
}

// The end of the cancelled run, heard on a later tick (ten seconds at most), and judged.
DEFINE_LATENT_AUTOMATION_COMMAND_THREE_PARAMETER(FMcpScriptCancelHeard, FAutomationTestBase*, Test, TSharedRef<TArray<McpScript::FTrialOutcome>>, Heard, double, Until);

bool FMcpScriptCancelHeard::Update()
{
    if (Heard->Num() == 0 && FPlatformTime::Seconds() < Until)
    {
        return false;
    }
    FMcpResponseCaptureRegistry::Get().End(TEXT("script-cancel-test#step1"));
    if (Test->TestEqual(TEXT("the run ends, once"), Heard->Num(), 1))
    {
        Test->TestEqual(TEXT("as cancelled"), (*Heard)[0].ErrorCode, FString(TEXT("CANCELLED")));
        Test->TestFalse(TEXT("not as a script that ran"), (*Heard)[0].bRan);
    }
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpScriptCancelTest, "EngineWire.Scripts.Cancel",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A cancel stops a script that waits on a step, however much time it has left. The mark a cancel leaves with the queue goes
// as soon as its stop has run, before the run looks, so the stop marks the run itself.
bool FMcpScriptCancelTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpScript;
    UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!TestNotNull(TEXT("subsystem"), Subsystem))
    {
        return false;
    }
    const FString Id = TEXT("script-cancel-test");
    FRunLimits Limits;
    Limits.DeadlineSeconds = FPlatformTime::Seconds() + 60.0;
    const TSharedRef<FScriptRun> Run = MakeShared<FScriptRun>(*Subsystem, Id, nullptr, FMcpCapabilityPrincipal(), TSet<FString>(), Limits);
    const TSharedRef<TArray<FTrialOutcome>> Heard = MakeShared<TArray<FTrialOutcome>>();
    Run->Trial = MakeShared<FTrial>();
    Run->Trial->OnEnd = [this, Heard, Ended = TWeakPtr<FScriptRun>(Run)](const FTrialOutcome& Outcome)
    {
        Heard->Add(Outcome);
        const TSharedPtr<FScriptRun> Live = Ended.Pin();
        TestTrue(TEXT("the call it waited on is told as cancelled, not as out of time"), Live.IsValid() && StepRows(Live->Runner.Steps).Last().Contains(TEXT("CANCELLED")));
    };
    // As a pass leaves it at a step that answers later.
    FStep& Step = Run->Runner.Steps.AddDefaulted_GetRef();
    Step.Line = 1;
    Step.Capability = TEXT("control_actor.sample_motion");
    Run->Runner.Waiting = Id + TEXT("#step1");
    FMcpResponseCaptureRegistry::Get().Begin(Run->Runner.Waiting, false);
    Wait(*Subsystem, Run);
    TestTrue(TEXT("a cancel is taken as one that stops it"), Subsystem->ClaimAutomationRequestCancellation(Id));
    Subsystem->CancelAutomationRequest(Id);
    ADD_LATENT_AUTOMATION_COMMAND(FMcpScriptCancelHeard(this, Heard, FPlatformTime::Seconds() + 10.0));
    return true;
}
#endif
