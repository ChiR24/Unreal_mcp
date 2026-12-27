// McpPlayTrailTell.cpp: get_last_play's answer.

#include "Domains/Play/Trail/McpPlayTrail.h"

#include "Domains/Play/Through/McpPlayThroughRun.h"
#include "Engine/BlockingVolume.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/TriggerBase.h"
#include "Engine/TriggerVolume.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpResponseVerify.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsJson.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsTransforms.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"
#include "Foundation/McpCapabilityPrincipal.h"
#include "GameFramework/PhysicsVolume.h"

namespace McpPlayTrail
{
namespace TellParts // named: a unity blob merges files, and anonymous helper names collide
{
constexpr double NearCm = 500.0;
constexpr int32 MaxNear = 3;

struct FThing
{
    FString Name;
    FBox Box;
};

// What does something to a player in the level open in the editor: its Blueprints, triggers, walls that draw nothing and
// volumes that hurt. Floors and lights stand near everything.
TArray<FThing> Things()
{
    TArray<FThing> Out;
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World)
    {
        return Out;
    }
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        const bool bDoes = Cast<UBlueprintGeneratedClass>(It->GetClass()) || It->IsA<ATriggerBase>() || It->IsA<ATriggerVolume>() ||
                           It->IsA<ABlockingVolume>() || It->IsA<APhysicsVolume>();
        const FBox Box = bDoes && McpCapabilityPrincipal::ActiveRequestPermitsObject(*It) ? It->GetComponentsBoundingBox(true) : FBox(ForceInit);
        if (Box.IsValid)
        {
            Out.Add({McpActorRef(*It), Box});
        }
    }
    return Out;
}

struct FTeller
{
    const TArray<FThing> There = Things();
    const FString Open = McpHandlerUtils::GetEditorWorld() ? McpHandlerUtils::GetEditorWorld()->GetOutermost()->GetName() : FString();

    void Near(FJsonObject& Row, const FString& Level, const FVector& At) const
    {
        if (Level != Open)
        {
            return;
        }
        TArray<TPair<double, FString>> Found;
        for (const FThing& Thing : There)
        {
            // A sky is around everything, and near to nothing.
            const double Far = FMath::Sqrt(Thing.Box.ComputeSquaredDistanceToPoint(At)) + 0.02 * Thing.Box.GetSize().GetMax();
            if (Far < NearCm)
            {
                Found.Emplace(Far, Thing.Name);
            }
        }
        Found.Sort([](const TPair<double, FString>& A, const TPair<double, FString>& B) { return A.Key < B.Key; });
        TArray<FString> Names;
        for (int32 Index = 0; Index < FMath::Min(Found.Num(), MaxNear); ++Index)
        {
            Names.Add(Found[Index].Value);
        }
        if (Names.Num() > 0)
        {
            Row.SetArrayField(TEXT("near"), McpHandlerUtils::ToJsonStringArray(Names));
        }
    }
};

TArray<TSharedPtr<FJsonValue>> Place(const FVector& At)
{
    return McpHandlerUtils::RoundedVectorToJsonArray(At, 1.0);
}

double Tenths(double Seconds)
{
    return McpRoundTo(Seconds, 10.0);
}

TArray<TSharedPtr<FJsonValue>> Levels(const FTrail& Trail)
{
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 Index = 0; Index < Trail.Visits.Num(); ++Index)
    {
        const FVisit& Visit = Trail.Visits[Index];
        const double Until = Trail.Visits.IsValidIndex(Index + 1) ? Trail.Visits[Index + 1].At : Trail.Seconds;
        const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("level"), Visit.Level);
        Row->SetNumberField(TEXT("atSeconds"), Tenths(Visit.At));
        Row->SetNumberField(TEXT("seconds"), Tenths(Until - Visit.At));
        Row->SetNumberField(TEXT("putBack"), Visit.PutBack);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Rows;
}

