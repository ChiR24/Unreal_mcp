#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/Landscape/McpLandscapeShared.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Landscape.h"
#include "LandscapeComponent.h"
#include "LandscapeEdit.h"
#include "LandscapeInfo.h"
#include "LandscapeSplineControlPoint.h"
#include "LandscapeSplineSegment.h"
#include "LandscapeSplinesComponent.h"
#include "Misc/App.h"
#include "UObject/UnrealType.h"
#if MCP_HAS_LANDSCAPE_EDIT_LAYER_CLASSES
#include "LandscapeEditLayer.h"
#endif

namespace McpLandscapeHandlers {
// A point is {position: {x, y[, z]}}, the one form the points schema admits; z defaults to 0 (the landscape snaps it).
bool McpReadLandscapeSplinePoint(const TSharedPtr<FJsonValue> &PointValue, FVector &OutPoint)
{
    const TSharedPtr<FJsonObject> *PointObject = nullptr;
    const TSharedPtr<FJsonObject> *Position = nullptr;
    double X = 0.0;
    double Y = 0.0;
    double Z = 0.0;
    if (!PointValue.IsValid() || !PointValue->TryGetObject(PointObject) || !(*PointObject)->TryGetObjectField(TEXT("position"), Position) ||
        !(*Position)->TryGetNumberField(TEXT("x"), X) || !(*Position)->TryGetNumberField(TEXT("y"), Y))
    {
        return false;
    }
    (*Position)->TryGetNumberField(TEXT("z"), Z);
    OutPoint = FVector(X, Y, Z);
    return true;
}
static TArray<TObjectPtr<ULandscapeSplineSegment>> *McpGetLandscapeSplineSegments(ULandscapeSplinesComponent *SplinesComponent)
{
    if (!SplinesComponent)
    {
        return nullptr;
    }

#if MCP_HAS_LANDSCAPE_SPLINE_ACCESSORS
    return &SplinesComponent->GetSegments();
#else
    FArrayProperty *SegmentsProperty = FindFProperty<FArrayProperty>(SplinesComponent->GetClass(), TEXT("Segments"));
    return SegmentsProperty
               ? SegmentsProperty->ContainerPtrToValuePtr<TArray<TObjectPtr<ULandscapeSplineSegment>>>(SplinesComponent)
               : nullptr;
#endif
}
TArray<TObjectPtr<ULandscapeSplineControlPoint>> *McpGetLandscapeSplineControlPoints(ULandscapeSplinesComponent *SplinesComponent)
{
    if (!SplinesComponent)
    {
        return nullptr;
    }

#if MCP_HAS_LANDSCAPE_SPLINE_ACCESSORS
    return &SplinesComponent->GetControlPoints();
#else
    FArrayProperty *ControlPointsProperty = FindFProperty<FArrayProperty>(SplinesComponent->GetClass(), TEXT("ControlPoints"));
    return ControlPointsProperty
               ? ControlPointsProperty->ContainerPtrToValuePtr<TArray<TObjectPtr<ULandscapeSplineControlPoint>>>(SplinesComponent)
               : nullptr;
#endif
}
void McpClearLandscapeSplines(ULandscapeSplinesComponent *SplinesComponent)
{
    if (!SplinesComponent)
    {
        return;
    }

    TArray<TObjectPtr<ULandscapeSplineSegment>> *Segments = McpGetLandscapeSplineSegments(SplinesComponent);
    TArray<TObjectPtr<ULandscapeSplineControlPoint>> *ControlPoints = McpGetLandscapeSplineControlPoints(SplinesComponent);
    if (!Segments || !ControlPoints)
    {
        return;
    }

    for (TObjectPtr<ULandscapeSplineSegment> &SegmentPtr : *Segments)
    {
        if (ULandscapeSplineSegment *Segment = SegmentPtr.Get())
        {
            Segment->Modify();
            Segment->DeleteSplinePoints();
        }
    }
    for (TObjectPtr<ULandscapeSplineControlPoint> &ControlPointPtr : *ControlPoints)
    {
        if (ULandscapeSplineControlPoint *ControlPoint = ControlPointPtr.Get())
        {
            ControlPoint->Modify();
            ControlPoint->DeleteSplinePoints();
        }
    }

    Segments->Empty();
    ControlPoints->Empty();
}
ULandscapeSplineSegment *McpAddLandscapeSplineSegment(ULandscapeSplinesComponent *SplinesComponent,
                                                            ULandscapeSplineControlPoint *Start,
                                                            ULandscapeSplineControlPoint *End)
{
    if (!SplinesComponent || !Start || !End || Start == End)
    {
        return nullptr;
    }

    TArray<TObjectPtr<ULandscapeSplineSegment>> *Segments = McpGetLandscapeSplineSegments(SplinesComponent);
    if (!Segments)
    {
        return nullptr;
    }

    ULandscapeSplineSegment *Segment = NewObject<ULandscapeSplineSegment>(SplinesComponent, NAME_None, RF_Transactional);
    if (!Segment)
    {
        return nullptr;
    }

    Segments->Add(Segment);
    Segment->Connections[0].ControlPoint = Start;
    Segment->Connections[1].ControlPoint = End;
    Segment->Connections[0].SocketName = Start->GetBestConnectionTo(End->Location);
    Segment->Connections[1].SocketName = End->GetBestConnectionTo(Start->Location);

    FVector StartLocation;
    FRotator StartRotation;
    FVector EndLocation;
    FRotator EndRotation;
    Start->GetConnectionLocationAndRotation(Segment->Connections[0].SocketName, StartLocation, StartRotation);
    End->GetConnectionLocationAndRotation(Segment->Connections[1].SocketName, EndLocation, EndRotation);
    Segment->Connections[0].TangentLen = static_cast<float>((EndLocation - StartLocation).Size());
    Segment->Connections[1].TangentLen = Segment->Connections[0].TangentLen;
    Segment->AutoFlipTangents();

    Start->ConnectedSegments.Add(FLandscapeSplineConnection(Segment, 0));
    End->ConnectedSegments.Add(FLandscapeSplineConnection(Segment, 1));
    return Segment;
}

#if !MCP_HAS_LANDSCAPE_EDIT_LAYERS_ONLY
// The landscape vertices the splines' bounds cover (in the landscape's own grid, clipped to it), as ApplySplines finds
// where each control point and segment can write; false when they cover none.
bool McpLandscapeSplinesRegion(ALandscape &Landscape, ULandscapeInfo &Info, int32 &MinX, int32 &MinY, int32 &MaxX, int32 &MaxY)
{
    ULandscapeSplinesComponent *Splines = Landscape.GetSplinesComponent();
    int32 LandscapeMinX, LandscapeMinY, LandscapeMaxX, LandscapeMaxY;
    if (!Splines || !Info.GetLandscapeExtent(LandscapeMinX, LandscapeMinY, LandscapeMaxX, LandscapeMaxY))
    {
        return false;
    }
    const FMatrix ToLandscape = Splines->GetComponentTransform().GetRelativeTransform(Landscape.LandscapeActorToWorld()).ToMatrixWithScale();
    FBox Bounds(ForceInit);
    for (const ULandscapeSplineControlPoint *Point : *McpGetLandscapeSplineControlPoints(Splines))
    {
        Bounds += Point ? Point->GetBounds().TransformBy(ToLandscape) : FBox(ForceInit);
    }
    for (const ULandscapeSplineSegment *Segment : *McpGetLandscapeSplineSegments(Splines))
    {
        Bounds += Segment ? Segment->GetBounds().TransformBy(ToLandscape) : FBox(ForceInit);
    }
    MinX = FMath::Max(FMath::FloorToInt(Bounds.Min.X), LandscapeMinX);
    MinY = FMath::Max(FMath::FloorToInt(Bounds.Min.Y), LandscapeMinY);
    MaxX = FMath::Min(FMath::CeilToInt(Bounds.Max.X), LandscapeMaxX);
    MaxY = FMath::Min(FMath::CeilToInt(Bounds.Max.Y), LandscapeMaxY);
    return Bounds.IsValid && MinX <= MaxX && MinY <= MaxY;
}
#endif

namespace {
// The edit layer reserved for landscape splines: the layer of the splines class from 5.5, the reserved guid before.
const FLandscapeLayer *McpFindLandscapeSplinesLayer(ALandscape *Landscape)
{
#if MCP_HAS_LANDSCAPE_FIND_LAYER_CONST
    return Landscape->FindLayerOfTypeConst(ULandscapeEditLayerSplines::StaticClass());
#elif MCP_HAS_LANDSCAPE_EDIT_LAYER_CLASSES
    return Landscape->FindLayerOfType(ULandscapeEditLayerSplines::StaticClass());
#else
    return Landscape->GetLandscapeSplinesReservedLayer();
#endif
}
} // namespace

// With edit layers the engine applies splines only to the edit layer reserved for them, rebuilt from the splines at
// the next merge (bOutMerge: the caller's, after its undo step), so the splines changed no heights until that layer
// existed. It is found, else added as the Landscape mode's layer list adds it; a layer that holds sculpting is never
// reserved, which clears it. Without edit layers (5.6 and older) the splines are written into the heights, as Apply
// Splines does.
bool McpApplyLandscapeSplinesToTerrain(ALandscape *Landscape, const TSharedPtr<FJsonObject> &Resp, bool &bOutMerge)
{
    ULandscapeInfo *Info = Landscape->GetLandscapeInfo();
    bOutMerge = false;
#if !MCP_HAS_LANDSCAPE_EDIT_LAYERS_ONLY
    if (!Landscape->HasLayersContent())
    {
        // ApplySplines lists the components it changed only for a landscape with edit layers, so without them that list
        // was always empty and every spline read as crossing none of the landscape: the heights under the splines are
        // compared before and after instead.
        int32 MinX = 0, MinY = 0, MaxX = -1, MaxY = -1;
        const bool bCrosses = Info && McpLandscapeSplinesRegion(*Landscape, *Info, MinX, MinY, MaxX, MaxY);
        // The rows FromY..ToY of the region, uint16 a vertex.
        const auto Read = [&](TArray<uint16> &Out, int32 FromY, int32 ToY) {
            Out.SetNumZeroed((MaxX - MinX + 1) * (ToY - FromY + 1));
            int32 X0 = MinX, Y0 = FromY, X1 = MaxX, Y1 = ToY;
            FLandscapeEditDataInterface(Info).GetHeightData(X0, Y0, X1, Y1, Out.GetData(), 0);
        };
        TArray<uint16> Before;
        if (bCrosses)
        {
            Read(Before, MinY, MaxY);
        }
        TSet<TObjectPtr<ULandscapeComponent>> Unused;
        const bool bRan = Info && Info->ApplySplines(false, &Unused);
        int32 Moved = 0;
        // After is read a band of rows at a time: one copy of the region is held, not two.
        constexpr int32 BandRows = 256;
        TArray<uint16> After;
        for (int32 FromY = MinY; bCrosses && bRan && FromY <= MaxY; FromY += BandRows)
        {
            const int32 ToY = FMath::Min(FromY + BandRows - 1, MaxY);
            Read(After, FromY, ToY);
            const int32 Offset = (FromY - MinY) * (MaxX - MinX + 1);
            for (int32 Index = 0; Index < After.Num(); ++Index)
            {
                Moved += Before[Offset + Index] != After[Index] ? 1 : 0;
            }
        }
        // Whether any point may move the ground at all: with raise and lower both off, the splines shape none of it.
        bool bShapes = false;
        ULandscapeSplinesComponent *Splines = Landscape->GetSplinesComponent();
        if (TArray<TObjectPtr<ULandscapeSplineControlPoint>> *Points = Splines ? McpGetLandscapeSplineControlPoints(Splines) : nullptr)
        {
            for (const ULandscapeSplineControlPoint *Point : *Points)
            {
                bShapes |= Point && (Point->bRaiseTerrain || Point->bLowerTerrain);
            }
        }
        Resp->SetNumberField(TEXT("verticesMoved"), Moved);
        Resp->SetStringField(TEXT("terrainNote"), Moved > 0
            ? TEXT("The landscape has no edit layers, so the splines were written into its heights: a later call does not take them back (undo does).")
            : !bCrosses ? TEXT("The splines cross none of the landscape.")
            : !bShapes  ? TEXT("raiseTerrain and lowerTerrain are both off, so the splines move no height (turn either on to shape the ground).")
                        : TEXT("The splines cross the landscape where it already lies at their height, so no height moved (raise or lower the points, or allow lowerTerrain)."));
        return Moved > 0;
    }
#endif
    const FLandscapeLayer *Layer = McpFindLandscapeSplinesLayer(Landscape);
    const bool bCreated = !Layer && !Landscape->IsMaxLayersReached();
    if (bCreated)
    {
#if MCP_HAS_LANDSCAPE_EDIT_LAYER_CLASSES
        Landscape->CreateLayer(FName(TEXT("Splines")), ULandscapeEditLayerSplines::StaticClass());
#else
        const int32 LayerIndex = Landscape->CreateLayer(FName(TEXT("Splines")));
        if (LayerIndex != INDEX_NONE)
        {
            Landscape->SetLandscapeSplinesReservedLayer(LayerIndex);
        }
#endif
        Layer = McpFindLandscapeSplinesLayer(Landscape);
    }
    FString Note;
    if (!Layer)
    {
        Note = bCreated ? TEXT("The engine refused to add a Splines edit layer, the only layer splines shape the terrain through.")
                        : TEXT("The landscape already has as many edit layers as Project Settings > Landscape > Max Number Of Layers allows, so no Splines layer, the only layer splines shape the terrain through, could be added: delete a layer or raise that setting, then call again.");
    }
    else if (!Info || !Info->AreAllComponentsRegistered())
    {
        Note = TEXT("Part of the landscape is not loaded, and the engine shapes the terrain to splines only when all of it is: load it all (World Partition), then call again.");
    }
    else if (!FApp::CanEverRender())
    {
        Note = LandscapeUnmergedNote(Landscape, TEXT("The splines shape the terrain when the layers merge (saving the level keeps them)"));
    }
    if (Layer)
    {
#if MCP_HAS_LANDSCAPE_EDIT_LAYER_NAME
        Resp->SetStringField(TEXT("splinesLayer"), Layer->EditLayer ? Layer->EditLayer->GetName().ToString() : FString());
#else
        Resp->SetStringField(TEXT("splinesLayer"), Layer->Name.ToString());
#endif
        Resp->SetBoolField(TEXT("splinesLayerCreated"), bCreated);
        Landscape->RequestSplineLayerUpdate();
    }
    if (!Note.IsEmpty())
    {
        Resp->SetStringField(TEXT("terrainNote"), Note);
    }
    bOutMerge = Layer && Note.IsEmpty();
    return bOutMerge;
}

} // namespace McpLandscapeHandlers
