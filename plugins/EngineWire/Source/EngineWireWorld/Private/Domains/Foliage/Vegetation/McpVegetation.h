// Copyright (c) 2025 EngineWire Contributors
#pragma once

#include "CoreMinimal.h"
#include "Domains/Environment/Zones/McpZones.h"

class AActor;
class FJsonObject;
class FMcpBridgeWebSocket;
class UEngineWireSubsystem;
class UFoliageType;
class UWorld;
struct FHitResult;

// Vegetation grown by plant competition and judged: build_environment compile_vegetation and audit_vegetation. The growth
// is the ecosystem simulation of Deussen et al. 1995 ("The elimination of collisions and the realistic modeling of plant
// ecosystems") and Lane and Prusinkiewicz 2002 ("Generating spatial distributions for multilevel models of plant
// communities"), the model Unreal's procedural foliage runs on its own tiles, read from the same foliage type fields:
// plants are seeded, age and spread seeds year by year; where two plants of a layer collide the weaker dies, and a plant
// that cannot grow in shade dies under a larger one's shade. Here it runs over the level's own ground (slope and height
// limits, anything that is not ground kept clear of every full-grown plant), every plant already standing is kept, and
// what is written is proved by the audit's rules. Grow and Judge are pure; the rest reads or writes the level.
namespace McpVegetation
{
struct FSpecies
{
    int32 Layer = 0;                 // plants collide only within a layer; a higher layer shades the ones below
    double CollisionRadiusCm = 100.0;   // at scale 1
    double ShadeRadiusCm = 100.0;       // at scale 1
    bool bGrowsInShade = false;
    double Priority = 0.0;           // in a collision the lower priority dies, then the smaller, then the younger
    double MinScale = 1.0;           // a seedling's scale; it grows linearly to MaxScale at MaxAge
    double MaxScale = 3.0;
    double MaxAge = 10.0;            // years
    double InitialAgeMax = 0.0;      // the first seeds start between 0 and this age
    double LifespanYears = 0.0;      // 0: no plant of it dies of age
    int32 SeedsPerYear = 3;          // spread by each plant past half its MaxAge
    double SpreadCm = 50.0;
    double SpreadVarianceCm = 150.0;
    double InitialPerHectare = 100.0;
    double MinSlopeDeg = 0.0, MaxSlopeDeg = 90.0;
    double MinHeightCm = -1.0e12, MaxHeightCm = 1.0e12;
};

// The ground over an area, sampled on a grid: each cell ground, a gap, or an obstacle (anything that is not ground: a
// building, a road, a rock); Clearance is each ground cell's distance to the nearest cell that is not ground.
struct FGround
{
    FVector2D Origin = FVector2D::ZeroVector;   // the first cell's centre
    double Cell = 100.0;
    int32 Width = 0, Height = 0;
    TArray<float> Z;
    TArray<FVector3f> Normal;
    TArray<uint8> Kind;                         // 0 gap, 1 ground, 2 obstacle
    TArray<float> ClearanceCm;

    /** The ground's height and slope at At, and the clearance there; false off the grid or off the ground. */
    bool Sample(const FVector2D& At, double& OutZ, double& OutSlopeDeg, double& OutClearanceCm) const;
    /** Each ground cell's chamfer distance to the nearest gap or obstacle (cells off the grid do not count). */
    void ComputeClearance();
};

struct FPlant
{
    FVector2D At = FVector2D::ZeroVector;
    int32 Species = 0;
    double Age = 0.0;
    double Scale = 1.0;
    bool bStanding = false;          // stood before the growth: never dies, never grows
};

struct FGrowSpec
{
    TArray<FSpecies> Species;
    FBox2D Area = FBox2D(ForceInit);
    int32 Years = 20;
    int32 Seed = 1;
    int32 MaxPlants = 20000;
    double AllowedOverlap = 0.0;     // two plants collide when nearer than (1 - this) times the sum of their radii
    double Deadline = 0.0;           // FPlatformTime::Seconds() past which the years stop
    const McpZones::FZoneMap* Zones = nullptr;   // with it, a species takes root only in the zones of its mask
    TArray<uint64> SpeciesZones;     // per species: bit z for zone z, 0 for any zone
};

struct FGrowth
{
    TArray<FPlant> Plants;           // the living ones, standing first
    int32 Years = 0, Seeded = 0, Crowded = 0, Shaded = 0, Aged = 0, Unfit = 0;
    bool bCapped = false;            // MaxPlants held seeds back
    bool bTimedOut = false;
};

// Plants hashed on a square grid by where they stand, for the plants within a radius of a point.
struct FPlantGrid
{
    double Cell = 100.0;
    TMap<FIntPoint, TArray<int32>> Cells;

