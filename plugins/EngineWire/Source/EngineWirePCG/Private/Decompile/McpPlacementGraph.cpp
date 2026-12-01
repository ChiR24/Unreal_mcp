// Copyright (c) 2025 EngineWire Contributors
//
// The decompiled parts written as a PCG graph (McpPlacementDecompile.h). Per part: a row is two Create Points ends, a
// linear Create Spline and a Spline Sampler taking N samples; a grid is such a row copied (Copy Points, positions only)
// onto each point of another; a ring is a closed Create Spline through K points on its circle (K a multiple of N, so
// every sample falls on a control point, where the curve meets the circle) sampled N times. Each then passes a
// Transform Points node holding its turn and scale and a Static Mesh Spawner of its mesh. Points stay a Create Points
// node of their own transforms. Nodes are found by class path and set by property name (on the settings, or in one of
// their structs), so an engine whose PCG lacks one leaves that part as points and says so.

#include "Decompile/McpPlacementGraph.h"

#if MCP_HAS_PCG
#include "Elements/PCGCreatePoints.h"
#include "PCGPoint.h"
#include "UObject/UnrealType.h"

namespace McpPlacement
{
namespace
{
FString VecText(const FVector& V) { return FString::Printf(TEXT("(X=%.17g,Y=%.17g,Z=%.17g)"), V.X, V.Y, V.Z); }
FString RotText(const FRotator& R) { return FString::Printf(TEXT("(Pitch=%.17g,Yaw=%.17g,Roll=%.17g)"), R.Pitch, R.Yaw, R.Roll); }

// A property of the settings by name: on the class itself, or a field of one of its struct properties (the Spline
// Sampler keeps Mode and NumSamples in SamplerParams). Container moves to that struct's memory when it is one.
FProperty* SettingsProperty(UClass* Class, const TCHAR* Name, void*& Container)
{
    if (FProperty* Direct = Class->FindPropertyByName(Name))
    {
        return Direct;
    }
    for (TFieldIterator<FStructProperty> It(Class); It; ++It)
    {
        if (FProperty* Inner = It->Struct->FindPropertyByName(Name))
        {
            Container = It->ContainerPtrToValuePtr<void>(Container);
            return Inner;
        }
    }
    return nullptr;
}

struct FWriter
{
    UPCGGraph* Graph = nullptr;
    int32 Row = 0, Column = 0;
    FString Missing;

    // A node of the PCG settings class Name, with each property set from its text form; null (Missing says what) when
    // this engine has no such class or property.
    UPCGNode* Node(const TCHAR* Name, std::initializer_list<TPair<const TCHAR*, FString>> Values, UPCGSettings** OutSettings = nullptr)
    {
        UClass* Class = FindObject<UClass>(nullptr, *FString::Printf(TEXT("/Script/PCG.%s"), Name));
        UPCGSettings* Settings = nullptr;
        UPCGNode* Made = Class ? Graph->AddNodeOfType(Class, Settings) : nullptr;
        if (!Made || !Settings)
        {
            Missing = FString::Printf(TEXT("this engine's PCG has no %s"), Name);
            return nullptr;
        }
        Settings->Modify();
        for (const TPair<const TCHAR*, FString>& Each : Values)
        {
            void* Container = Settings;
            FProperty* Property = SettingsProperty(Class, Each.Key, Container);
            if (!Property || !Property->ImportText_Direct(*Each.Value, Property->ContainerPtrToValuePtr<void>(Container), Settings, PPF_None))
            {
                Missing = FString::Printf(TEXT("this engine's %s has no %s"), Name, Each.Key);
                Graph->RemoveNode(Made);
                return nullptr;
            }
        }
        Made->SetNodePosition(Column++ * 350, Row * 300);
        if (OutSettings) *OutSettings = Settings;
        return Made;
    }

