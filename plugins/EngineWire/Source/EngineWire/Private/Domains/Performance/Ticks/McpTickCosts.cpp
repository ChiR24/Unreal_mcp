// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Performance/Ticks/McpTickCosts.h"

#include "Foundation/Diagnostics/McpWorldTickTimer.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "Foundation/Viewport/McpPlayerPicture.h"

#include "Components/ActorComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "HAL/PlatformTime.h"
#include "UObject/Stack.h"
#include "UObject/UObjectIterator.h"

namespace TickCostParts // named: a unity blob merges files, and anonymous helper names collide
{
constexpr int32 Rows = 12;
FMcpTickCosts* GProbe = nullptr; // one at a time: a second would time the first one's timing

struct FClass
{
    uint64 Cycles = 0;
    uint64 Unseen = 0;
    int32 Count = 0;
};

double PerFrame(uint64 Cycles, int32 Frames)
{
    return FMath::RoundToDouble(FPlatformTime::ToMilliseconds64(Cycles) / FMath::Max(1, Frames) * 1000.0) / 1000.0;
}

// Whether what an actor shows lies past an edge of the picture; one that shows nothing (a game manager) never does.
bool OutsidePicture(const UObject* Ticked, const FMatrix& Picture)
{
    const UActorComponent* Component = Cast<UActorComponent>(Ticked);
    const AActor* Actor = Component ? Component->GetOwner() : Cast<AActor>(Ticked);
    const FBox Box = Actor ? Actor->GetComponentsBoundingBox(true) : FBox(ForceInit);
    return Box.IsValid && McpPastPictureEdge(Box, Picture) != nullptr;
}
} // namespace TickCostParts

FMcpTickCosts::FMcpTickCosts()
{
    if (TickCostParts::GProbe)
    {
        return;
    }
    TickCostParts::GProbe = this;
    for (TObjectIterator<UBlueprintGeneratedClass> It; It; ++It)
    {
        UFunction* Event = It->FindFunctionByName(FName(TEXT("ReceiveTick")), EIncludeSuperFlag::ExcludeSuper);
        if (Event && !Event->HasAnyFunctionFlags(FUNC_Native) && Event->GetNativeFunc())
        {
            Runs.Add(Event, Event->GetNativeFunc());
            Events.Add(Event);
            Event->SetNativeFunc(&FMcpTickCosts::Timed);
        }
    }
}

FMcpTickCosts::~FMcpTickCosts()
{
    if (TickCostParts::GProbe != this)
    {
        return;
    }
    for (const TWeakObjectPtr<UFunction>& Event : Events)
    {
        if (UFunction* Function = Event.Get(true))
        {
            Function->SetNativeFunc(Runs.FindChecked(Function));
        }
    }
    TickCostParts::GProbe = nullptr;
}

void FMcpTickCosts::Timed(UObject* Context, FFrame& Stack, RESULT_DECL)
{
    FMcpTickCosts& Probe = *TickCostParts::GProbe;
    const FNativeFuncPtr Run = Probe.Runs.FindChecked(Stack.Node);
    if (!IsInGameThread())
    {
        Run(Context, Stack, RESULT_PARAM);
        return;
    }
    const FName Class = Context->GetClass()->GetFName();
    const uint64 From = FPlatformTime::Cycles64();
    Run(Context, Stack, RESULT_PARAM);
    FSpent& Row = Probe.Spent.FindOrAdd(Context);
    Row.Class = Class;
    Row.Cycles += FPlatformTime::Cycles64() - From;
}

void FMcpTickCosts::DescribeInto(const TSharedRef<FJsonObject>& Result, const UWorld* World, int32 Frames) const
{
    using namespace TickCostParts;
    if (GProbe != this)
    {
        McpHandlerUtils::AppendWarning(Result, TEXT("No tickCosts: the Event Ticks are timed for one benchmark at a time, and another was running. Send this one again."));
        return;
    }
    FMatrix Picture;
    const bool bPicture = McpPlayerPicture(World, Picture);
    uint64 All = 0;
    TMap<FName, FClass> Classes;
    const bool bHeld = McpCapabilityPrincipal::ActiveRequestIsPathRestricted();
    for (const TPair<TWeakObjectPtr<UObject>, FSpent>& One : Spent)
    {
        // A caller held to content paths hears of its own alone: another team's Blueprint, or a copy in that team's level,
        // is neither named, counted nor in the sum.
        const UObject* Ticked = One.Key.Get();
        if (bHeld && (!Ticked || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Ticked) ||
                      !McpCapabilityPrincipal::ActiveRequestPermitsReferenceTo(Ticked->GetClass())))
        {
            continue;
        }
        FClass& Class = Classes.FindOrAdd(One.Value.Class);
        ++Class.Count;
        Class.Cycles += One.Value.Cycles;
        Class.Unseen += bPicture && OutsidePicture(Ticked, Picture) ? One.Value.Cycles : 0;
        All += One.Value.Cycles;
    }
    Classes.ValueSort([](const FClass& A, const FClass& B) { return A.Cycles > B.Cycles; });
    TArray<TSharedPtr<FJsonValue>> Costs;
    for (const TPair<FName, FClass>& One : Classes)
    {
        if (Costs.Num() == Rows)
        {
            break;
        }
        const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("class"), One.Key.ToString());
        Row->SetNumberField(TEXT("count"), One.Value.Count);
        Row->SetNumberField(TEXT("ms"), PerFrame(One.Value.Cycles, Frames));
        if (bPicture)
        {
            Row->SetNumberField(TEXT("outsidePictureMs"), PerFrame(One.Value.Unseen, Frames));
        }
        Costs.Add(MakeShared<FJsonValueObject>(Row));
    }
    const double WorldTickMs = McpWorldTickTimer::AverageMs(World);
    if (WorldTickMs >= 0.0)
    {
        Result->SetNumberField(TEXT("worldTickMs"), WorldTickMs);
    }
    Result->SetNumberField(TEXT("blueprintTickMs"), PerFrame(All, Frames));
    Result->SetNumberField(TEXT("tickingClasses"), Classes.Num());
    Result->SetArrayField(TEXT("tickCosts"), Costs);
}