TArray<TSharedPtr<FJsonValue>> PutBacks(const TArray<FPlace>& Places, const FTeller& Teller)
{
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const FPlace& Each : Places)
    {
        const FPutBack& First = Each.First;
        const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetNumberField(TEXT("times"), Each.At.Num());
        Row->SetStringField(TEXT("level"), First.Level);
        Row->SetArrayField(TEXT("from"), Place(First.From));
        if (First.LeftGround.IsSet() && FVector::Dist(First.LeftGround.GetValue(), First.From) > 100.0)
        {
            Row->SetArrayField(TEXT("leftGround"), Place(First.LeftGround.GetValue()));
        }
        Row->SetArrayField(TEXT("to"), Place(First.To));
        TArray<TSharedPtr<FJsonValue>> At;
        for (const double Second : Each.At)
        {
            At.Add(MakeShared<FJsonValueNumber>(Tenths(Second)));
        }
        Row->SetArrayField(TEXT("atSeconds"), At);
        // Who fell is asked about the edge, not about the bottom.
        const FVector Edge = First.LeftGround.Get(First.From);
        Teller.Near(*Row, First.Level, First.From.Z < Edge.Z - 300.0 ? Edge : First.From);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Rows;
}

TArray<TSharedPtr<FJsonValue>> Stops(const FTrail& Trail)
{
    TArray<McpPlayThrough::FStop> All = Trail.Stops;
    All.Append(Trail.Progress.Stops);
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (int32 Index = 0; Index < All.Num(); ++Index)
    {
        const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
        McpPlayThrough::TellStop(All[Index], *Row);
        // Noted by nobody's request: it may name what stands in a sublevel a held caller is told nothing of.
        if (Trail.Against.IsValidIndex(Index) && !Trail.Against[Index].IsEmpty() && !McpCapabilityPrincipal::ActiveRequestIsPathRestricted())
        {
            Row->SetStringField(TEXT("against"), Trail.Against[Index]);
        }
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    return Rows;
}

double Ago(const FTrail& Trail)
{
    return FMath::Max(0.0, (FDateTime::UtcNow() - Trail.Began).GetTotalSeconds() - Trail.Seconds);
}
} // namespace TellParts

TSharedRef<FJsonObject> Brief(const FTrail& Trail, int32 Number)
{
    const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
    Row->SetNumberField(TEXT("play"), Number);
    Row->SetStringField(TEXT("level"), Trail.Visits.Num() > 0 ? Trail.Visits.Last().Level : FString());
    Row->SetNumberField(TEXT("seconds"), TellParts::Tenths(Trail.Seconds));
    Row->SetNumberField(TEXT("putBack"), Trail.Backs.Num());
    if (!Runs(Trail))
    {
        Row->SetNumberField(TEXT("endedSecondsAgo"), FMath::RoundToInt(TellParts::Ago(Trail)));
    }
    return Row;
}

