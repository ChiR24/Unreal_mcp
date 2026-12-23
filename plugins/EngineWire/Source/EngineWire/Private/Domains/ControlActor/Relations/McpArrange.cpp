// Copyright (c) 2025 EngineWire Contributors
//
// control_actor arrange_by_relations (McpRelations.h): actors moved until the relations asked hold, overlapping
// nothing, in one undo step. Relations are written as execute's expect writes them (Lamp on Table, Chair facing Table,
// Shelf against Wall, Chair nextTo Table, Rug inside Room, Lamp near Sofa within 50). The movers are actorNames, else
// every relation's subject; the rest of the scene around them stays put and is kept clear of. The plan starts from
// where the actors stand (McpArrange.h), so a caller's rough placement is kept wherever it already fits; the engine
// then judges each relation as expect does. The anneal runs off the game thread (McpArrangeJob.h).

#include "Domains/ControlActor/Relations/McpArrange.h"

#include "Domains/ControlActor/Relations/McpArrangeJob.h"

#include "Algo/Find.h"
#include "Domains/ControlActor/McpActorSupport.h"
#include "Domains/ControlActor/Placement/Fix/McpPlacementFix.h"
#include "Domains/ControlActor/Placement/McpPlacementMount.h"
#include "Domains/ControlActor/Relations/McpRelations.h"
#include "Foundation/BridgeHelpers/Actors/McpActorMove.h"
#include "Foundation/Solvers/Pratt/McpPratt.h"
#include "HAL/PlatformTime.h"
#include "Misc/Crc.h"

namespace McpRelations
{
namespace
{
constexpr int32 ArrangeMaxGoals = 32;
constexpr double ArrangeSeconds = 8.0; // of annealing: the reply comes well inside the client's 30 s
constexpr double ArrangeReach = 400.0; // cm around the named actors whose scene is kept clear of
const TCHAR* const ArrangeKinds[] = {TEXT("on"), TEXT("inside"), TEXT("nextTo"), TEXT("against"), TEXT("facing"), TEXT("near")};

// Each relation parsed and its two actors found; OutError names the first that is no relation between two actors.
bool ReadAsked(const TArray<FString>& Texts, TFunctionRef<AActor*(const FString&)> Find, TArray<FArrangeAsked>& Out,
               TArray<FString>& OutMissing, FString& OutError)
{
    for (int32 Index = 0; Index < Texts.Num(); ++Index)
    {
        TSharedPtr<McpPratt::FNode> Root;
        FString Why;
        const bool bParsed = McpPratt::Parse(Texts[Index], Root, Why);
        const bool bRelation = bParsed && Root->Args.Num() >= 2 && Root->Args[0]->Path.Num() == 1 && Root->Args[1]->Path.Num() == 1 &&
            Algo::FindByPredicate(ArrangeKinds, [&Root](const TCHAR* Kind) { return Root->Op == Kind; }) != nullptr;
        if (!bRelation)
        {
            const FString What = bParsed ? FString(TEXT("is no relation between two actors: write A on B, A inside B, A nextTo B, "
                                                        "A against B, A facing B or A near B within 50."))
                                         : TEXT("does not parse: ") + Why;
            OutError = FString::Printf(TEXT("relations[%d] '%s' %s"), Index, *Texts[Index], *What);
            return false;
        }
        FArrangeAsked& Asked = Out.AddDefaulted_GetRef();
        Asked.Text = Texts[Index];
        Asked.Kind = Root->Op;
        Asked.Subject = Find(Root->Args[0]->Path[0]);
        Asked.Object = Find(Root->Args[1]->Path[0]);
        Asked.Within = Root->Args.Num() > 2 ? Root->Args[2]->Number : 100.0;
        for (const TPair<AActor*, int32>& Side : {TPair<AActor*, int32>(Asked.Subject, 0), TPair<AActor*, int32>(Asked.Object, 1)})
        {
            if (!Side.Key)
            {
                OutMissing.AddUnique(Root->Args[Side.Value]->Path[0]);
            }
        }
        if (Asked.Subject && Asked.Subject == Asked.Object)
        {
            OutError = FString::Printf(TEXT("relations[%d] '%s' relates an actor to itself."), Index, *Texts[Index]);
            return false;
        }
    }
    return true;
}

// What an item draws, measured in its own turned frame (its yaw only: pitch and roll stay as they are).
McpArrange::FBody BodyOf(const FItem& Item, bool bMover)
{
    AActor* Actor = Item.Actor;
    const FRotator Rotation = Actor->GetActorRotation();
    FBox Local = McpPlacement::DrawnBoundsIn(*Actor, FTransform(FRotator(0.0, Rotation.Yaw, 0.0), Actor->GetActorLocation()));
    if (!Local.IsValid)
    {
        Local = Item.Box.ShiftBy(-Actor->GetActorLocation());
    }
    McpArrange::FBody Body;
    Body.Actor = Actor;
    Body.Shape = Item.Shape;
    Body.Location = Actor->GetActorLocation();
    Body.Yaw = FMath::DegreesToRadians(Rotation.Yaw);
    Body.LocalCenter = Local.GetCenter();
    Body.Half = Local.GetExtent();
    Body.Seed = Body.Location;
    Body.SeedYaw = Body.Yaw;
    Body.bMover = bMover;
    return Body;
}
} // namespace

uint32 SceneOf(const FArrangeJob& Job, TArray<FItem>* OutItems, int32* OutInScope)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    for (const AActor* Actor : Job.Involved)
    {
        if (!World || McpHandlerUtils::IsPlaySessionRunning() || !IsValid(Actor)) return 0;
    }
    FBox Around(ForceInit);
    for (AActor* Actor : Job.Involved) Around += McpPlacement::DrawnBounds(*Actor);
    int32 InScope = 0;
    // The nearest 400 within reach; the commit reply says when more were there (sceneTruncated).
    TArray<FItem> Items = CollectItems(World, Job.Involved, true, Around.GetCenter(), Around.GetExtent().Size() + ArrangeReach, 400, InScope);
    if (OutInScope) *OutInScope = InScope;
    // Each item where it stands and what it draws, to the millimetre.
    uint32 Out = 1;
    for (const FItem& Item : Items)
    {
        Out = HashCombine(Out, GetTypeHash(Item.Actor));
        const FTransform Transform = Item.Actor->GetActorTransform();
        for (const FVector& V : {Transform.GetLocation(), Transform.GetRotation().Euler(), Item.Box.Min, Item.Box.Max})
        {
            for (const double Value : {V.X, V.Y, V.Z}) Out = HashCombine(Out, GetTypeHash(FMath::RoundToInt64(Value * 10.0)));
        }
    }
    if (OutItems) *OutItems = MoveTemp(Items);
    return Out;
}

