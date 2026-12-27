#include "Domains/Play/Through/McpPlayThroughRun.h"

#include "Domains/ControlEditor/McpEditorSupport.h"
#include "Domains/Play/McpPlaySession.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "GameFramework/PlayerController.h"
#include "InputCoreTypes.h"

namespace McpPlayThrough
{
namespace RunParts
{
constexpr double MaxRealSeconds = 280.0; // a call lasts 300 at most
constexpr int32 MaxStops = 24;
constexpr int32 MaxKeys = 8;
constexpr int32 MaxPath = 60;

bool Send(const FString& Key, bool bDown)
{
    bool bOk = false, bRouted = false, bPIE = false, bSlate = false;
    FString Unused;
    SimulateEditorInputForMcp(bDown ? TEXT("key_down") : TEXT("key_up"), Key, MakeShared<FJsonObject>(), bOk, bRouted, bPIE, bSlate,
                              Unused, EMcpKeyTarget::Game);
    return bRouted;
}

void Press(FKeyInUse& Key, double Clock, UWorld* World)
{
    const APlayerController* Player = World->GetFirstPlayerController();
    // A level opened anew holds no key, and one that shows a menu lets go of them all; a finger on the key presses on.
    const bool bLost = Key.World.Get() != World || (Key.Every <= 0.0 && Clock >= Key.DownAt + 0.5 && Player && !Player->IsInputKeyDown(FKey(*Key.Key)));
    if (Key.DownAt >= 0.0 && bLost)
    {
        Key.DownAt = -1.0;
    }
    else if (Key.DownAt >= 0.0 && Key.Every > 0.0 && Clock >= Key.DownAt + Key.Hold && GFrameCounter >= Key.DownFrame + 2)
    {
        Send(Key.Key, false);
        Key.DownAt = -1.0;
        return;
    }
    if (Key.DownAt < 0.0 && Clock >= Key.NextAt)
    {
        Key.bReached |= Send(Key.Key, true);
        Key.World = World;
        Key.DownAt = Clock;
        Key.DownFrame = GFrameCounter;
        Key.NextAt = Clock + Key.Every;
    }
}
} // namespace RunParts

FString TakeKeys(const TSharedPtr<FJsonObject>& Payload, TArray<FKeyInUse>& Out)
{
    using namespace RunParts;
    for (const FString& Key : McpHandlerUtils::GetStringArrayField(Payload, TEXT("hold")))
    {
        Out.AddDefaulted_GetRef().Key = Key;
    }
    const TArray<TSharedPtr<FJsonValue>>* Taps = nullptr;
    for (const TSharedPtr<FJsonValue>& Each : Payload->TryGetArrayField(TEXT("tap"), Taps) && Taps ? *Taps : TArray<TSharedPtr<FJsonValue>>())
    {
        const TSharedPtr<FJsonObject>* Tap = nullptr;
        const TSharedPtr<FJsonObject> Said = Each.IsValid() && Each->TryGetObject(Tap) && Tap ? *Tap : MakeShared<FJsonObject>();
        FKeyInUse& Key = Out.AddDefaulted_GetRef();
        if (Tap)
        {
            Said->TryGetStringField(TEXT("key"), Key.Key);
        }
        else if (Each.IsValid())
        {
            Each->TryGetString(Key.Key); // "SpaceBar" alone is a tap as well
        }
        Key.Every = FMath::Clamp(GetJsonNumberField(Said, TEXT("everySeconds"), 1.2), 0.1, 60.0);
        Key.Hold = FMath::Clamp(GetJsonNumberField(Said, TEXT("holdSeconds"), 0.3), 0.02, Key.Every * 0.9);
        Key.NextAt = Key.Every * 0.5;
    }
    // mcp-cap: input (none, or more keys than a player has fingers for, is refused)
    if (Out.Num() == 0 || Out.Num() > MaxKeys)
    {
        return FString::Printf(TEXT("hold and tap name the keys to play with, 1 to %d of them: hold [\"D\"], tap [{\"key\":\"SpaceBar\",\"everySeconds\":1.2}]."), MaxKeys);
    }
    const FKeyInUse* Unknown = Out.FindByPredicate([](const FKeyInUse& Key) { return Key.Key.IsEmpty() || !FKey(*Key.Key).IsValid(); });
    return Unknown ? FString::Printf(TEXT("'%s' is no key name (W, D, SpaceBar, Left, Enter, LeftMouseButton...)."), *Unknown->Key) : FString();
}

FString Step(FRun& Run)
{
    using namespace RunParts;
    const double Real = FPlatformTime::Seconds();
    const double Frame = FMath::Min(Real - Run.LastReal, 0.5);
    Run.LastReal = Real;
    UWorld* World = McpHandlerUtils::GetPlayWorld();
    if (Run.bCancelled || !McpHandlerUtils::IsPlaySessionRunning() || Real - Run.StartReal > MaxRealSeconds)
    {
        return Run.bCancelled ? TEXT("cancelled") : Real - Run.StartReal > MaxRealSeconds ? TEXT("real_time") : TEXT("play_ended");
    }
    if (!World || (Run.World.Get() != World && McpCapabilityPrincipal::ActiveRequestIsPathRestricted()))
    {
        return TEXT("level_changed");
    }
    if (!World->HasBegunPlay()) return FString(); // a level is on its way
    if (!McpPlaySession::StartedByMcp(World) || Run.Session.Get() != World->GetGameInstance()) return TEXT("play_ended");
    APawn* Pawn = McpPlaySession::ResolvePawn(World, FString());
    if (!McpCapabilityPrincipal::ActiveRequestPermitsObject(Pawn)) return TEXT("level_changed");
    const bool bAnotherWorld = Run.Level.IsEmpty() || Run.World.Get() != World;
    const double Passed = bAnotherWorld ? 0.0 : World->GetTimeSeconds() - Run.LastGame;
    // A clock slowed to a hundredth and less stands still as well: a title screen that lives on in slow motion does that.
    const bool bPaused = !bAnotherWorld && Passed <= 0.01 * Frame;
    // The keys go on while the game stands still: one of them may be what its menu waits for.
    Run.Clock += bPaused ? Frame : Passed;
    Run.LastGame = World->GetTimeSeconds();
    Run.World = World;
    Run.Texts.Look(*World);
    for (FKeyInUse& Key : Run.Keys)
    {
        Press(Key, Run.Clock, World);
    }
    const FString Level = UWorld::RemovePIEPrefix(World->GetMapName());
    if (Level != Run.Level)
    {
        Run.Level = Level;
        const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("level"), Level);
        Row->SetNumberField(TEXT("atSeconds"), McpRoundTo(Run.Clock, 10.0));
        Run.Levels.Add(MakeShared<FJsonValueObject>(Row));
    }
    const bool bAnother = bAnotherWorld || (Pawn && Run.Pawn.Get() != Pawn && Run.Progress.IsAnother(Pawn->GetActorLocation()));
    Run.Pawn = Pawn;
    Run.Where = Pawn ? Pawn->GetActorLocation() : Run.Where;
    if (Run.Progress.See(Run.Clock, bPaused ? ELook::Paused : Pawn ? ELook::Running : ELook::NoPawn, Level, Run.Where, bAnother, Pawn ? Pawn->GetVelocity().Size() : 0.0))
    {
        LookAround(Run);
        Run.LookedAt = Run.Clock;
        Run.NewAt = Run.Clock - Run.Progress.Still();
    }
    else if (Run.Progress.IsStopped() && Run.Clock >= Run.LookedAt + 2.0)
    {
        Run.LookedAt = Run.Clock;
        LookAgain(Run);
    }
    if (Pawn && Run.Clock >= Run.NextPath)
    {
        TArray<TSharedPtr<FJsonValue>> Row = McpHandlerUtils::RoundedVectorToJsonArray(Run.Where, 1.0);
        Row.Insert(MakeShared<FJsonValueNumber>(McpRoundTo(Run.Clock, 10.0)), 0);
        Run.Path.Add(MakeShared<FJsonValueArray>(Row));
        Run.NextPath = Run.Clock + FMath::Max(1.0, Run.Seconds / MaxPath);
    }
    return Run.Progress.IsStopped() && Run.Clock - Run.NewAt >= Run.GiveUp ? TEXT("stuck")
         : Run.Progress.IsStopped() && Run.Progress.Stops.Num() >= MaxStops ? TEXT("too_many_stops")
         : Run.Clock >= Run.Seconds ? TEXT("seconds") : FString();
}

void LetGo(FRun& Run)
{
    for (const FKeyInUse& Key : Run.Keys)
    {
        if (Key.DownAt >= 0.0 && Key.World.IsValid() && Key.World.Get() == McpHandlerUtils::GetPlayWorld() &&
            Run.Session.IsValid() && Key.World->GetGameInstance() == Run.Session.Get())
        {
            RunParts::Send(Key.Key, false);
        }
    }
}
} // namespace McpPlayThrough