FString Tell(const FTrail& Trail, FJsonObject& Data)
{
    using namespace TellParts;
    const FTeller Teller{};
    const bool bRuns = Runs(Trail);
    const FString Level = Trail.Visits.Num() > 0 ? Trail.Visits.Last().Level : FString();
    const TArray<FPlace> Places = Trail.Places();
    const TArray<TSharedPtr<FJsonValue>> Held = Stops(Trail);
    Data.SetBoolField(TEXT("running"), bRuns);
    Data.SetStringField(TEXT("startedUtc"), Trail.Began.ToIso8601());
    Data.SetNumberField(TEXT("seconds"), Tenths(Trail.Seconds));
    if (!bRuns)
    {
        Data.SetNumberField(TEXT("endedSecondsAgo"), FMath::RoundToInt(Ago(Trail)));
    }
    if (Trail.bByCall)
    {
        Data.SetBoolField(TEXT("startedByCall"), true);
    }
    Data.SetArrayField(TEXT("levels"), Levels(Trail));
    Data.SetArrayField(TEXT("putBacks"), PutBacks(Places, Teller));
    Data.SetArrayField(TEXT("stops"), Held);
    TArray<TSharedPtr<FJsonValue>> Path;
    for (const TPair<double, FVector>& Step : Trail.Path)
    {
        TArray<TSharedPtr<FJsonValue>> Row = Place(Step.Value);
        Row.Insert(MakeShared<FJsonValueNumber>(Tenths(Step.Key)), 0);
        Path.Add(MakeShared<FJsonValueArray>(Row));
    }
    Data.SetArrayField(TEXT("path"), Path);

    const TSharedRef<FJsonObject> End = MakeShared<FJsonObject>();
    End->SetStringField(TEXT("level"), Level);
    if (Trail.Where.IsSet())
    {
        End->SetArrayField(TEXT("where"), Place(Trail.Where.GetValue()));
        Teller.Near(*End, Level, Trail.Where.GetValue());
    }
    const TSharedRef<FJsonObject> Camera = MakeShared<FJsonObject>();
    Camera->SetObjectField(TEXT("location"), McpHandlerUtils::VectorToJson(Trail.Eye));
    Camera->SetObjectField(TEXT("rotation"), McpHandlerUtils::RotatorToJson(Trail.Facing));
    Camera->SetNumberField(TEXT("fov"), Tenths(Trail.Fov));
    End->SetObjectField(TEXT("camera"), Camera);
    Data.SetObjectField(TEXT("end"), End);
    if (!McpHandlerUtils::IsPlaySessionRunning() && Level == Teller.Open)
    {
        const TSharedPtr<FJsonObject> Look = MakeShared<FJsonObject>(*Camera);
        Look->SetStringField(TEXT("mode"), TEXT("editor_viewport"));
        Look->SetStringField(TEXT("renderSize"), TEXT("1280x720"));
        Look->SetNumberField(TEXT("fov"), FMath::Clamp(Tenths(Trail.Fov), 5.0, 170.0));
        Data.SetObjectField(TEXT("nextCall"), McpHandlerUtils::MakeExecuteCall(TEXT("control_editor"), TEXT("screenshot"), Look));
    }

    FString Said = bRuns ? FString::Printf(TEXT("The user has been playing for %.0f s"), Trail.Seconds)
                         : FString::Printf(TEXT("The user played for %.0f s, until %.0f s ago"), Trail.Seconds, Ago(Trail));
    Said += FString::Printf(TEXT(", last in %s. The game put them back %d time(s)"), *Level, Trail.Backs.Num());
    Said += Places.Num() > 0 && Places[0].At.Num() > 1 ? FString::Printf(TEXT(", %d of them from about the same place"), Places[0].At.Num()) : FString();
    return Said + (Held.Num() > 0 ? FString::Printf(TEXT(", and %d place(s) held them up for 15 s or longer."), Held.Num()) : FString(TEXT(".")));
}

bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload,
            TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    const TArray<const FTrail*> Plays = Known();
    const int32 Asked = FMath::RoundToInt(GetJsonNumberField(Payload, TEXT("play"), 1.0));
    const TSharedPtr<FJsonObject> Data = McpHandlerUtils::CreateResultObject();
    Data->SetNumberField(TEXT("plays"), Plays.Num());
    if (Plays.Num() == 0)
    {
        SendStandardSuccessResponse(&Bridge, Socket, RequestId, McpCapabilityPrincipal::ActiveRequestIsPathRestricted()
            ? TEXT("No Play of the user is remembered in the levels this caller may be told of.")
            : TEXT("The user has not played since this editor was started: their last Plays are kept until it closes."), Data);
        return true;
    }
    if (!Plays.IsValidIndex(Asked - 1))
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("play counts back from the last one, 1, and %d are remembered."), Plays.Num()), TEXT("INVALID_ARGUMENT"));
        return true;
    }
    const FString Said = Tell(*Plays[Asked - 1], *Data);
    TArray<TSharedPtr<FJsonValue>> Others;
    for (int32 Index = 0; Index < Plays.Num(); ++Index)
    {
        if (Index != Asked - 1)
        {
            Others.Add(MakeShared<FJsonValueObject>(Brief(*Plays[Index], Index + 1)));
        }
    }
    if (Others.Num() > 0)
    {
        Data->SetArrayField(TEXT("others"), Others);
    }
    SendStandardSuccessResponse(&Bridge, Socket, RequestId, Said, Data);
    return true;
}
} // namespace McpPlayTrail
