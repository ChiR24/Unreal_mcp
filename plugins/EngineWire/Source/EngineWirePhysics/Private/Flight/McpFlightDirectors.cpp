// Copyright (c) 2025 EngineWire Contributors
//
// Which flight director a call means. An aircraft's numbers are written as its director Blueprint's class defaults,
// so each aircraft gets a director and a Blueprint of its own: compile_flight names its director after the aircraft
// (<aircraft>_Flight), plans it with McpPhysicsDirector::PlanDirector (a Blueprint of its own under /Game/Flight/<level>/
// unless the call names one; a director of that name running another Blueprint is replaced), and refuses, before it
// writes anything, a director that flies another aircraft and an aircraft another director already flies (both would
// apply their forces to it every frame), a director in a part of the level the editor has not loaded among them (read
// from its World Partition descriptor). audit_flight reads the director named, or the only one the caller may see.
// The audit itself runs off the game thread on the numbers read from the director (McpPhysicsLatent::Run), and its
// reply, like compile_flight's, finds the director again by name, on the build it proved, before it answers.

#include "Flight/McpFlightAudit.h"
#include "Flight/McpFlightDirector.h"
#include "Flight/McpFlightSpec.h"
#include "McpPhysicsDirector.h"
#include "McpPhysicsLatent.h"

#include "Domains/Play/Tests/McpPlayTests.h"
#include "Engine/Blueprint.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"

