// Copyright (c) 2025 EngineWire Contributors
//
// The landmarks a compile_biome or verify_biome call states (McpBiomeLandmarks.h): each a static mesh of its own with its
// footprint, slope and height, and its relations: near and far (a road, a point or another landmark), faces, seenFrom and
// reachable; and where walks start, how steep they may climb and the room kept between two landmarks.

#include "Biome/McpBiomeWorld.h"

#include "Dom/JsonValue.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetResolve.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsActionsPaths.h"
#include "GameFramework/Actor.h"

namespace McpBiome
{
namespace
{
// A point: {x, y, z}, or an actor in the level (its location).
bool LandmarkPoint(UWorld* World, const TSharedPtr<FJsonValue>& Value, FVector& Out)
{
    const TSharedPtr<FJsonObject>* Point = nullptr;
    if (Value.IsValid() && Value->TryGetObject(Point) && (*Point)->TryGetNumberField(TEXT("x"), Out.X) && (*Point)->TryGetNumberField(TEXT("y"), Out.Y))
    {
        (*Point)->TryGetNumberField(TEXT("z"), Out.Z);
        return true;
    }
    const AActor* Actor = Value.IsValid() && Value->Type == EJson::String ? FindActorByNameInWorldForMcp(World, Value->AsString(), true) : nullptr;
    Out = Actor ? Actor->GetActorLocation() : Out;
    return Actor != nullptr;
}

// A relation's target: "road", another landmark's name, or a point.
bool LandmarkTarget(UWorld* World, const TSharedPtr<FJsonValue>& Value, const TArray<FString>& Names, FTarget& Out)
{
    if (Value.IsValid() && Value->Type == EJson::String && Value->AsString().Equals(TEXT("road"), ESearchCase::IgnoreCase))
    {
        Out.Kind = FTarget::EKind::Road;
        return true;
    }
    if (Value.IsValid() && Value->Type == EJson::String && Names.Contains(Value->AsString()))
    {
        Out.Kind = FTarget::EKind::Landmark;
        Out.Index = Names.IndexOfByKey(Value->AsString());
        return true;
    }
    Out.Kind = FTarget::EKind::Point;
    return LandmarkPoint(World, Value, Out.Point);
}

bool LandmarkRelations(UWorld* World, const TSharedPtr<FJsonObject>& Entry, const TCHAR* Field, const TCHAR* Distance, bool bNear, const TArray<FString>& Names,
                       FLandmark& Mark, FString& OutError)
{
    const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
    for (const TSharedPtr<FJsonValue>& Value : Entry->TryGetArrayField(Field, List) ? *List : TArray<TSharedPtr<FJsonValue>>())
    {
        const TSharedPtr<FJsonObject> Rel = Value->AsObject();
        FRelation Out;
        double Cm = -1.0;
        if (!Rel.IsValid() || !LandmarkTarget(World, Rel->TryGetField(TEXT("to")), Names, Out.To) || !Rel->TryGetNumberField(Distance, Cm) || Cm < 0.0
            || (Out.To.Kind == FTarget::EKind::Landmark && Names[Out.To.Index] == Mark.Name))
        {
            OutError = FString::Printf(TEXT("landmark '%s': %s entries are {to, %s}, to \"road\", another landmark's name, an {x, y, z} or an actor."), *Mark.Name, Field, Distance);
            return false;
        }
        (bNear ? Out.MaxCm : Out.MinCm) = Cm;
        Mark.Relations.Add(Out);
    }
    return true;
}
} // namespace

bool ReadLandmarks(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FSpec& OutSpec, FString& OutError, FString& OutCode)
{
    OutCode = TEXT("INVALID_ARGUMENT");
    const TArray<TSharedPtr<FJsonValue>>* List = nullptr;
    if (!Payload->TryGetArrayField(TEXT("landmarks"), List))
    {
        return true;
    }
    if (List->Num() > 16)
    {
        OutError = TEXT("landmarks lists at most 16.");
        return false;
    }
    TArray<FString> Names;
    for (const TSharedPtr<FJsonValue>& Value : *List)
    {
        const TSharedPtr<FJsonObject> Entry = Value->AsObject();
        Names.Add(Entry.IsValid() && Entry->HasTypedField<EJson::String>(TEXT("name")) ? Entry->GetStringField(TEXT("name")) : FString());
    }
    for (int32 Index = 0; Index < List->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject> Entry = (*List)[Index]->AsObject();
        FLandmark Mark;
        Mark.Name = Names[Index];
        if (!Entry.IsValid() || Mark.Name.IsEmpty() || Names.FilterByPredicate([&](const FString& N) { return N == Mark.Name; }).Num() > 1)
        {
            OutError = FString::Printf(TEXT("landmarks[%d] needs a name of its own."), Index);
            return false;
        }
        Entry->TryGetStringField(TEXT("meshPath"), Mark.MeshPath);
        UStaticMesh* Mesh = Mark.MeshPath.IsEmpty() ? nullptr : Cast<UStaticMesh>(McpLoadAsset(Mark.MeshPath));
        if (!Mesh)
        {
            OutError = FString::Printf(TEXT("landmark '%s': meshPath '%s' is not a static mesh."), *Mark.Name, *Mark.MeshPath);
            OutCode = TEXT("ASSET_NOT_FOUND");
            return false;
        }
        // verify_biome tells a landmark by its mesh: each its own, and none a species'.
        if (OutSpec.Meshes.Contains(Mesh) || OutSpec.LandmarkMeshes.Contains(Mesh))
        {
            OutError = FString::Printf(TEXT("landmark '%s': %s is already a species' or another landmark's mesh; each landmark needs its own."), *Mark.Name, *Mesh->GetName());
            return false;
        }
        const FBox Box = Mesh->GetBoundingBox();
        Mark.RadiusCm = Entry->HasField(TEXT("radiusCm")) ? Entry->GetNumberField(TEXT("radiusCm"))
                      : FMath::Max(FVector2D(Box.Min).Size(), FMath::Max(FVector2D(Box.Max).Size(), FMath::Max(FVector2D(Box.Min.X, Box.Max.Y).Size(), FVector2D(Box.Max.X, Box.Min.Y).Size())));
        Mark.TopCm = Box.Max.Z;
        Mark.SlopeMaxDeg = Entry->HasField(TEXT("slopeMaxDeg")) ? Entry->GetNumberField(TEXT("slopeMaxDeg")) : 8.0;
        Mark.bReachable = !Entry->HasTypedField<EJson::Boolean>(TEXT("reachable")) || Entry->GetBoolField(TEXT("reachable"));
        const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
        if (Entry->TryGetArrayField(TEXT("height"), Pair) && Pair->Num() == 2)
        {
            Mark.HeightCm = FVector2D((*Pair)[0]->AsNumber(), (*Pair)[1]->AsNumber());
        }
        if (Mark.RadiusCm <= 0.0 || Mark.RadiusCm > 100000.0 || Mark.SlopeMaxDeg < 0.0 || Mark.SlopeMaxDeg > 90.0 || Mark.HeightCm.X > Mark.HeightCm.Y)
        {
            OutError = FString::Printf(TEXT("landmark '%s': radiusCm is over 0 (up to 100000), slopeMaxDeg 0-90, height [min, max]."), *Mark.Name);
            return false;
        }
        if (!LandmarkRelations(World, Entry, TEXT("near"), TEXT("withinCm"), true, Names, Mark, OutError)
            || !LandmarkRelations(World, Entry, TEXT("far"), TEXT("atLeastCm"), false, Names, Mark, OutError))
        {
            return false;
        }
        if (Entry->HasField(TEXT("faces")))
        {
            Mark.bFaces = LandmarkTarget(World, Entry->TryGetField(TEXT("faces")), Names, Mark.Faces);
            if (!Mark.bFaces || (Mark.Faces.Kind == FTarget::EKind::Landmark && Mark.Faces.Index == Index))
            {
                OutError = FString::Printf(TEXT("landmark '%s': faces is \"road\", another landmark's name, an {x, y, z} or an actor."), *Mark.Name);
                return false;
            }
        }
        const TArray<TSharedPtr<FJsonValue>>* Eyes = nullptr;
        for (const TSharedPtr<FJsonValue>& Eye : Entry->TryGetArrayField(TEXT("seenFrom"), Eyes) ? *Eyes : TArray<TSharedPtr<FJsonValue>>())
        {
            FVector At;
            if (!LandmarkPoint(World, Eye, At))
            {
                OutError = FString::Printf(TEXT("landmark '%s': seenFrom entries are an {x, y, z} or an actor in the level."), *Mark.Name);
                OutCode = TEXT("ACTOR_NOT_FOUND");
                return false;
            }
            Mark.SeenFrom.Add(At);
        }
        OutSpec.Landmarks.Add(Mark);
        OutSpec.LandmarkMeshes.Add(Mesh);
    }
    const TArray<TSharedPtr<FJsonValue>>* Starts = nullptr;
    for (const TSharedPtr<FJsonValue>& Start : Payload->TryGetArrayField(TEXT("walkFrom"), Starts) ? *Starts : TArray<TSharedPtr<FJsonValue>>())
    {
        FVector At;
        if (!LandmarkPoint(World, Start, At))
        {
            OutError = TEXT("walkFrom entries are an {x, y, z} or an actor in the level.");
            OutCode = TEXT("ACTOR_NOT_FOUND");
            return false;
        }
        OutSpec.WalkFrom.Add(At);
    }
    Payload->TryGetNumberField(TEXT("walkSlopeDeg"), OutSpec.WalkSlopeDeg);
    Payload->TryGetNumberField(TEXT("landmarkGapCm"), OutSpec.LandmarkGapCm);
    Payload->TryGetNumberField(TEXT("walkwayCm"), OutSpec.WalkwayCm);
    Payload->TryGetNumberField(TEXT("landmarkSeconds"), OutSpec.LandmarkSeconds);
    double Steps = OutSpec.LandmarkAnnealSteps;
    Payload->TryGetNumberField(TEXT("landmarkAnnealSteps"), Steps);
    OutSpec.LandmarkAnnealSteps = FMath::Clamp(static_cast<int32>(Steps), 0, 10000);
    double NavRounds = OutSpec.NavRounds;
    Payload->TryGetNumberField(TEXT("navRounds"), NavRounds);
    OutSpec.NavRounds = FMath::Clamp(static_cast<int32>(NavRounds), 0, 12);
    if (OutSpec.WalkSlopeDeg < 0.0 || OutSpec.WalkSlopeDeg > 90.0 || OutSpec.LandmarkGapCm < 0.0 || OutSpec.WalkwayCm < 0.0 || OutSpec.WalkwayCm > 2000.0 || OutSpec.LandmarkSeconds < 0.1 || OutSpec.LandmarkSeconds > 120.0)
    {
        OutError = TEXT("walkSlopeDeg is 0-90, landmarkGapCm at least 0, walkwayCm 0-2000, landmarkSeconds 0.1-120.");
        return false;
    }
    const bool bWalks = OutSpec.Landmarks.ContainsByPredicate([](const FLandmark& L) { return L.bReachable; });
    if (bWalks && OutSpec.Roads.Num() == 0 && OutSpec.WalkFrom.Num() == 0)
    {
        OutError = TEXT("a reachable landmark is walked to from the roads or walkFrom: give either, or set reachable false.");
        return false;
    }
    const bool bRoad = OutSpec.Landmarks.ContainsByPredicate([](const FLandmark& L)
    {
        return (L.bFaces && L.Faces.Kind == FTarget::EKind::Road) || L.Relations.ContainsByPredicate([](const FRelation& R) { return R.To.Kind == FTarget::EKind::Road; });
    });
    if (bRoad && OutSpec.Roads.Num() == 0)
    {
        OutError = TEXT("a landmark relates to \"road\", and roads names none.");
        return false;
    }
    return true;
}

int32 FindLandmark(const FSpec& Spec, const UStaticMesh* Mesh)
{
    return Spec.LandmarkMeshes.IndexOfByKey(Mesh);
}
} // namespace McpBiome