bool StartArrange(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedRef<FArrangeJob, ESPMode::ThreadSafe>& Job)
{
    const double Read = FPlatformTime::Seconds();
    TArray<FItem> Items;
    Job->Snapshot = SceneOf(*Job, &Items, &Job->InScope);
    Job->Considered = Items.Num();
    if (Job->Snapshot == 0)
    {
        Bridge.SendAutomationError(Socket, RequestId, TEXT("An actor a relation names was deleted, or Play In Editor started, before the plan was made."), TEXT("ACTOR_NOT_FOUND"));
        return false;
    }
    Job->Bodies.Reset();
    Job->Goals.Reset();
    TMap<AActor*, int32> IndexOf;
    for (const FItem& Item : Items)
    {
        if (!Item.bGround || Job->Involved.Contains(Item.Actor)) // the ground is under everything: only a named one is a body
        {
            IndexOf.Add(Item.Actor, Job->Bodies.Add(BodyOf(Item, Job->Movers.Contains(Item.Actor))));
        }
    }
    for (AActor* Actor : Job->Involved)
    {
        if (!IndexOf.Contains(Actor))
        {
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("'%s' draws nothing here (hidden, a light or a "
                "volume), so nothing can stand on, beside or in it."), *McpActorRef(Actor)), TEXT("INVALID_ARGUMENT"));
            return false;
        }
    }
    for (const FArrangeAsked& One : Job->Asked) Job->Goals.Add({IndexOf[One.Subject], IndexOf[One.Object], One.Kind, One.Within});
    Job->Keep = MakeUnique<TArray<TStrongObjectPtr<UObject>>>();
    for (const McpArrange::FBody& Body : Job->Bodies) Job->Keep->Emplace(Body.Actor);
    Job->ReadMs += (FPlatformTime::Seconds() - Read) * 1000.0;
    const int32 Steps = FMath::Clamp(4000 * Job->Movers.Num(), 4000, 60000);
    const TWeakObjectPtr<UEngineWireSubsystem> WeakBridge(&Bridge);
    McpAnytime::Launch(
        Job->Meter, {RequestId, TEXT("control_actor arrange_by_relations")},
        [Job, Steps]() {
            Job->Solve = McpArrange::Solve(Job->Bodies, Job->Goals, Job->Seed, Steps, ArrangeSeconds);
            Job->SolvedAt = FPlatformTime::Seconds();
        },
        [Job, WeakBridge, RequestId, Socket]() {
            if (UEngineWireSubsystem* Owner = WeakBridge.Get()) CommitArrange(*Owner, RequestId, Socket, Job);
            Job->Keep.Reset();
        });
    return true;
}