namespace McpFlight
{
namespace
{
constexpr const TCHAR* DirectorRole = TEXT("flight director");

/** The only flight director the caller may see, in any loaded level (hidden ones too, as McpPhysicsDirector::Find). */
AActor* OnlyDirector(UWorld& World, FString& Why, FString& Code)
{
    TArray<AActor*> Seen;
    for (TActorIterator<AActor> It(&World, AActor::StaticClass(), EActorIteratorFlags::SkipPendingKill); It; ++It)
    {
        if (IsValid(*It) && IsFlightDirector(**It) && McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
        {
            Seen.Add(*It);
        }
    }
    if (Seen.Num() == 1)
    {
        return Seen[0];
    }
    TArray<FString> Labels;
    for (const AActor* Each : Seen)
    {
        Labels.Add(Each->GetActorLabel());
    }
    Why = Seen.IsEmpty() ? FString(TEXT("No placed flight director in the level."))
                         : FString::Printf(TEXT("%d flight directors are placed (%s): name one with actorName."), Seen.Num(), *FString::Join(Labels, TEXT(", ")));
    Code = Seen.IsEmpty() ? TEXT("ACTOR_NOT_FOUND") : TEXT("AMBIGUOUS_DIRECTOR");
    return nullptr;
}

/** A placed flight director other than Mine that flies Aircraft, in any loaded level (hidden ones too, which still
 *  run), or null. */
const AActor* OtherFlier(UWorld& World, const AActor& Aircraft, const AActor* Mine)
{
    for (TActorIterator<AActor> It(&World, AActor::StaticClass(), EActorIteratorFlags::SkipPendingKill); It; ++It)
    {
        if (IsValid(*It) && *It != Mine && IsFlightDirector(**It) && FlownBy(**It) == &Aircraft)
        {
            return *It;
        }
    }
    return nullptr;
}
} // namespace

bool PlanFlightDirector(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const FSpec& Spec, McpPhysicsDirector::FDirectorPlan& Out, FString& Why,
                        FString& Code)
{
    const AActor& Aircraft = *Spec.Aircraft.Get();
    McpPhysicsDirector::FDirectorAsk Ask;
    Ask.Name = GetJsonStringField(Payload, TEXT("actorName"));
    Ask.Name = Ask.Name.IsEmpty() ? Spec.AircraftLabel + TEXT("_Flight") : Ask.Name;
    Ask.GivenPath = GetJsonStringField(Payload, TEXT("blueprintPath"));
    Ask.Root = TEXT("/Game/Flight");
    Ask.Role = DirectorRole;
    Ask.IsKind = [](const AActor& Each) { return IsFlightDirector(Each); };
    // the director stands in the aircraft's level (FlightAircraft is a reference the engine will not save from another
    // level): a new one goes there, and a placed one standing elsewhere is replaced there
    Ask.Level = Aircraft.GetLevel();
    if (!McpPhysicsDirector::PlanDirector(World, Ask, Out, Why, Code))
    {
        return false;
    }
    const AActor* Mine = Out.Existing.Get();
    const AActor* Flown = Mine ? FlownBy(*Mine) : nullptr;
    if (Flown && Flown != &Aircraft)
    {
        const FString Other = McpCapabilityPrincipal::ActiveRequestPermitsObject(Flown) ? Flown->GetActorLabel() : FString(TEXT("another aircraft"));
        Why = FString::Printf(TEXT("%s already flies %s: compiling %s into it would take that aircraft's director away. Name another director (actorName), or leave actorName out for one of its own."),
                              *Out.Name, *Other, *Spec.AircraftLabel);
        Code = TEXT("DIRECTOR_IN_USE");
        return false;
    }
    if (const AActor* Other = OtherFlier(World, Aircraft, Mine))
    {
        // two directors would each apply the whole aerodynamic force and moment to the body every frame
        Why = McpCapabilityPrincipal::ActiveRequestPermitsObject(Other)
                  ? FString::Printf(TEXT("%s already flies %s, and a second flight director would add its forces to that one's every frame. Compile that director again "
                                         "(actorName %s), or delete it first. Nothing was changed."),
                                    *Other->GetActorLabel(), *Spec.AircraftLabel, *Other->GetActorLabel())
                  : FString::Printf(TEXT("A flight director outside the paths this caller may see already flies %s, and a second one would add its forces to that one's "
                                         "every frame. Nothing was changed."),
                                    *Spec.AircraftLabel);
        Code = TEXT("AIRCRAFT_FLOWN");
        return false;
    }
    // a director the editor has not loaded refers to no actor but the aircraft it flies (FlightBody is set in Play)
    FString Unloaded;
    if (McpPhysicsDirector::UnloadedReferrer(World, Aircraft, [](const UClass& Class, const TArray<FName>&) { return IsFlightDirector(Class); }, Unloaded))
    {
        Why = Unloaded.IsEmpty()
                  ? FString::Printf(TEXT("A flight director outside the paths this caller may see, in a part of the level the editor has not loaded (a World Partition "
                                         "region or data layer), already flies %s, and a second one would add its forces to that one's every frame. Nothing was changed."),
                                    *Spec.AircraftLabel)
                  : FString::Printf(TEXT("%s already flies %s from a part of the level the editor has not loaded (a World Partition region or data layer), and a "
                                         "second flight director would add its forces to that one's every frame. Load it and compile that director again (actorName "
                                         "%s), or delete it first. Nothing was changed."),
                                    *Unloaded, *Spec.AircraftLabel, *Unloaded);
        Code = TEXT("AIRCRAFT_FLOWN");
        return false;
    }
    return true;
}

FFlightAgain::FFlightAgain(AActor& InDirector, AActor& InAircraft)
    : World(InDirector.GetWorld()), Director(&InDirector), Aircraft(&InAircraft), DirectorLabel(InDirector.GetActorLabel()), AircraftLabel(InAircraft.GetActorLabel()),
      Build(McpPhysicsDirector::LevelBuild(InDirector, Vars::Build))
{
}

AActor* FFlightAgain::Find(AActor*& OutAircraft, FString& Why, FString& Code) const
{
    OutAircraft = nullptr;
    Why = FString::Printf(TEXT("%s or the aircraft it flies left the level before the proof finished"), *DirectorLabel), Code = TEXT("ACTOR_NOT_FOUND");
    UWorld* Now = McpHandlerUtils::GetEditorWorld();
    if (!Now || Now != World.Get())
    {
        return nullptr; // another level is open: the one compiled is no longer what the editor holds
    }
    AActor* Flier = Director.Get() ? Director.Get() : FindActorByNameInWorldForMcp(Now, DirectorLabel, true);
    AActor* Craft = Aircraft.Get() ? Aircraft.Get() : FindActorByNameInWorldForMcp(Now, AircraftLabel, true);
    if (!Flier || !Craft || !IsFlightDirector(*Flier) || FlownBy(*Flier) != Craft)
    {
        return nullptr;
    }
    // the numbers proved are this build's: undone, the director flies nothing in Play, and compiled again, others
    if (!McpPhysicsDirector::LevelHoldsBuild(*Flier, Vars::Build, Why) || McpPhysicsDirector::LevelBuild(*Flier, Vars::Build) != Build)
    {
        Why = FString::Printf(TEXT("%s was compiled again, or its compile undone, before the proof finished, so the proof is not of what it flies now"), *DirectorLabel);
        Code = TEXT("BUILD_MISMATCH");
        return nullptr;
    }
    OutAircraft = Craft, Why.Reset(), Code.Reset();
    return Flier;
}

TArray<FString> PlayFacts(const AActor& Aircraft, const FTrim& Trimmed, double ToleranceCm)
{
    TArray<FString> Out;
    const FString Name = McpPlayTests::AssertionName(Aircraft.GetActorLabel());
    const FVector Start = Aircraft.GetActorLocation();
    const FVector Heading = FRotator(0.0, Aircraft.GetActorRotation().Yaw, 0.0).Vector();
    const double Within = ToleranceCm + 2.0 * Trimmed.Speed / 20.0;
    for (const double Seconds : {1.0, 2.0, 3.0})
    {
        const FVector At = Start + Heading * (Trimmed.Speed * Seconds);
        Out.Add(FString::Printf(TEXT("at %g: (abs(%s.location.z - %.3f) <= %.3f and abs(%s.rotation.pitch - %.4f) <= 0.1 and abs(%s.location.x - %.3f) <= %.3f and abs(%s.location.y - %.3f) <= %.3f)"),
                                Seconds, *Name, Start.Z, ToleranceCm, *Name, FMath::RadiansToDegrees(Trimmed.Alpha), *Name, At.X, Within, *Name, At.Y, Within));
    }
    return Out;
}

AActor* AuditedDirector(UWorld& World, const TSharedPtr<FJsonObject>& Payload, FString& Why, FString& Code)
{
    const FString Name = GetJsonStringField(Payload, TEXT("actorName"));
    const FString Path = GetJsonStringField(Payload, TEXT("blueprintPath"));
    if (Path.IsEmpty())
    {
        return Name.IsEmpty() ? OnlyDirector(World, Why, Code) : McpPhysicsDirector::Find(World, AActor::StaticClass(), Name, DirectorRole, Why, Code);
    }
    const UBlueprint* Blueprint = McpPhysicsDirector::ActorBlueprint(Path, false, DirectorRole, Why, Code);
    if (Blueprint && !Blueprint->GeneratedClass)
    {
        Why = FString::Printf(TEXT("%s was never compiled, so no director of it is placed."), *Path);
        Code = TEXT("ACTOR_NOT_FOUND");
    }
    return Blueprint && Blueprint->GeneratedClass ? McpPhysicsDirector::Find(World, Blueprint->GeneratedClass, Name, DirectorRole, Why, Code) : nullptr;
}

bool ReadAudit(const AActor& Director, const TSharedPtr<FJsonObject>& Payload, TCHAR Category, FAuditInput& Out, FString& Why)
{
    if (!ReadDirector(Director, Out.Aircraft, Out.Speed, Out.Options.ProductRatio, Why))
    {
        return false;
    }
    Out.Speed = GetJsonNumberField(Payload, TEXT("speedCms"), Out.Speed);
    Out.Options.Category = Category;
    Out.Options.GustCms = FMath::Max(0.0, GetJsonNumberField(Payload, TEXT("gustCms"), 0.0));
    Out.Options.ProofSeconds = FMath::Clamp(GetJsonNumberField(Payload, TEXT("proofSeconds"), 60.0), 1.0, 600.0);
    // the frame the game steps the director at, as the Play tests step it (20 fps, or the physics clock's when finer)
    Out.Options.FrameSeconds = 1.0 / McpPlayTests::SteppedFps(McpPlayTests::FSpec());
    return true;
}

void AuditLatent(UEngineWireSubsystem& Bridge, const FString& RequestId, const TCHAR* Action, const FAuditInput& Input, TFunction<void(UEngineWireSubsystem&, FAuditRun&)> Then)
{
    McpPhysicsLatent::Run<FAuditRun>(Bridge, RequestId, Action, [Input]() {
        FAuditRun Run;
        Run.Report = AuditAircraft(Input.Aircraft, Input.Speed, Input.Options, Run.Trimmed);
        return Run;
    }, MoveTemp(Then));
}
} // namespace McpFlight