    void Build(const TArray<FPlant>& Plants, const TArray<int32>& Which, double InCell);
    FIntPoint Key(const FVector2D& At) const { return FIntPoint(FMath::FloorToInt(At.X / Cell), FMath::FloorToInt(At.Y / Cell)); }
    /** Each plant hashed within Radius of At's cell neighbourhood (a superset: callers test the distance). */
    template <typename FEach>
    void Near(const FVector2D& At, double Radius, FEach&& Each) const
    {
        const FIntPoint Low = Key(At - FVector2D(Radius)), High = Key(At + FVector2D(Radius));
        for (int32 Y = Low.Y; Y <= High.Y; ++Y)
        {
            for (int32 X = Low.X; X <= High.X; ++X)
            {
                if (const TArray<int32>* Here = Cells.Find(FIntPoint(X, Y)))
                {
                    for (const int32 Index : *Here)
                    {
                        Each(Index);
                    }
                }
            }
        }
    }
};

double ScaleForAge(const FSpecies& Species, double Age);
double CollisionRadius(const FPlant& Plant, const TArray<FSpecies>& Species);
/** Whether two living plants collide: same layer, nearer than (1 - AllowedOverlap) times the sum of their radii. */
bool Collide(const FPlant& A, const FPlant& B, const TArray<FSpecies>& Species, double AllowedOverlap);
/** Whether Plant, which cannot grow in shade, stands in the shade of Other: a higher layer, or a larger shade in its own. */
bool ShadedBy(const FPlant& Plant, const FPlant& Other, const TArray<FSpecies>& Species);

/** The competition run over Ground for Spec's years from Standing (McpVegetationGrow.cpp). */
FGrowth Grow(const FGrowSpec& Spec, const FGround& Ground, const TArray<FPlant>& Standing);

// The audit's judgement of a set of plants (McpVegetationJudge.cpp): pairs that collide, plants in shade they cannot
// grow in, and each species' density over Area against its limits (negative: no limit).
struct FJudgeRules
{
    double AllowedOverlap = 0.0;
    FBox2D Area = FBox2D(ForceInit);
    TArray<double> MinPerHectare, MaxPerHectare;
};

struct FJudged
{
    TArray<FIntPoint> Collisions;    // plant index pairs, every one
    TArray<FIntPoint> Shade;         // (shaded plant, the plant shading it)
    TArray<int32> Count;
    TArray<double> PerHectare;
    TArray<int8> Density;            // per species: 1 within, -1 under, -2 over, 0 no limit
};

FJudged Judge(const TArray<FPlant>& Plants, const TArray<FSpecies>& Species, const FJudgeRules& Rules);

// The level (McpVegetationRead.cpp, McpVegetationGround.cpp).

/** A foliage type's own ecology fields (collision and shade radii, priority, procedural scale, age, seeding, slope and
    height ranges) as a species. */
FSpecies SpeciesOf(const UFoliageType* Type);

/** The ground over Area traced on cells of about CellCm (at most 512 x 512): Ground names what counts besides a
    landscape (with none named, any landscape). False with why past Deadline. */
bool ReadGround(UWorld* World, const FBox2D& Area, double CellCm, const TSet<const AActor*>& Ground, double Deadline, FGround& Out, FString& OutWhy);

/** The first solid thing under At that is not foliage or a volume, and whether it is ground; false over a gap. */
bool TraceGround(UWorld* World, const FVector2D& At, const TSet<const AActor*>& Ground, FHitResult& OutHit, bool& bOutGround);

struct FStanding
{
    FVector Location = FVector::ZeroVector;
    double Scale = 1.0;
    int32 Type = 0;                  // index into the types asked
    const AActor* FoliageActor = nullptr;
    int32 Instance = INDEX_NONE;
};

/** Every instance of Types inside Area (all of it when the box is invalid), across every foliage actor in World. */
TArray<FStanding> ReadStanding(UWorld* World, const TArray<UFoliageType*>& Types, const FBox2D& Area);

// What compile_vegetation and audit_vegetation are asked (McpVegetationAsk.cpp): the foliage types, each one's ecology
// (its own fields with the request's changes), the area, the rules, and what counts as ground.
struct FAsk
{
    TArray<UFoliageType*> Types;
    TArray<FString> TypePaths;
    TArray<FSpecies> Species;
    TArray<TSharedPtr<FJsonObject>> Entries;   // each species entry as asked (null for a type found in the level)
    FJudgeRules Rules;
    TSet<const AActor*> Ground;
    bool bZones = false;                       // zones were asked: the area is zoned and species keep to theirs
    McpZones::FZoneSpec Zones;
    TArray<uint64> SpeciesZones;               // per species, as FGrowSpec::SpeciesZones
};

// Zoning (McpVegetationZones.cpp): the plan's E3 foliage zoning, the area laid in zones by wave function collapse
// (McpZones) before the competition, each species growing only in its own zones.

/** Zone cells of CellCm over Area, each measured at its centre on Ground; OutMap holds the grid, its zones unset. */
void ZoneCells(const FGround& Ground, const FBox2D& Area, double CellCm, McpZones::FZoneMap& OutMap, TArray<McpZones::FZoneCell>& OutCells);

/** Ask.Zones laid over the area's ground before Deadline; false with OutMap.Why when no layout keeps the rules. */
bool LayZones(const FAsk& Ask, const FGround& Ground, double Deadline, McpZones::FZoneMap& OutMap);

/** The audit's ask for a compile's proof: Payload with the map laid (also set on Result as zoneMap) and the ground grid
    it was laid on, so the audit judges the map handed back on the ground read again. Payload itself without zones. */
TSharedPtr<FJsonObject> ZoneProofAsk(const FAsk& Ask, const McpZones::FZoneMap& Map, double GroundCellCm, const TSharedPtr<FJsonObject>& Payload,
                                     const TSharedPtr<FJsonObject>& Result);

/** Whether a species may grow in the zone at At (any zone when its mask is 0; never off the map). */
bool InItsZone(const McpZones::FZoneMap& Map, uint64 Mask, const FVector2D& At);

struct FZoneJudgement
{
    int32 Checked = 0, Failed = 0, Undecided = 0;
    TArray<FString> Violations;
};

/** The zones rule of audit_vegetation: with zones and zoneMap in Payload, the map judged on the ground read again
    (groundCellCm) and every instance against its species' zones. Nothing checked without them. */
FZoneJudgement JudgeZones(UWorld* World, const FAsk& Ask, const TArray<FStanding>& Standing, const TSharedPtr<FJsonObject>& Payload);

/** The ask read from Payload. bNeedArea and bNeedSpecies refuse without them; with no species, every foliage type with
    an instance in the area. Replies and returns false when the request cannot be read. */
bool ReadAsk(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket, const TSharedPtr<FJsonObject>& Payload,
             UWorld* World, bool bNeedArea, bool bNeedSpecies, FAsk& Out);

/** audit_vegetation's rules over Standing as a reply object: verdict pass, fail or inconclusive with each rule's tally
    (McpVegetationAudit.cpp). */
TSharedPtr<FJsonObject> Audit(UWorld* World, const FAsk& Ask, const TArray<FStanding>& Standing, const TSharedPtr<FJsonObject>& Payload);

bool HandleAuditVegetation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
bool HandleCompileVegetation(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket);
} // namespace McpVegetation