    void Link(UPCGNode* From, UPCGNode* To, FName ToLabel = NAME_None)
    {
        const FName Out = From->GetOutputPins().Num() > 0 ? From->GetOutputPins()[0]->Properties.Label : PCGPinConstants::DefaultOutputLabel;
        const FName In = !ToLabel.IsNone() ? ToLabel : To->GetInputPins().Num() > 0 ? To->GetInputPins()[0]->Properties.Label : PCGPinConstants::DefaultInputLabel;
        Graph->AddEdge(From, Out, To, In);
    }

    // Create Points of these transforms, in world space with no culling (as compile_biome writes them).
    UPCGNode* Points(const TArray<FTransform>& Transforms)
    {
        UPCGSettings* Settings = nullptr;
        UPCGNode* Made = Node(TEXT("PCGCreatePointsSettings"), {{TEXT("bCullPointsOutsideVolume"), TEXT("False")}}, &Settings);
        // PCG does not export UPCGCreatePointsSettings (no MinimalAPI: its StaticClass does not link from another module
        // on every engine), so the settings Node made from that class name are taken as one by the same name.
        UPCGCreatePointsSettings* Create = Settings && Settings->GetClass()->GetFName() == FName(TEXT("PCGCreatePointsSettings"))
            ? static_cast<UPCGCreatePointsSettings*>(Settings) : nullptr;
        if (!Create) return nullptr;
        for (const TCHAR* Space : {TEXT("CoordinateSpace"), TEXT("GridPivot")})
        {
            if (FEnumProperty* Property = FindFProperty<FEnumProperty>(Create->GetClass(), Space))
            {
                Property->GetUnderlyingProperty()->SetIntPropertyValue(Property->ContainerPtrToValuePtr<void>(Create), static_cast<int64>(0));
                break;
            }
        }
        Create->PointsToCreate.Reset();
        for (const FTransform& Each : Transforms)
        {
            FPCGPoint& Point = Create->PointsToCreate.Emplace_GetRef();
            Point.Transform = Each;
            Point.Density = 1.0f;
            Point.Seed = Create->PointsToCreate.Num();
        }
        return Made;
    }

    // N samples, end to end, of a spline through these points.
    UPCGNode* Sampled(const TArray<FVector>& Through, bool bClosed, bool bLinear, int32 N)
    {
        TArray<FTransform> Ends;
        for (const FVector& At : Through) Ends.Add(FTransform(At));
        UPCGNode* Control = Points(Ends);
        UPCGNode* Spline = Control ? Node(TEXT("PCGCreateSplineSettings"), {{TEXT("bClosedLoop"), bClosed ? TEXT("True") : TEXT("False")}, {TEXT("bLinear"), bLinear ? TEXT("True") : TEXT("False")}}) : nullptr;
        UPCGSettings* SamplerSettings = nullptr;
        UPCGNode* Sampler = Spline ? Node(TEXT("PCGSplineSamplerSettings"), {{TEXT("Mode"), TEXT("NumberOfSamples")}, {TEXT("NumSamples"), FString::FromInt(N)}}, &SamplerSettings) : nullptr;
        if (!Sampler) return nullptr;
        // With no bounding shape the sampler keeps only the samples inside the actor's bounds (where the engine has
        // bUnbounded): a grid's offsets row is sampled at the origin, far outside them, and came out empty.
        void* Container = SamplerSettings;
        if (FBoolProperty* Unbounded = CastField<FBoolProperty>(SettingsProperty(SamplerSettings->GetClass(), TEXT("bUnbounded"), Container)))
        {
            Unbounded->SetPropertyValue_InContainer(Container, true);
        }
        Link(Control, Spline);
        Link(Spline, Sampler);
        return Sampler;
    }

