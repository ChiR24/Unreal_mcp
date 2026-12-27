#include "Domains/Scripts/McpScript.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Core/Security/McpPrequeueGate.h"
#include "Components/SceneComponent.h"
#include "Editor.h"
#include "Engine/World.h"
#include "ScopedTransaction.h"
#include "EngineWireSubsystem.h"
#include "GameFramework/Actor.h"
#include "Misc/AutomationTest.h"
#include "Misc/ScopeExit.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpScriptTest, "EngineWire.Scripts.CheckAndRun",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Known answers: what the check refuses before anything runs, and a script with no capability call run to its result
// (it needs no restore point, gate or handler), again in a second pass as after a wait on a step, an expectation keeping
// the verdict its first pass gave.
bool FMcpScriptTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpScript;
    using McpGraphCode::FSExpr;
    const auto CodeOf = [](const FString& Text, const TSet<FString>& Allowed)
    {
        TArray<FSExpr> Forms;
        FString Error;
        FString Code = TEXT("PARSE");
        return McpGraphCode::ParseSExpr(Text, Forms, Error) && Check(Forms, Allowed, Error, Code) ? FString(TEXT("ok")) : Code;
    };
    const TSet<FString> None;
    TestEqual(TEXT("names bound in order"), CodeOf(TEXT("(let a 1)\n(return (+ a 2))"), None), FString(TEXT("ok")));
    TestEqual(TEXT("a name used before it is bound"), CodeOf(TEXT("(return b)"), None), FString(TEXT("SCRIPT_UNBOUND_NAME")));
    TestEqual(TEXT("a for variable is not bound after the loop"),
              CodeOf(TEXT("(for i (range 2) (let x i))\n(return i)"), None), FString(TEXT("SCRIPT_UNBOUND_NAME")));
    TestEqual(TEXT("a parameter the contract does not declare"), CodeOf(TEXT("(control_actor.list :colour 1)"), None),
              FString(TEXT("UNDECLARED_PARAMETER")));
    TestEqual(TEXT("a word that is none of a parameter's choices"), CodeOf(TEXT("(control_actor.spawn :actors (list) :report \"summary\")"), None), FString(TEXT("INVALID_PARAMETER_VALUE")));
    TestEqual(TEXT("one that is, and one worked out as it runs"), CodeOf(TEXT("(let how \"summary\")\n(control_actor.spawn :actors (list) :report \"failures\")\n(control_actor.spawn :actors (list) :report how)"), None), FString(TEXT("ok")));
    TestEqual(TEXT("an unknown capability"), CodeOf(TEXT("(control_actor.no_such_thing)"), None), FString(TEXT("UNKNOWN_CAPABILITY")));
    TestTrue(TEXT("told which one has that action, or what to search for"), UnknownCapability(TEXT("control_actor.get_property")).Contains(TEXT("inspect.get_property")) &&
             UnknownCapability(TEXT("control_actor.get_bounding_box")).Contains(TEXT("\"get bounding box\"")));
    TestEqual(TEXT("no script inside a script"), CodeOf(TEXT("(system_control.run_script :script \"(return 1)\")"), None),
              FString(TEXT("SCRIPT_STEP_REFUSED")));
    TestEqual(TEXT("undo, by an alias of its family"), CodeOf(TEXT("(control_editor.redo)"), None), FString(TEXT("SCRIPT_STEP_REFUSED")));
    TestEqual(TEXT("consent not listed"), CodeOf(TEXT("(control_actor.delete :actorName \"X\")"), None), FString(TEXT("CONSENT_NOT_LISTED")));
    TestEqual(TEXT("consent listed"), CodeOf(TEXT("(control_actor.delete :actorName \"X\")"), TSet<FString>{TEXT("control_actor.delete")}),
              FString(TEXT("ok")));
    // Consent a parameter raises is asked for as the capability's own is: a direct call that sends it needs a grant.
    const TCHAR* Runs = TEXT("(control_actor.sample_motion :actorName \"X\" :calls (list (obj :function \"Jump\")))");
    TestEqual(TEXT("a parameter that asks for consent, not listed"), CodeOf(Runs, None), FString(TEXT("CONSENT_NOT_LISTED")));
    TestEqual(TEXT("listed"), CodeOf(Runs, TSet<FString>{ResolveCapability(TEXT("control_actor.sample_motion"))}), FString(TEXT("ok")));
    TestEqual(TEXT("the capability without that parameter"), CodeOf(TEXT("(control_actor.sample_motion :actorName \"X\")"), None), FString(TEXT("ok")));
    const FString Write = TEXT("(blueprint.write_graph_from_code :blueprintPath \"/Game/B\" :code \"(event Go)\" :replace ");
    TestEqual(TEXT("replace true asks"), CodeOf(Write + TEXT("true)"), None), FString(TEXT("CONSENT_NOT_LISTED")));
    TestEqual(TEXT("replace false does not"), CodeOf(Write + TEXT("false)"), None), FString(TEXT("ok")));
    TestEqual(TEXT("a value not known before the run is taken to ask"), CodeOf(TEXT("(let all (== 1 1))\n") + Write + TEXT("all)"), None), FString(TEXT("CONSENT_NOT_LISTED")));
    TestEqual(TEXT("a folded alias pins its selector"), CodeOf(TEXT("(control_actor.find_by_name :name \"X\")"), None), FString(TEXT("ok")));
    TestEqual(TEXT("a compare takes two values, no more"), CodeOf(TEXT("(return (< 1 2 3))"), None), FString(TEXT("SCRIPT_INVALID")));
    TestEqual(TEXT("a sum takes more"), CodeOf(TEXT("(return (+ \"a\" 1 \"b\"))"), None), FString(TEXT("ok")));
    TestEqual(TEXT("an operator takes two values"), CodeOf(TEXT("(return (* 1))"), None), FString(TEXT("SCRIPT_INVALID")));
    TestEqual(TEXT("(if cond a b) is a value"), CodeOf(TEXT("(let a 1)\n(return (+ (if a 10 20) 1))"), None), FString(TEXT("ok")));
    TestEqual(TEXT("a value if needs its second value"), CodeOf(TEXT("(let x (if true 1))"), None), FString(TEXT("SCRIPT_INVALID")));
    TestEqual(TEXT("a value if takes two values, no more"), CodeOf(TEXT("(let x (if true 1 2 3))"), None), FString(TEXT("SCRIPT_INVALID")));
    TestEqual(TEXT("its second may stand in an (else ...)"), CodeOf(TEXT("(let x (if true 1 (else 2)))"), None), FString(TEXT("ok")));
    TestEqual(TEXT("names are checked in the value not picked too"), CodeOf(TEXT("(let x (if true 1 nobody))"), None),
              FString(TEXT("SCRIPT_UNBOUND_NAME")));
    TestEqual(TEXT("the statement if still needs no else"), CodeOf(TEXT("(if true (let x 1))"), None), FString(TEXT("ok")));
    TestEqual(TEXT("(map item list value) is a value"), CodeOf(TEXT("(let xs (map a (range 3) (+ a 1)))\n(return xs)"), None), FString(TEXT("ok")));
    TestEqual(TEXT("a map's item is not bound after it"), CodeOf(TEXT("(let xs (map a (range 3) a))\n(return a)"), None),
              FString(TEXT("SCRIPT_UNBOUND_NAME")));
    TestEqual(TEXT("a map takes a plain name"), CodeOf(TEXT("(let xs (map 1 (range 3) 2))"), None), FString(TEXT("SCRIPT_INVALID")));
    // Every name becomes an FName, whose 1023 characters a longer one overran, stopping the editor: refused at the parse.
    TestEqual(TEXT("a name longer than an FName holds is refused at the parse"),
              CodeOf(FString::Printf(TEXT("(let %s 1)"), *FString::ChrN(1100, TEXT('a'))), None), FString(TEXT("PARSE")));
    TArray<FSExpr> Lone;
    FString Why;
    FString WhyCode;
    TestTrue(TEXT("a value if without its second value is refused at its line, saying it needs both values"),
             McpGraphCode::ParseSExpr(TEXT("(let a 1)\n(let b (if a 2))"), Lone, Why) && !Check(Lone, None, Why, WhyCode) &&
             Why.StartsWith(TEXT("Line 2:")) && Why.Contains(TEXT("both values")));

    const auto Num = [](double Value) { return MakeShared<FJsonValueNumber>(Value); };
    const auto Str = [](const TCHAR* Value) { return MakeShared<FJsonValueString>(Value); };
    TestEqual(TEXT("+ joins text, whole numbers without a point"), Apply(TEXT("+"), Str(TEXT("Crate_")), Num(3))->AsString(), FString(TEXT("Crate_3")));
    TestTrue(TEXT("== by value"), Apply(TEXT("=="), Num(1), Num(1.0))->AsBool());
    TestFalse(TEXT("text is not a number"), Apply(TEXT("=="), Str(TEXT("1")), Num(1))->AsBool());
    TestTrue(TEXT("no division by zero"), !Apply(TEXT("/"), Num(1), Num(0)).IsValid() && !Apply(TEXT("%"), Num(1), Num(0)).IsValid());
    TestTrue(TEXT("% is the place in a row of three, for a number below zero too"), Apply(TEXT("%"), Num(7), Num(3))->AsNumber() == 1.0 && Apply(TEXT("%"), Num(-1), Num(3))->AsNumber() == 2.0);
    TestFalse(TEXT("an empty list is false"), IsTrue(MakeShared<FJsonValueArray>(TArray<TSharedPtr<FJsonValue>>())));

    UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    TArray<FSExpr> Forms;
    FString Error;
    if (!TestNotNull(TEXT("subsystem"), Subsystem) ||
        !TestTrue(TEXT("parses"), McpGraphCode::ParseSExpr(TEXT("(let a (+ 1 2))\n(let o (obj :n a :t \"x\"))\n"
                                                                 "(if (and (> a 2) (not false)) (return (list o.n (range 1 3))) (else (return 0)))"),
                                                            Forms, Error)))
    {
        return false;
    }
    FRunLimits Limits;
    Limits.DeadlineSeconds = FPlatformTime::Seconds() + 5.0;
    FRunner Runner(*Subsystem, TEXT("script-test"), nullptr, FMcpCapabilityPrincipal(), None, Limits);
    TestTrue(TEXT("runs"), Runner.Run(Forms));
    const TArray<TSharedPtr<FJsonValue>>* Returned = nullptr;
    TestTrue(TEXT("returns a list"), Runner.Returned.IsValid() && Runner.Returned->TryGetArray(Returned) && Returned->Num() == 2);
    if (Returned && Returned->Num() == 2)
    {
        TestEqual(TEXT("o.n read through the object"), (*Returned)[0]->AsNumber(), 3.0);
        TestEqual(TEXT("(range 1 3) is 1, 2"), (*Returned)[1]->AsArray().Num(), 2);
    }
    TestEqual(TEXT("no step was a call"), Runner.Steps.Num(), 0);

    // (if cond a b) as a value evaluates only the value it picks: the (/ 1 0) beside it would stop the script (SCRIPT_TYPE).
    const auto Picks = [&](const TCHAR* Text)
    {
        TArray<FSExpr> Script;
        FRunner Picker(*Subsystem, TEXT("script-test-if"), nullptr, FMcpCapabilityPrincipal(), None, Limits);
        double Picked = -1.0;
        if (McpGraphCode::ParseSExpr(Text, Script, Error) && Picker.Run(Script) && Picker.Returned.IsValid())
        {
            Picker.Returned->TryGetNumber(Picked);
        }
        return Picked;
    };
    TestEqual(TEXT("a true cond picks a, b never evaluated"), Picks(TEXT("(return (if (> 3 2) 200 (/ 1 0)))")), 200.0);
    TestEqual(TEXT("a false cond picks b, a never evaluated; an empty list is false, as for the statement if"),
              Picks(TEXT("(return (if (list) (/ 1 0) 50))")), 50.0);
    TestEqual(TEXT("a value if inside an operator"), Picks(TEXT("(let a 1)\n(return (+ (if (== a 1) 10 20) 1))")), 11.0);
    // A loop's lets bind nothing outside it, so no list could be gathered in one; map makes one value per item.
    TestEqual(TEXT("map collects one value per item"), Picks(TEXT("(let xs (map a (list 1 2 3) (* a 2)))\n(return (+ xs.0 xs.2))")), 8.0);
    TestEqual(TEXT("a map over no list stops the script"), Picks(TEXT("(return (map a 5 a))")), -1.0);
    // A reply's field is found wherever its contract puts it: folded under details when it is not declared, or moved out of there.
    const FString Replies = TEXT("(let r (obj :n 1 :details (obj :folded 7)))\n(let flat (obj :n 2))\n");
    TestEqual(TEXT("a field folded under details is read by its own name"), Picks(*(Replies + TEXT("(return r.folded)"))), 7.0);
    TestEqual(TEXT("and one that is not under details by the path through it"), Picks(*(Replies + TEXT("(return (+ r.details.n flat.details.n))"))), 3.0);
    TArray<FSExpr> Astray;
    FRunner Lost(*Subsystem, TEXT("script-test-lost"), nullptr, FMcpCapabilityPrincipal(), None, Limits);
    TestTrue(TEXT("a field in neither place stops the script"), McpGraphCode::ParseSExpr(*(Replies + TEXT("(let x r.nowhere)")), Astray, Error) && !Lost.Run(Astray));
    TestTrue(TEXT("naming the fields of both"), Lost.Error.EndsWith(TEXT("r has no nowhere; it has: details, folded, n.")));
    // What two reads found goes to one loop: + joins two lists, in order.
    TestEqual(TEXT("+ joins two lists"), Picks(TEXT("(let xs (+ (list 1 2) (list 30)))\n(return (+ xs.0 xs.2))")), 31.0);
    TestEqual(TEXT("a list and a number do not add"), Picks(TEXT("(return (+ (list 1) 2))")), -1.0);

    // What a rollback does not reach: the assets a step changed with no undo step, less those the run created (those
    // are the cleanupCall's). A step that leaves an undo step moves the stack's top, which is how it is told apart.
    FRunner Left(*Subsystem, TEXT("script-test-left"), nullptr, FMcpCapabilityPrincipal(), None, Limits);
    Left.NotUndone = {TEXT("/Game/Kept/BP_Door"), TEXT("/Game/Made/M_New")};
    const TSharedPtr<FJsonObject> UndoneReply = MakeShared<FJsonObject>();
    UndoneReply->SetArrayField(TEXT("assetsCreatedByRun"), {MakeShared<FJsonValueString>(TEXT("/Game/Made/M_New.M_New"))});
    const TSharedPtr<FJsonObject> FailReply = MakeShared<FJsonObject>();
    TestTrue(TEXT("a created asset is not listed as not undone"),
             LeftByRollback(Left, UndoneReply, FailReply) == TArray<FString>{TEXT("/Game/Kept/BP_Door")});
    TestEqual(TEXT("the rest goes on the reply"), FailReply->GetArrayField(TEXT("notUndone")).Num(), 1);
    const FGuid TopBefore = UndoTop();
    {
        FScopedTransaction Transaction(FText::FromString(TEXT("Mcp Script Test")));
        USceneComponent* Probe = NewObject<USceneComponent>(GetTransientPackage(), NAME_None, RF_Transactional);
        Probe->Modify();
        Probe->ComponentTags.Add(TEXT("McpScriptUndoTop"));
    }
    TestTrue(TEXT("a kept undo step moves the stack's top"), UndoTop().IsValid() && UndoTop() != TopBefore);

    // A pass after a wait on a step goes again from the first form: run twice, the runner rebuilds its values and
    // returns what it did the first time.
    FRunner Again(*Subsystem, TEXT("script-test-again"), nullptr, FMcpCapabilityPrincipal(), None, Limits);
    TestTrue(TEXT("a first pass runs"), Again.Run(Forms));
    TestTrue(TEXT("a second pass runs"), Again.Run(Forms));
    const TArray<TSharedPtr<FJsonValue>>* AgainReturned = nullptr;
    TestTrue(TEXT("and returns the same list"), Again.Returned.IsValid() && Again.Returned->TryGetArray(AgainReturned) && AgainReturned->Num() == 2);

    // An expectation an earlier pass judged is not judged again: a later pass takes the verdict it had, as the steps run
    // since may have changed what it read. Shown with an actor of this test's own that appears between two passes.
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    const FString Probe = TEXT("McpScriptMemoProbe_") + FGuid::NewGuid().ToString();
    TArray<FSExpr> Judged;
    if (TestNotNull(TEXT("editor world"), World) &&
        TestTrue(TEXT("parses an expectation"), McpGraphCode::ParseSExpr(FString::Printf(TEXT("(expect \"not %s exists\")\n(return 1)"), *Probe), Judged, Error)))
    {
        FRunner Twice(*Subsystem, TEXT("script-test-memo"), nullptr, FMcpCapabilityPrincipal(), None, Limits);
        TestTrue(TEXT("it holds while nothing has the name"), Twice.Run(Judged));
        FActorSpawnParameters Spawn;
        Spawn.Name = FName(*Probe);
        AActor* Actor = World->SpawnActor<AActor>(AActor::StaticClass(), FTransform::Identity, Spawn);
        FRunner Fresh(*Subsystem, TEXT("script-test-memo-fresh"), nullptr, FMcpCapabilityPrincipal(), None, Limits);
        TestFalse(TEXT("judged again once the actor is there, it fails"), Actor && Fresh.Run(Judged));
        TestEqual(TEXT("with EXPECTATION_FAILED"), Fresh.ErrorCode, FString(TEXT("EXPECTATION_FAILED")));
        TestTrue(TEXT("a later pass of the first run takes the verdict it had"), Twice.Run(Judged));
        TestTrue(TEXT("and runs on to its return"), Twice.Returned.IsValid() && Twice.Returned->Type == EJson::Number);
        if (Actor)
        {
            World->DestroyActor(Actor);
        }
    }

    // A condition on what the script holds is judged as it stands, true or false: a recipe's test of a call's own reply.
    TArray<FSExpr> Held;
    if (TestTrue(TEXT("parses a condition"), McpGraphCode::ParseSExpr(TEXT("(let r (obj :verdict \"pass\" :failed 0))\n(expect (== r.verdict \"pass\"))\n(expect (== r.failed 1))"), Held, Error)))
    {
        FRunner Cond(*Subsystem, TEXT("script-test-condition"), nullptr, FMcpCapabilityPrincipal(), None, Limits);
        TestFalse(TEXT("the false condition stops it"), Cond.Run(Held));
        TestEqual(TEXT("with EXPECTATION_FAILED"), Cond.ErrorCode, FString(TEXT("EXPECTATION_FAILED")));
        TestTrue(TEXT("on the line of the false one"), Cond.Error.Contains(TEXT("Line 3")));
    }

    // A step that answered later: the warnings the engine logged in its own brackets come with its reply, kept by line.
    {
        FRunLimits Soon;
        Soon.DeadlineSeconds = FPlatformTime::Seconds() + 5.0;
        FRunner Waited(*Subsystem, TEXT("script-test-waited"), nullptr, FMcpCapabilityPrincipal(), None, Soon);
        FStep& Step = Waited.Steps.AddDefaulted_GetRef();
        Step.Line = 2;
        Step.Capability = TEXT("asset.import");
        Waited.Waiting = TEXT("script-test-waited#step1");
        FMcpCapturedResponse Reply;
        Reply.bCaptured = Reply.bSuccess = Reply.bInRequest = true;
        Reply.Result = MakeShared<FJsonObject>();
        Reply.LoggedWarnings.Add(TEXT("[ensure] the engine noted a failed assumption of its own and carried on: UVs.IsValidIndex"));
        TestTrue(TEXT("the step that answered later succeeds"), Waited.Resume(Reply) && Step.bSuccess);
        TestEqual(TEXT("and its engine warning is the script's"), Waited.Warnings.Num(), 1);
        TestEqual(TEXT("by line"), Waited.Warnings.Num() == 1 ? Waited.Warnings[0] : FString(),
                  FString(TEXT("line 2 (asset.import): [ensure] the engine noted a failed assumption of its own and carried on: UVs.IsValidIndex")));
    }

    // Just past the deadline the plain lines still run, so a script whose steps are done keeps them; long past it nothing does.
    Limits.DeadlineSeconds = FPlatformTime::Seconds() - 0.5;
    FRunner Ending(*Subsystem, TEXT("script-test-ending"), nullptr, FMcpCapabilityPrincipal(), None, Limits);
    TestTrue(TEXT("a script past its steps ends"), Ending.Run(Forms));
    Limits.DeadlineSeconds = FPlatformTime::Seconds() - 10.0;
    FRunner Late(*Subsystem, TEXT("script-test-late"), nullptr, FMcpCapabilityPrincipal(), None, Limits);
    TestFalse(TEXT("a past deadline stops the script"), Late.Run(Forms));
    TestEqual(TEXT("with SCRIPT_DEADLINE"), Late.ErrorCode, FString(TEXT("SCRIPT_DEADLINE")));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpScriptDeferredStepTest, "EngineWire.Scripts.DeferredStepEnds",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A step still running at the script's deadline keeps its caller (its late work stays held to that caller's paths) only