bool HandleArrangeByRelations(UEngineWireSubsystem* Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
                              TSharedPtr<FMcpBridgeWebSocket> Socket, TFunctionRef<AActor*(const FString&)> Find)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World || McpHandlerUtils::IsPlaySessionRunning())
    {
        Bridge->SendAutomationError(Socket, RequestId, TEXT("Needs the editor world with Play In Editor stopped."), TEXT("NO_WORLD"));
        return true;
    }
    const TArray<FString> Texts = McpHandlerUtils::GetStringArrayField(Payload, TEXT("relations"));
    TArray<FArrangeAsked> Asked;
    TArray<FString> Missing;
    FString Error = Texts.Num() == 0 || Texts.Num() > ArrangeMaxGoals
        ? FString::Printf(TEXT("relations lists 1 to %d relations, such as [\"Lamp on Table\", \"Chair facing Table\"]."), ArrangeMaxGoals)
        : FString();
    if (!Error.IsEmpty() || !ReadAsked(Texts, Find, Asked, Missing, Error))
    {
        Bridge->SendAutomationError(Socket, RequestId, Error, TEXT("INVALID_ARGUMENT"));
        return true;
    }
    TArray<AActor*> Named;
    const bool bNamed = McpResolveActorNames(Payload, Find, Named, Missing);
    if (Missing.Num() > 0)
    {
        TSharedPtr<FJsonObject> Details = McpHandlerUtils::CreateResultObject();
        Details->SetArrayField(TEXT("missing"), McpHandlerUtils::ToJsonStringArray(Missing));
        SendStandardErrorResponse(Bridge, Socket, RequestId, TEXT("ACTOR_NOT_FOUND"),
            FString::Printf(TEXT("No actor is named %s; nothing moved."), *FString::Join(Missing, TEXT(", "))), Details);
        return true;
    }
    TSet<AActor*> Involved(Named);
    TArray<AActor*> Candidates = Named;
    for (const FArrangeAsked& One : Asked)
    {
        Involved.Add(One.Subject);
        Involved.Add(One.Object);
        if (!bNamed)
        {
            Candidates.AddUnique(One.Subject);
        }
    }
    TSet<AActor*> Movers;
    TArray<TSharedPtr<FJsonValue>> Skipped;
    for (AActor* Actor : Candidates)
    {
        const FString Why = McpPlacementFix::PinnedReason(Actor);
        if (Why.IsEmpty())
        {
            Movers.Add(Actor);
            continue;
        }
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("actorName"), McpActorRef(Actor));
        Row->SetStringField(TEXT("reason"), Why);
        Skipped.Add(MakeShared<FJsonValueObject>(Row));
    }
    if (Movers.Num() == 0)
    {
        TSharedPtr<FJsonObject> Details = McpHandlerUtils::CreateResultObject();
        Details->SetArrayField(TEXT("skipped"), Skipped);
        SendStandardErrorResponse(Bridge, Socket, RequestId, TEXT("NOTHING_TO_MOVE"),
            TEXT("Every actor that would move is pinned (skipped says why); nothing moved."), Details);
        return true;
    }
    const TSharedRef<FArrangeJob, ESPMode::ThreadSafe> Job = MakeShared<FArrangeJob, ESPMode::ThreadSafe>();
    Job->Start = FPlatformTime::Seconds();
    Job->Texts = Texts;
    Job->Asked = MoveTemp(Asked);
    Job->Involved = MoveTemp(Involved);
    Job->Movers = MoveTemp(Movers);
    Job->Skipped = MoveTemp(Skipped);
    Payload->TryGetBoolField(TEXT("dryRun"), Job->bDryRun);
    Job->Seed = int32(FCrc::StrCrc32(*FString::Join(Texts, TEXT("|"))) & 0x7fffffff);
    StartArrange(*Bridge, RequestId, Socket, Job);
    return true;
}
} // namespace McpRelations
