// Copyright (c) 2025 EngineWire Contributors
//
// Which flight director a call means. An aircraft's numbers are written as its director Blueprint's class defaults,
// so each aircraft gets a director and a Blueprint of its own: compile_flight names its director after the aircraft
// (<aircraft>_Flight) and makes its Blueprint under /Game/Flight/<level>/ unless the call names them, and refuses,
// before it writes anything, a Blueprint that already serves another actor, a name another actor answers to, and a
// director that flies another aircraft. audit_flight reads the director named, or the only one the caller may see.
// The audit itself runs off the game thread on the numbers read from the director (McpPhysicsLatent::Run).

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
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/Actor.h"

namespace McpFlight
{
namespace
{
constexpr const TCHAR* DirectorRole = TEXT("flight director");

/** The aircraft a director's FlightAircraft variable names, if any. */
const AActor* FlownBy(const AActor& Director)
{
    const FObjectPropertyBase* Slot = CastField<FObjectPropertyBase>(Director.GetClass()->FindPropertyByName(Vars::Aircraft));
    return Slot ? Cast<AActor>(Slot->GetObjectPropertyValue_InContainer(&Director)) : nullptr;
}

/** The only flight director (an actor whose class holds a FlightBody) the caller may see. */
AActor* OnlyDirector(UWorld& World, FString& Why, FString& Code)
{
    TArray<AActor*> Seen;
    for (TActorIterator<AActor> It(&World); It; ++It)
    {
        if (IsValid(*It) && It->GetClass()->FindPropertyByName(Vars::Body) && McpCapabilityPrincipal::ActiveRequestPermitsObject(*It))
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
} // namespace

bool PlaceDirector(UWorld& World, const TSharedPtr<FJsonObject>& Payload, const FSpec& Spec, FPlacement& Out, FString& Why, FString& Code)
{
    Out.Name = GetJsonStringField(Payload, TEXT("actorName"));
    Out.Name = Out.Name.IsEmpty() ? Spec.Aircraft->GetActorLabel() + TEXT("_Flight") : Out.Name;
    const FString Given = GetJsonStringField(Payload, TEXT("blueprintPath"));
    Out.Path = Given.IsEmpty() ? McpPhysicsDirector::OwnBlueprintPath(World, TEXT("/Game/Flight"), Out.Name) : Given;
    if (!McpPhysicsDirector::CanHoldActorBlueprint(Out.Path, DirectorRole, Why, Code))
    {
        return false;
    }
    FString Missing, MissingCode;
    const UBlueprint* Existing = McpPhysicsDirector::ActorBlueprint(Out.Path, false, DirectorRole, Missing, MissingCode);
    UClass* Class = Existing ? Existing->GeneratedClass : nullptr;
    if (AActor* Taken = McpActorAnsweringTo(&World, Out.Name))
    {
        // the director of that name is reused only when it is this Blueprint's and the caller may write it
        if (!Class || !Taken->IsA(Class) || !McpCapabilityPrincipal::ActiveRequestPermitsObject(Taken))
        {
            Why = McpActorNameTakenMessage(Out.Name, *Taken);
            Code = TEXT("ACTOR_NAME_TAKEN");
            return false;
        }
        Out.Director = Taken;
    }
    const AActor* Flown = Out.Director ? FlownBy(*Out.Director) : nullptr;
    if (Flown && Flown != Spec.Aircraft)
    {
        const FString Other = McpCapabilityPrincipal::ActiveRequestPermitsObject(Flown) ? Flown->GetActorLabel() : FString(TEXT("another aircraft"));
        Why = FString::Printf(TEXT("%s already flies %s: compiling %s into it would take that aircraft's director away. Name another director (actorName), or leave actorName out for one of its own."),
                              *Out.Name, *Other, *Spec.Aircraft->GetActorLabel());
        Code = TEXT("DIRECTOR_IN_USE");
        return false;
    }
    const AActor* Mine = Out.Director;
    return !Existing || McpPhysicsDirector::Claim(*Existing, World, [Mine](const AActor& Each) { return &Each == Mine; }, DirectorRole, Why, Code);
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