// until the reply it still sends: that reply ends the call, unread and undelivered. Before, it was taken into a capture
// no one ended, so the caller stayed on record for good, and each such run held one of the editor's open calls.
bool FMcpScriptDeferredStepTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpScript;
    UEngineWireSubsystem* Subsystem = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!TestNotNull(TEXT("subsystem"), Subsystem))
    {
        return false;
    }
    FMcpResponseCaptureRegistry& Capture = FMcpResponseCaptureRegistry::Get();
    FMcpCapabilityPrincipal Caller;
    Caller.Identity = TEXT("test:deferred-step");
    const FString Late = TEXT("script-test-deferred#step1");
    const FString Over = TEXT("script-test-deferred#step2");
    ON_SCOPE_EXIT
    {
        for (const FString& Id : {Late, Over})
        {
            McpPrequeueGate::ForgetRequestPrincipal(Id);
            Capture.End(Id);
        }
    };
    const int32 OpenBefore = McpPrequeueGate::RememberedRequestPrincipals();
    FMcpCapabilityPrincipal Found;

    // As Dispatch leaves a step that answers later: its caller on record, its capture open, the run waiting on it.
    TestTrue(TEXT("the step's caller is kept"), McpPrequeueGate::RememberRequestPrincipal(Late, Caller));
    Capture.Begin(Late, false);
    FRunLimits Limits;
    Limits.DeadlineSeconds = FPlatformTime::Seconds() - 1.0;
    FRunner Runner(*Subsystem, TEXT("script-test-deferred"), nullptr, Caller, TSet<FString>(), Limits);
    FStep& Step = Runner.Steps.AddDefaulted_GetRef();
    Step.Line = 1;
    Step.Capability = TEXT("inspect.set_property");
    Runner.Waiting = Late;
    TestFalse(TEXT("none by the deadline: the run stops"), Runner.Resume(FMcpCapturedResponse()));
    TestEqual(TEXT("with SCRIPT_DEADLINE"), Runner.ErrorCode, FString(TEXT("SCRIPT_DEADLINE")));
    TestEqual(TEXT("the step STEP_DEFERRED"), Step.ErrorCode, FString(TEXT("STEP_DEFERRED")));
    TestTrue(TEXT("its caller is kept while it still works"), McpPrequeueGate::FindRequestPrincipal(Late, Found));
    TestTrue(TEXT("its capture stays open, so its reply reaches no transport"), Capture.IsCapturing(Late));

    Subsystem->SendAutomationResponse(nullptr, Late, true, TEXT("watched"), MakeShared<FJsonObject>());
    TestFalse(TEXT("its late reply ends the call: the caller is let go"), McpPrequeueGate::FindRequestPrincipal(Late, Found));
    TestFalse(TEXT("and the capture is gone"), Capture.IsCapturing(Late));
    TestFalse(TEXT("with no reply left behind"), Capture.HasReply(Late));

    // A step that answered just as it was given up is over: it ends at once.
    TestTrue(TEXT("a second step's caller is kept"), McpPrequeueGate::RememberRequestPrincipal(Over, Caller));
    Capture.Begin(Over, false);
    TestTrue(TEXT("its reply is held"), Capture.TryCapture(Over, true, TEXT("done"), MakeShared<FJsonObject>(), FString()));
    TestTrue(TEXT("given up with its reply in: over now"), Capture.Abandon(Over));
    TestFalse(TEXT("its capture is gone"), Capture.IsCapturing(Over));
    McpPrequeueGate::ForgetRequestPrincipal(Over);
    TestFalse(TEXT("a reply after that is no abandoned step's"), Capture.DropAbandoned(Over));

    TestEqual(TEXT("no call is left open"), McpPrequeueGate::RememberedRequestPrincipals(), OpenBefore);
    return true;
}
#endif
