// Copyright (c) 2025 EngineWire Contributors
//
// The biome a compile_biome or verify_biome call states: bounds, species (each a static mesh and its rules), the roads
// whose verges stay bare and the sightlines that stay open.

#include "Biome/McpBiomeWorld.h"

#include "Components/SplineComponent.h"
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
bool BiomeRange(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, FVector2D& InOut, double Low, double High)
{
    const TArray<TSharedPtr<FJsonValue>>* Pair = nullptr;
    if (!Object->TryGetArrayField(Field, Pair))
    {
        return true;
    }
    if (!Pair || Pair->Num() != 2)
    {
        return false;
    }
    InOut = FVector2D((*Pair)[0]->AsNumber(), (*Pair)[1]->AsNumber());
    return InOut.X <= InOut.Y && InOut.X >= Low && InOut.Y <= High;
}

double BiomeNumber(const TSharedPtr<FJsonObject>& Object, const TCHAR* Field, double Default)
{
    double Value = Default;
    Object->TryGetNumberField(Field, Value);
    return Value;
}

// An end of a sightline: {x, y, z}, or an actor (its location; eyeHeightCm above it for a PlayerStart's floor).
// A sightline's end: a point, or an actor's top (the centre of the top of its bounds, where one stands on a pillar to look),
// not its pivot, which is often inside it.
bool BiomePoint(UWorld* World, const TSharedPtr<FJsonObject>& Line, const TCHAR* Field, FVector& Out, FString& OutName, const AActor*& OutActor)
{
    OutActor = nullptr;
    const TSharedPtr<FJsonObject>* Point = nullptr;
    FString ActorName;
    if (Line->TryGetObjectField(Field, Point) && Point && (*Point)->TryGetNumberField(TEXT("x"), Out.X) && (*Point)->TryGetNumberField(TEXT("y"), Out.Y)
        && (*Point)->TryGetNumberField(TEXT("z"), Out.Z))
    {
        OutName = FString::Printf(TEXT("(%.0f, %.0f, %.0f)"), Out.X, Out.Y, Out.Z);
        return true;
    }
    if (Line->TryGetStringField(Field, ActorName))
    {
        if (const AActor* Actor = FindActorByNameInWorldForMcp(World, ActorName, true))
        {
            const FBox Box = Actor->GetComponentsBoundingBox(true);
            Out = Box.IsValid ? FVector(Box.GetCenter().X, Box.GetCenter().Y, Box.Max.Z) : Actor->GetActorLocation();
            OutName = Actor->GetActorLabel();
            OutActor = Actor;
            return true;
        }
    }
    return false;
}

bool BiomeSpecies(const TSharedPtr<FJsonObject>& Entry, int32 Index, FSpec& Spec, FString& OutError, FString& OutCode)
{
    FSpecies Species;
    Entry->TryGetStringField(TEXT("meshPath"), Species.MeshPath);
    UStaticMesh* Mesh = Species.MeshPath.IsEmpty() ? nullptr : Cast<UStaticMesh>(McpLoadAsset(Species.MeshPath));
    if (!Mesh)
    {
        OutError = FString::Printf(TEXT("species[%d].meshPath '%s' is not a static mesh."), Index, *Species.MeshPath);
        OutCode = TEXT("ASSET_NOT_FOUND");
        return false;
    }
    const FBox Box = Mesh->GetBoundingBox();
    Species.Name = Entry->HasField(TEXT("name")) ? Entry->GetStringField(TEXT("name")) : Mesh->GetName();
    // The footprint defaults to the mesh's own: the larger half of its width and depth, so neighbours' meshes never meet.
    Species.RadiusCm = BiomeNumber(Entry, TEXT("radiusCm"), FMath::Max(1.0, 0.5 * FMath::Max(Box.GetSize().X, Box.GetSize().Y)));
    Species.SpacingCm = BiomeNumber(Entry, TEXT("spacingCm"), 2.0 * Species.RadiusCm);
    Species.DensityPerHa = BiomeNumber(Entry, TEXT("densityPerHa"), 100.0);
    Species.bAlignToNormal = Entry->HasTypedField<EJson::Boolean>(TEXT("alignToNormal")) && Entry->GetBoolField(TEXT("alignToNormal"));
    Species.Clumping = BiomeNumber(Entry, TEXT("clumping"), 0.0);
    Species.ClumpSizeCm = BiomeNumber(Entry, TEXT("clumpSizeCm"), 2000.0);
    Species.SightRadiusCm = FMath::Max(FVector2D(Box.Min).Size(), FMath::Max(FVector2D(Box.Max).Size(),
        FMath::Max(FVector2D(Box.Min.X, Box.Max.Y).Size(), FVector2D(Box.Max.X, Box.Min.Y).Size())));
    Species.BottomCm = Box.Min.Z;
    Species.TopCm = Box.Max.Z;
    if (!BiomeRange(Entry, TEXT("slope"), Species.SlopeDeg, 0.0, 90.0) || !BiomeRange(Entry, TEXT("height"), Species.HeightCm, -1e9, 1e9)
        || !BiomeRange(Entry, TEXT("scale"), Species.Scale, 0.01, 100.0) || Species.RadiusCm <= 0.0 || Species.SpacingCm < 0.0
        || Species.DensityPerHa < 0.0 || Species.DensityPerHa > 200000.0 || Species.Clumping < 0.0 || Species.Clumping > 1.0 || Species.ClumpSizeCm < 100.0)
    {
        OutError = FString::Printf(TEXT("species[%d] (%s): slope is [min, max] degrees in 0-90, height [min, max] cm, scale [min, max] in 0.01-100, "
            "radiusCm over 0, densityPerHa 0-200000, clumping 0-1 and clumpSizeCm at least 100."), Index, *Species.Name);
        OutCode = TEXT("INVALID_ARGUMENT");
        return false;
    }
    Spec.Species.Add(Species);
    Spec.Meshes.Add(Mesh);
    return true;
}
} // namespace

