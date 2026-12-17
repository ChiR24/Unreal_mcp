// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/Acoustics/McpAcousticAnalysis.h"

#include "Async/ParallelFor.h"
#include "CollisionQueryParams.h"
#include "CollisionShape.h"
#include "Components/PrimitiveComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Engine/StaticMesh.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Materials/MaterialInterface.h"
#include "PhysicalMaterials/PhysicalMaterial.h"
#include "Sound/AudioVolume.h"
#include MCP_HIT_RESULT_HEADER

namespace McpAcousticAnalysis
{
namespace
{
constexpr int32 ScanMaxCells = 1500000;

// The words that name a component's surface: its physical materials, materials, mesh, component and actor label.
FString ComponentWords(const UPrimitiveComponent* Component)
{
    FString Words = Component->GetName();
    if (const AActor* Owner = Component->GetOwner())
    {
        Words += TEXT(" ") + Owner->GetActorLabel();
    }
    if (const UStaticMeshComponent* Mesh = Cast<UStaticMeshComponent>(Component))
    {
        Words += Mesh->GetStaticMesh() ? TEXT(" ") + Mesh->GetStaticMesh()->GetName() : FString();
    }
    for (int32 Slot = 0; Slot < Component->GetNumMaterials(); ++Slot)
    {
        if (const UMaterialInterface* Material = Component->GetMaterial(Slot))
        {
            Words += TEXT(" ") + Material->GetName();
            if (const UPhysicalMaterial* Physical = Material->GetPhysicalMaterial())
            {
                Words += TEXT(" ") + Physical->GetName();
            }
        }
    }
    if (Component->GetClass()->GetName().Contains(TEXT("Landscape")))
    {
        Words += TEXT(" earth");
    }
    return Words;
}

// The direction the walls run: hit normals of rays across the room's middle, folded into 90 degrees, the fullest bin.
double WallYaw(UWorld* World, const FVector& Centre, const FCollisionQueryParams& Params)
{
    double Bins[90] = {};
    for (int32 Ray = 0; Ray < 360; ++Ray)
    {
        const FVector Direction(FMath::Cos(FMath::DegreesToRadians(Ray + 0.5)), FMath::Sin(FMath::DegreesToRadians(Ray + 0.5)), 0.0);
        FHitResult Hit;
        if (World->LineTraceSingleByChannel(Hit, Centre, Centre + Direction * 20000.0, ECC_Visibility, Params) && FMath::Abs(Hit.ImpactNormal.Z) < 0.5)
        {
            const double Yaw = FMath::Fmod(FMath::RadiansToDegrees(FMath::Atan2(Hit.ImpactNormal.Y, Hit.ImpactNormal.X)) + 360.0, 90.0);
            Bins[FMath::Clamp(int32(Yaw), 0, 89)] += 1.0;
        }
    }
    int32 Best = 0;
    for (int32 Bin = 1; Bin < 90; ++Bin)
    {
        Best = Bins[Bin] > Bins[Best] ? Bin : Best;
    }
    return Bins[Best] > 0.0 ? double(Best) + 0.5 - (Best >= 45 ? 90.0 : 0.0) : 0.0;
}
} // namespace

TArray<McpAcoustic::FSurface> ScanSurfaces(const FOptions& Options)
{
    TArray<McpAcoustic::FSurface> Out = McpAcoustic::Surfaces();
    for (const TPair<FString, McpAcoustic::FSurface>& Override : Options.Overrides)
    {
        Out.Add(Override.Value);
    }
    return Out;
}

int32 SurfaceIndex(const FString& Words, const FOptions& Options, const TArray<McpAcoustic::FSurface>& Surfaces)
{
    const FString Lower = Words.ToLower();
    for (int32 At = 0; At < Options.Overrides.Num(); ++At)
    {
        if (Lower.Contains(Options.Overrides[At].Key.ToLower()))
        {
            return McpAcoustic::Surfaces().Num() + At; // the override's own entry, whatever it is named
        }
    }
    const FString Name = McpAcoustic::SurfaceForName(Lower).Name;
    return Surfaces.IndexOfByPredicate([&Name](const McpAcoustic::FSurface& Surface) { return Surface.Name == Name; });
}

bool Scan(UWorld* World, const FOptions& Options, FResult& Out, McpAcousticTrace::FTrace& OutTrace, FString& OutError, FString& OutCode)
{
    FCollisionQueryParams Complex(SCENE_QUERY_STAT(McpAcousticScan), true);
    Complex.bReturnPhysicalMaterial = true;
    const double Yaw = Options.YawDeg.IsSet() ? Options.YawDeg.GetValue() : WallYaw(World, Options.Centre, Complex);
    const FQuat Turn(FRotator(0.0, Yaw, 0.0));
    McpAcousticRooms::FGrid& Grid = Out.Grid;
    // The cube root of the region's volume over the cell budget, taken axis by axis: the product of three vast sides is
    // past what a double holds, their cube roots' product is not.
    const double Third = 1.0 / 3.0;
    const double Side = FMath::Pow(Options.Size.X / ScanMaxCells, Third) * FMath::Pow(Options.Size.Y, Third) * FMath::Pow(Options.Size.Z, Third);
    Grid.Cell = Options.CellCm > 0.0 ? Options.CellCm : FMath::Max(20.0, 5.0 * FMath::CeilToDouble(Side / 5.0));
    // Counted in doubles before any is made an integer: a vast region at a small cell is past what an int holds.
    const FVector Count(FMath::CeilToDouble(Options.Size.X / Grid.Cell), FMath::CeilToDouble(Options.Size.Y / Grid.Cell), FMath::CeilToDouble(Options.Size.Z / Grid.Cell));
    // mcp-cap: bound size (at most 6 million cells: refused past it, never cut)
    if (!FMath::IsFinite(Grid.Cell) || !(Count.GetMin() >= 1.0) || !(Count.X * Count.Y * Count.Z <= 4.0 * ScanMaxCells))
    {
        OutError = FString::Printf(TEXT("A %.0f cm cell gives %.0f x %.0f x %.0f cells, too many: give a larger cellSize or a smaller region."), Grid.Cell, Count.X, Count.Y, Count.Z);
        OutCode = TEXT("INVALID_ARGUMENT");
        return false;
    }
    Grid.Size = FIntVector(int32(Count.X), int32(Count.Y), int32(Count.Z));
    Grid.Frame = FTransform(Turn, Options.Centre - Turn.RotateVector(FVector(Grid.Size) * Grid.Cell * 0.5));
    const int32 Total = Grid.Size.X * Grid.Size.Y * Grid.Size.Z;
    Grid.Cells.Init(McpAcousticRooms::ECell::Air, Total);
    const FCollisionShape Box = FCollisionShape::MakeBox(FVector(Grid.Cell * 0.49));
    const FCollisionQueryParams Simple(SCENE_QUERY_STAT(McpAcousticScanSimple), false);
    ParallelFor(Grid.Size.Z * Grid.Size.Y, [&](int32 Row)
    {
        for (int32 X = 0; X < Grid.Size.X; ++X)
        {
            const int32 Cell = Row * Grid.Size.X + X;
            const FVector At = Grid.Centre(Cell);
            if (World->OverlapBlockingTestByChannel(At, Turn, ECC_Visibility, Box, Simple) ||
                World->OverlapBlockingTestByChannel(At, Turn, ECC_Visibility, Box, Complex))
            {
                Grid.Cells[Cell] = McpAcousticRooms::ECell::Solid;
            }
        }
    });
    // Outside: air on the region's edge, and air a column sees open sky from.
    for (int32 Cell = 0; Cell < Total; ++Cell)
    {
        const FIntVector C = Grid.Coord(Cell);
        const bool bEdge = C.X == 0 || C.Y == 0 || C.Z == 0 || C.X == Grid.Size.X - 1 || C.Y == Grid.Size.Y - 1 || C.Z == Grid.Size.Z - 1;
        if (bEdge && Grid.Cells[Cell] == McpAcousticRooms::ECell::Air)
        {
            Grid.Cells[Cell] = McpAcousticRooms::ECell::Outside;
        }
    }
    ParallelFor(Grid.Size.X * Grid.Size.Y, [&](int32 Column)
    {
        const int32 X = Column % Grid.Size.X, Y = Column / Grid.Size.X;
        const FVector Top = Grid.Centre(Grid.Index(X, Y, Grid.Size.Z - 1));
        FHitResult Hit;
        if (World->LineTraceSingleByChannel(Hit, Top, Top + FVector::UpVector * 100000.0, ECC_Visibility, Complex))
        {
            return;
        }
        for (int32 Z = Grid.Size.Z - 1; Z >= 0 && Grid.Cells[Grid.Index(X, Y, Z)] != McpAcousticRooms::ECell::Solid; --Z)
        {
            Grid.Cells[Grid.Index(X, Y, Z)] = McpAcousticRooms::ECell::Outside;
        }
    });

    // Surfaces: the built-in ones, the caller's, and a surface per component a ray can hit. A ray leaves the region
    // through doorways and windows and flies on from what it hits out there, so every component the trace can see is
    // read, not only those in the region.
    Out.Surfaces = ScanSurfaces(Options);
    TSharedRef<TMap<const UPrimitiveComponent*, int32>> ByComponent = MakeShared<TMap<const UPrimitiveComponent*, int32>>();
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        if (It->IsA<AAudioVolume>())
        {
            continue;
        }
        TArray<UPrimitiveComponent*> Components;
        It->GetComponents<UPrimitiveComponent>(Components);
        for (const UPrimitiveComponent* Component : Components)
        {
            if (Component->IsRegistered() && Component->IsQueryCollisionEnabled())
            {
                ByComponent->Add(Component, SurfaceIndex(ComponentWords(Component), Options, Out.Surfaces));
            }
        }
    }
    const int32 Fallback = Out.Surfaces.IndexOfByPredicate([](const McpAcoustic::FSurface& Surface) { return Surface.Name == TEXT("plaster"); });
    OutTrace = [World, Complex, ByComponent, Fallback](const FVector& From, const FVector& Direction, double MaxDistance, McpAcousticTrace::FHit& Hit)
    {
        FHitResult Result;
        if (!World->LineTraceSingleByChannel(Result, From, From + Direction * MaxDistance, ECC_Visibility, Complex) || Result.bStartPenetrating)
        {
            return false;
        }
        Hit.Distance = Result.Distance;
        Hit.Normal = FVector::DotProduct(Result.ImpactNormal, Direction) > 0.0 ? -Result.ImpactNormal : Result.ImpactNormal;
        const int32* Found = ByComponent->Find(Result.GetComponent());
        Hit.Surface = Found ? *Found : Fallback;
        return true;
    };
    return true;
}
} // namespace McpAcousticAnalysis
