// Copyright (c) 2025 EngineWire Contributors
//
// One assertion judged against the editor. not, and, or combine verdicts three-valued (an unknown part leaves the
// whole unknown unless the rest decides it). Relations go to McpRelations::JudgePair, comparisons read the actor's
// transform or a reflected property (the resolver get_property uses), and visible runs explain_visible for its cause.

#include "Domains/Debug/Contracts/McpContracts.h"
#include "Domains/Debug/Contracts/McpContractsVerdict.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Domains/ControlActor/Relations/McpRelations.h"
#include "Domains/Debug/Explain/McpExplain.h"
#include "Components/Widget.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPAssetLoad.h"
#include "Foundation/BridgeHelpers/Properties/McpNestedPropPath.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"
#include "GameFramework/Actor.h"
#include "Misc/PackageName.h"

namespace McpContracts
{
namespace
{
// Whether an actor is drawn, from the explain tree inspect explain_visible runs, with its fix. Visible means drawn:
// the checks that depend on where the camera stands (view, drawDistance, nearClip, inView, sightLines, ownerSee) do
// not decide it.
FVerdict Drawn(AActor* Actor)
{
    UEngineWireSubsystem* Bridge = GEditor ? GEditor->GetEditorSubsystem<UEngineWireSubsystem>() : nullptr;
    if (!Bridge)
    {
        return Unknown(TEXT("the plugin's subsystem is not running"));
    }
    const FString Id = FGuid::NewGuid().ToString();
    TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
    Payload->SetStringField(TEXT("actorName"), Actor->GetName());
    const FMcpCapturedResponse Reply = McpCaptureResponse(Id, [&] {
        McpExplain::Handle(*Bridge, Id, TEXT("explain_visible"), Payload, nullptr);
    });
    static const TSet<FString> CameraChecks = {TEXT("view"), TEXT("drawDistance"), TEXT("nearClip"), TEXT("inView"),
                                               TEXT("sightLines"), TEXT("ownerSee")};
    const TArray<TSharedPtr<FJsonValue>>* Causes = nullptr;
    if (Reply.Result.IsValid() && Reply.Result->TryGetArrayField(TEXT("causes"), Causes))
    {
        for (const TSharedPtr<FJsonValue>& Value : *Causes)
        {
            const TSharedPtr<FJsonObject> Cause = Value->AsObject();
            FString Check, Detail;
            if (Cause->TryGetStringField(TEXT("check"), Check) && !CameraChecks.Contains(Check) && Cause->TryGetStringField(TEXT("detail"), Detail))
            {
                const TSharedPtr<FJsonObject>* Fix = nullptr;
                Cause->TryGetObjectField(TEXT("nextCall"), Fix);
                return Decide(false, Detail, Fix ? *Fix : nullptr);
            }
        }
    }
    return Reply.Result.IsValid() ? Decide(true, TEXT("it is drawn (whether the camera sees it is not judged)")) : Unknown(Reply.Message);
}

FVerdict JudgePredicate(const McpPratt::FNode& Node)
{
    const McpPratt::FNode& Subject = *Node.Args[0];
    if (Node.Op == TEXT("compiles"))
    {
        FString Normalized, Error;
        UBlueprint* Blueprint = LoadBlueprintAsset(Text(Subject), Normalized, Error);
        if (!Blueprint)
        {
            return Decide(false, FString::Printf(TEXT("no Blueprint at '%s': %s"), *Text(Subject), *Error));
        }
        TSharedPtr<FJsonObject> Params = MakeShared<FJsonObject>();
        Params->SetStringField(TEXT("blueprintPath"), Blueprint->GetPathName());
        if (Blueprint->Status == BS_Dirty || Blueprint->Status == BS_Unknown || Blueprint->bBeingCompiled)
        {
            FVerdict Out = Unknown(TEXT("it changed since its last compile: compile it, then judge again"));
            Out.NextCall = McpHandlerUtils::MakeExecuteCall(TEXT("manage_blueprint"), TEXT("compile"), Params);
            return Out;
        }
        return Decide(Blueprint->Status != BS_Error, Blueprint->Status == BS_Error ? TEXT("its last compile failed")
                      : Blueprint->Status == BS_UpToDateWithWarnings ? TEXT("compiled, with warnings") : TEXT("compiled"),
                      McpHandlerUtils::MakeExecuteCall(TEXT("manage_blueprint"), TEXT("compile"), Params));
    }
    FVerdict Missing;
    AActor* Actor = McpHandlerUtils::FindActorByName(Subject.Path.Num() > 0 ? Subject.Path[0] : FString());
    if (Node.Op == TEXT("exists"))
    {
        const FString Path = Text(Subject);
        const bool bAsset = !Actor && Path.StartsWith(TEXT("/")) && FPackageName::DoesPackageExist(FPackageName::ObjectPathToPackageName(Path));
        return Decide(Actor || bAsset, Actor ? FString::Printf(TEXT("'%s' is an actor in the level"), *Path)
                      : bAsset ? FString::Printf(TEXT("'%s' is an asset"), *Path) : FString::Printf(TEXT("nothing is named '%s'"), *Path));
    }
    Actor = Actor ? Actor : NamedActor(Subject, Missing);
    int32 Consumed = 0;
    FString Why;
    // A widget the game shows is visible when it is drawn, hidden when it is not (McpContractsWidget.cpp).
    UWidget* Widget = Actor ? nullptr : Cast<UWidget>(FindPlayWidget(McpHandlerUtils::GetPlayOrEditorWorld(), Subject.Path, Consumed, Why));
    if (Widget && Consumed == Subject.Path.Num())
    {
        const bool bShown = WidgetShown(*Widget, Why);
        return Decide(bShown == (Node.Op == TEXT("visible")), Why);
    }
    if (!Actor)
    {
        return Missing;
    }
    const bool bHidden = Actor->IsHidden() || Actor->IsHiddenEd();
    if (Node.Op == TEXT("hidden"))
    {
        return Decide(bHidden, bHidden ? TEXT("it is hidden") : TEXT("it is not hidden"));
    }
    return Drawn(Actor); // visible
}
} // namespace

FVerdict Judge(const TSharedPtr<McpPratt::FNode>& Node, UWorld* World, const TArray<FString>* Warnings)
{
    if (!Node.IsValid())
    {
        return Unknown(TEXT("nothing to judge"));
    }
    const FString& Op = Node->Op;
    if (Op == TEXT("inPlay"))
    {
        // About the running game alone: outside it, left to the Play test the call keeps.
        if (World && World->IsGameWorld())
        {
            return Judge(Node->Args[0], World, Warnings);
        }
        FVerdict Deferred;
        Deferred.Verdict = TEXT("deferred");
        Deferred.Actual = TEXT("judged in the running game only (the call's Play test judges it: control_editor run_play_tests)");
        return Deferred;
    }
    if (Op == TEXT("at") || Op == TEXT("during") || Op == TEXT("eventually"))
    {
        // A window of Play time: judged by a Play test at its samples in the window, idle at the others.
        double Now = 0.0;
        if (!PlayClock(Now))
        {
            FVerdict Deferred;
            Deferred.Verdict = TEXT("deferred");
            Deferred.Actual = TEXT("judged over the running game's time (the call's Play test judges it: control_editor run_play_tests)");
            return Deferred;
        }
        const double From = Node->Args[0]->Number, To = Op == TEXT("at") ? TNumericLimits<double>::Max() : Node->Args[1]->Number;
        if (Now + 1e-6 < From || Now > To + 1e-6)
        {
            FVerdict Idle;
            Idle.Verdict = NotInWindow;
            Idle.Actual = FString::Printf(TEXT("not judged at %.2f s, outside its window from %g s"), Now, From);
            return Idle;
        }
        return Judge(Node->Args[2], World, Warnings);
    }
    const bool bComparison = Op == TEXT("in") || Op == TEXT("==") || Op == TEXT("!=") || Op == TEXT("<") || Op == TEXT("<=") || Op == TEXT(">") || Op == TEXT(">=");
    // A count of log lines, bare or compared; not, and, or over one combine its verdict like any other clause's.
    if (Op == TEXT("logged") || (bComparison && Node->Args.Num() > 0 && Node->Args[0].IsValid() && Node->Args[0]->Op == TEXT("logged")))
    {
        return JudgeLogged(*Node, World);
    }
    if (Op == TEXT("not"))
    {
        FVerdict Inner = Judge(Node->Args[0], World, Warnings);
        Inner.Verdict = Inner.Verdict == TEXT("ok") ? TEXT("failed") : Inner.Verdict == TEXT("failed") ? TEXT("ok") : Inner.Verdict;
        Inner.NextCall = nullptr; // a fix for the inner assertion would undo what not asks for
        return Inner;
    }
    if (Op == TEXT("and") || Op == TEXT("or"))
    {
        // Three-valued: a side that decides it (failed for and, ok for or) wins; else an unknown side leaves it unknown.
        const FString Decisive = Op == TEXT("and") ? TEXT("failed") : TEXT("ok");
        const FVerdict Left = Judge(Node->Args[0], World, Warnings);
        // A window not open now asks nothing of this sample: the other side decides it.
        if (Left.Verdict == NotInWindow)
        {
            return Judge(Node->Args[1], World, Warnings);
        }
        if (Left.Verdict == Decisive)
        {
            return Left;
        }
        const FVerdict Right = Judge(Node->Args[1], World, Warnings);
        if (Right.Verdict == Decisive)
        {
            return Right;
        }
        if (Right.Verdict == NotInWindow)
        {
            return Left;
        }
        // Neither side decides it: a side that could not be judged (unknown), then one judged later (deferred), keeps
        // the whole from reading as held when only the other side was.
        for (const TCHAR* Undecided : {TEXT("unknown"), TEXT("deferred")})
        {
            if (Left.Verdict == Undecided || Right.Verdict == Undecided)
            {
                return Left.Verdict == Undecided ? Left : Right;
            }
        }
        return Right;
    }
    if (Op == TEXT("noWarnings"))
    {
        return !Warnings ? Unknown(TEXT("there is no reply to read yet"))
            : Decide(Warnings->Num() == 0, Warnings->Num() == 0 ? TEXT("the reply has no warnings") : (*Warnings)[0]);
    }
    if (Op == TEXT("looksLike"))
    {
        // Camera looksLike Look within N: what the camera sees now against the kept look, by mean FLIP error.
        if (!World)
        {
            return Unknown(TEXT("no world is open"));
        }
        FString Actual;
        bool bUnknown = true;
        TSharedPtr<FJsonObject> NextCall;
        const double Within = Node->Args.Num() > 2 ? Node->Args[2]->Number : McpLook::DefaultThreshold;
        const bool bOk = McpLook::JudgeLooksLike(World, Text(*Node->Args[0]), Text(*Node->Args[1]), Within, Actual, bUnknown, NextCall);
        FVerdict Out = bUnknown ? Unknown(Actual) : Decide(bOk, Actual, NextCall);
        Out.NextCall = bUnknown ? NextCall : Out.NextCall; // unknown for want of the look: capture it first
        return Out;
    }
    if (Op == TEXT("on") || Op == TEXT("inside") || Op == TEXT("nextTo") || Op == TEXT("against") || Op == TEXT("facing") || Op == TEXT("near"))
    {
        FVerdict Missing;
        AActor* Subject = NamedActor(*Node->Args[0], Missing);
        AActor* Object = Subject ? NamedActor(*Node->Args[1], Missing) : nullptr;
        if (!Subject || !Object || !World)
        {
            return World ? Missing : Unknown(TEXT("no world is open"));
        }
        FString Actual;
        TSharedPtr<FJsonObject> NextCall;
        const double Within = Node->Args.Num() > 2 ? Node->Args[2]->Number : -1.0;
        const bool bOk = McpRelations::JudgePair(World, Subject, Op, Object, Within, Actual, NextCall);
        return Decide(bOk, Actual, NextCall);
    }
    if (bComparison)
    {
        return JudgeComparison(*Node);
    }
    return JudgePredicate(*Node);
}
} // namespace McpContracts