    UPCGNode* Rule(const FPart& Part)
    {
        if (Part.Rule == ERule::Row)
        {
            return Sampled({Part.A, Part.A + (Part.N - 1) * Part.B}, false, true, Part.N);
        }
        if (Part.Rule == ERule::Grid)
        {
            UPCGNode* Rows = Sampled({Part.A, Part.A + (Part.N - 1) * Part.B}, false, true, Part.N);
            UPCGNode* Along = Rows ? Sampled({FVector::ZeroVector, (Part.M - 1) * Part.C}, false, true, Part.M) : nullptr;
            // Positions only: with the default Relative inheritance Copy Points still turns and scales each offset by its
            // target point's transform whatever bApplyTarget... say, and the sampled row's points carry the sampler's own.
            UPCGNode* Copy = Along ? Node(TEXT("PCGCopyPointsSettings"), {{TEXT("RotationInheritance"), TEXT("Source")}, {TEXT("ScaleInheritance"), TEXT("Source")},
                {TEXT("bApplyTargetRotationToPositions"), TEXT("False")}, {TEXT("bApplyTargetScaleToPositions"), TEXT("False")}}) : nullptr;
            if (!Copy) return nullptr;
            Link(Along, Copy, TEXT("Source"));
            Link(Rows, Copy, TEXT("Target"));
            return Copy;
        }
        const int32 K = Part.N * FMath::DivideAndRoundUp(32, Part.N);
        TArray<FVector> Circle;
        for (int32 I = 0; I < K; ++I)
        {
            const double Theta = FMath::DegreesToRadians(Part.Start + I * FMath::Sign(Part.Step) * 360.0 / K);
            Circle.Add(Part.Centre + Part.Radius * FVector(FMath::Cos(Theta), FMath::Sin(Theta), 0.0));
        }
        return Sampled(Circle, true, false, Part.N);
    }
};
} // namespace

bool WriteGraph(UPCGGraph* Graph, TArray<FPart>& Parts, FString& OutError)
{
    Graph->Modify();
    TArray<UPCGNode*> Old(Graph->GetNodes());
    for (UPCGNode* Each : Old) Graph->RemoveNode(Each);
    FWriter W;
    W.Graph = Graph;
    for (FPart& Part : Parts)
    {
        W.Column = 0;
        UPCGNode* Last = nullptr;
        if (Part.Rule != ERule::Points)
        {
            const FRotator Turn = Part.Turn.Rotator();
            UPCGNode* Rule = W.Rule(Part);
            UPCGNode* Transform = Rule ? W.Node(TEXT("PCGTransformPointsSettings"), {{TEXT("RotationMin"), RotText(Turn)}, {TEXT("RotationMax"), RotText(Turn)},
                {TEXT("bAbsoluteRotation"), Part.bAbsolute ? TEXT("True") : TEXT("False")}, {TEXT("ScaleMin"), VecText(Part.Scale)}, {TEXT("ScaleMax"), VecText(Part.Scale)},
                {TEXT("bAbsoluteScale"), TEXT("True")}, {TEXT("bUniformScale"), TEXT("False")}}) : nullptr;
            if (Transform) W.Link(Rule, Transform);
            Last = Transform;
            if (!Last)
            {
                // This engine's PCG cannot run the rule: the part stays its own points.
                Part.Rule = ERule::Points;
                Part.Why = W.Missing;
                W.Column = 0;
            }
        }
        if (!Last)
        {
            TArray<FTransform> Own;
            for (const FMcpCadInstance& Each : Part.Instances)
            {
                Own.Add(FTransform(FRotator(Each.Rotation.X, Each.Rotation.Y, Each.Rotation.Z), Each.Position, Each.Scale));
            }
            Last = W.Points(Own);
        }
        UPCGSettings* SpawnSettings = nullptr;
        UPCGNode* Spawner = Last ? Graph->AddNodeOfType(UPCGStaticMeshSpawnerSettings::StaticClass(), SpawnSettings) : nullptr;
        if (!Spawner || !McpPCGHandlers::ApplyStaticMeshSpawnerMeshPath(SpawnSettings, Part.Mesh.ToString(), OutError))
        {
            OutError = OutError.IsEmpty() ? TEXT("The PCG graph refused a Create Points or Static Mesh Spawner node.") : OutError;
            return false;
        }
        Spawner->SetNodePosition(W.Column * 350, W.Row * 300);
        W.Link(Last, Spawner);
        ++W.Row;
    }
    Graph->MarkPackageDirty();
    return true;
}
} // namespace McpPlacement
#endif