bool ReadSpec(UWorld* World, const TSharedPtr<FJsonObject>& Payload, FSpec& OutSpec, FString& OutError, FString& OutCode)
{
    OutCode = TEXT("INVALID_ARGUMENT");
    const TSharedPtr<FJsonObject>* Bounds = nullptr;
    const TSharedPtr<FJsonObject>* Min = nullptr;
    const TSharedPtr<FJsonObject>* Max = nullptr;
    if (!Payload->TryGetObjectField(TEXT("bounds"), Bounds) || !(*Bounds)->TryGetObjectField(TEXT("min"), Min) || !(*Bounds)->TryGetObjectField(TEXT("max"), Max))
    {
        OutError = TEXT("bounds is {min: {x, y}, max: {x, y}} in world cm.");
        return false;
    }
    OutSpec.Bounds = FBox2D(FVector2D(BiomeNumber(*Min, TEXT("x"), 0), BiomeNumber(*Min, TEXT("y"), 0)), FVector2D(BiomeNumber(*Max, TEXT("x"), 0), BiomeNumber(*Max, TEXT("y"), 0)));
    const FVector2D Size = OutSpec.Bounds.GetSize();
    if (Size.X < 100.0 || Size.Y < 100.0 || Size.X * Size.Y > 4e12)
    {
        OutError = TEXT("bounds must be at least 1 m a side and at most 400 km2, min below max.");
        return false;
    }
    const TArray<TSharedPtr<FJsonValue>>* Species = nullptr;
    if (!Payload->TryGetArrayField(TEXT("species"), Species) || Species->Num() == 0 || Species->Num() > 16)
    {
        OutError = TEXT("species lists 1 to 16 plants or props, each {meshPath, densityPerHa, ...}.");
        return false;
    }
    for (int32 Index = 0; Index < Species->Num(); ++Index)
    {
        const TSharedPtr<FJsonObject> Entry = (*Species)[Index]->AsObject();
        if (!Entry.IsValid() || !BiomeSpecies(Entry, Index, OutSpec, OutError, OutCode))
        {
            OutError = OutError.IsEmpty() ? FString::Printf(TEXT("species[%d] is not an object."), Index) : OutError;
            return false;
        }
    }
    const TArray<TSharedPtr<FJsonValue>>* Roads = nullptr;
    for (const TSharedPtr<FJsonValue>& Value : Payload->TryGetArrayField(TEXT("roads"), Roads) ? *Roads : TArray<TSharedPtr<FJsonValue>>())
    {
        const TSharedPtr<FJsonObject> Entry = Value->AsObject();
        const FString Name = Entry.IsValid() && Entry->HasField(TEXT("actor")) ? Entry->GetStringField(TEXT("actor")) : FString();
        AActor* Actor = Name.IsEmpty() ? nullptr : FindActorByNameInWorldForMcp(World, Name, true);
        const USplineComponent* Spline = Actor ? Actor->FindComponentByClass<USplineComponent>() : nullptr;
        if (!Spline)
        {
            OutError = FString::Printf(TEXT("roads: '%s' is no actor with a spline in the level."), *Name);
            OutCode = TEXT("ACTOR_NOT_FOUND");
            return false;
        }
        FRoad Road;
        Road.ClearanceCm = BiomeNumber(Entry, TEXT("clearanceCm"), 300.0);
        // The spline read every 50 cm along its length, so its curves hold to within a few cm.
        const double Length = Spline->GetSplineLength();
        const int32 Steps = FMath::Clamp(FMath::CeilToInt(Length / 50.0), 1, 20000);
        for (int32 Step = 0; Step <= Steps; ++Step)
        {
            Road.Points.Add(Spline->GetLocationAtDistanceAlongSpline(Length * Step / Steps, ESplineCoordinateSpace::World));
        }
        OutSpec.Roads.Add(Road);
        OutSpec.RoadActors.Add(Actor->GetActorLabel());
    }
    const TArray<TSharedPtr<FJsonValue>>* Lines = nullptr;
    for (const TSharedPtr<FJsonValue>& Value : Payload->TryGetArrayField(TEXT("sightlines"), Lines) ? *Lines : TArray<TSharedPtr<FJsonValue>>())
    {
        const TSharedPtr<FJsonObject> Entry = Value->AsObject();
        FSightline Line;
        FString FromName, ToName;
        const AActor* FromActor = nullptr;
        const AActor* ToActor = nullptr;
        if (!Entry.IsValid() || !BiomePoint(World, Entry, TEXT("from"), Line.From, FromName, FromActor)
            || !BiomePoint(World, Entry, TEXT("to"), Line.To, ToName, ToActor))
        {
            OutError = TEXT("sightlines: each is {from, to, radiusCm}, from and to an {x, y, z} or an actor in the level.");
            OutCode = TEXT("ACTOR_NOT_FOUND");
            return false;
        }
        Line.RadiusCm = FMath::Clamp(BiomeNumber(Entry, TEXT("radiusCm"), 50.0), 1.0, 5000.0);
        OutSpec.Sightlines.Add(Line);
        OutSpec.SightlineNames.Add(FromName + TEXT(" -> ") + ToName);
        OutSpec.SightlineEnds.Add(FromActor);
        OutSpec.SightlineEnds.Add(ToActor);
    }
    const TArray<TSharedPtr<FJsonValue>>* Ground = nullptr;
    for (const TSharedPtr<FJsonValue>& Value : Payload->TryGetArrayField(TEXT("groundActors"), Ground) ? *Ground : TArray<TSharedPtr<FJsonValue>>())
    {
        AActor* Actor = FindActorByNameInWorldForMcp(World, Value->AsString(), true);
        if (!Actor)
        {
            OutError = FString::Printf(TEXT("groundActors: no actor '%s' in the level."), *Value->AsString());
            OutCode = TEXT("ACTOR_NOT_FOUND");
            return false;
        }
        OutSpec.GroundActors.Add(Actor);
    }
    OutSpec.CellCm = BiomeNumber(Payload, TEXT("cellCm"), 0.0);
    OutSpec.Seed = static_cast<int32>(FMath::Clamp(BiomeNumber(Payload, TEXT("seed"), 0.0), double(MIN_int32), double(MAX_int32)));
    OutSpec.MaxInstances = static_cast<int32>(FMath::Clamp(BiomeNumber(Payload, TEXT("maxInstances"), 20000.0), 1.0, 200000.0));
    if (OutSpec.CellCm != 0.0 && (OutSpec.CellCm < 25.0 || OutSpec.CellCm > 5000.0))
    {
        OutError = TEXT("cellCm is 25 to 5000 (or left out to fit the bounds).");
        return false;
    }
    // The ground is sampled once a cell: a fine cell over wide bounds is refused before any trace is cast.
    const double Samples = OutSpec.CellCm > 0.0 ? (FMath::FloorToDouble(Size.X / OutSpec.CellCm) + 1.0) * (FMath::FloorToDouble(Size.Y / OutSpec.CellCm) + 1.0) : 0.0;
    if (Samples > 1000000.0)
    {
        OutError = FString::Printf(TEXT("cellCm %.0f samples the bounds %.0f times; at most 1,000,000: raise cellCm to %.0f or more, or leave it out to fit the bounds."),
                                   OutSpec.CellCm, Samples, FMath::CeilToDouble(FMath::Sqrt(Size.X * Size.Y / 1000000.0)) + 1.0);
        return false;
    }
    return ReadLandmarks(World, Payload, OutSpec, OutError, OutCode);
}

int32 FindSpecies(const FSpec& Spec, const UStaticMesh* Mesh)
{
    return Spec.Meshes.IndexOfByKey(Mesh);
}
} // namespace McpBiome
