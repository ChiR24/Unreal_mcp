// McpMeshMasksTests.cpp: the masks measured on a box, from outside and as a room from inside, and baked into a mesh asset by the
// call a client sends.
#include "Domains/AssetWorkflow/Finish/McpMeshMasks.h"
#include "Domains/AssetWorkflow/Finish/McpMeshMasksFolds.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"
#include "Testing/McpIsolatedTest.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "DynamicMesh/DynamicMesh3.h"
#include "DynamicMesh/Operations/MergeCoincidentMeshEdges.h"
#include "Engine/StaticMesh.h"
#include "Generators/MinimalBoxMeshGenerator.h"
#include "Generators/SweepGenerator.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Operations/MeshBoolean.h"
#include "StaticMeshResources.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMeshMasksTest, "EngineWire.AssetWorkflow.MeshMasks", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyMeshMasksTest, "EngineWire.Daily.MeshMasks", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyFinishTest, "EngineWire.Daily.Finish", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpMeshMasksTest::RunTest(const FString& Parameters)
{
    using namespace UE::Geometry;
    (void)Parameters;
    const auto Box = [](const FVector3d& Min = FVector3d(-50.0, -50.0, 0.0), const FVector3d& Max = FVector3d(50.0, 50.0, 100.0))
    {
        FMinimalBoxMeshGenerator Maker;
        Maker.Box = FOrientedBox3d(FAxisAlignedBox3d(Min, Max));
        Maker.Generate();
        FDynamicMesh3 Mesh(&Maker);
        return Mesh;
    };
    McpMeshMasks::FSettings Settings;
    Settings.Blur = 0;
    const auto Area = [](const FDynamicMesh3& Mesh) { double Sum = 0.0; for (const int32 Id : Mesh.TriangleIndicesItr()) { Sum += Mesh.GetTriArea(Id); } return Sum; };
    const auto At = [](const FDynamicMesh3& Mesh, const McpMeshMasks::FBaked& Baked, const FVector3d& Place)
    {
        int32 Nearest = INDEX_NONE;
        for (const int32 Id : Mesh.VertexIndicesItr())
        {
            Nearest = Nearest == INDEX_NONE || (Mesh.GetVertex(Id) - Place).SquaredLength() < (Mesh.GetVertex(Nearest) - Place).SquaredLength() ? Id : Nearest;
        }
        return Baked.Colors[Nearest];
    };

    FDynamicMesh3 Crate = Box();
    TestTrue(TEXT("a box as it is has corners only: all of it reads as edge"), McpMeshMasks::Bake(Crate, Settings).Mean.Y < 0.05f);
    const double Before = Area(Crate);
    TestTrue(TEXT("its long edges are halved"), McpMeshMasks::SplitLong(Crate, 6.0, 200000) > 1000);
    double Longest = 0.0;
    for (const int32 Id : Crate.EdgeIndicesItr())
    {
        const FIndex2i Ends = Crate.GetEdgeV(Id);
        Longest = FMath::Max(Longest, (Crate.GetVertex(Ends.A) - Crate.GetVertex(Ends.B)).Length());
    }
    TestTrue(FString::Printf(TEXT("until none is longer than asked (%.2f), the surface where it was"), Longest), Longest <= 6.0 && FMath::IsNearlyEqual(Area(Crate), Before, 0.01));
    const McpMeshMasks::FBaked Out = McpMeshMasks::Bake(Crate, Settings);
    const FVector4f Middle = At(Crate, Out, FVector3d(50.0, 0.0, 50.0)), Rim = At(Crate, Out, FVector3d(50.0, 50.0, 50.0));
    TestTrue(FString::Printf(TEXT("now only its rims are edges (mean %.2f)"), Out.Mean.Y), Out.Mean.Y > 0.8f && Middle.Y > 0.99f && Rim.Y < 0.05f);
    TestTrue(TEXT("nothing shuts it in, nothing is a crack, and it stands from 0 to 1"), Middle.X > 0.99f && Out.Mean.Z > 0.99f && FMath::IsNearlyEqual(Middle.W, 0.5f, 0.05f) && At(Crate, Out, FVector3d(0.0, 0.0, 100.0)).W > 0.99f);

    FDynamicMesh3 Room = Box();
    Room.ReverseOrientation();
    McpMeshMasks::SplitLong(Room, 6.0, 200000);
    const McpMeshMasks::FBaked In = McpMeshMasks::Bake(Room, Settings);
    const FVector4f Corner = At(Room, In, FVector3d(50.0, 50.0, 50.0)), Wall = At(Room, In, FVector3d(50.0, 0.0, 50.0));
    TestTrue(FString::Printf(TEXT("seen from inside its corners are cracks, darker than the walls (%.2f, %.2f)"), Corner.X, Wall.X), Corner.Z < 0.05f && Wall.Z > 0.99f && Corner.X < Wall.X - 0.1f && In.Mean.Y > 0.99f);

    FDynamicMesh3 Small = Box();
    McpMeshMasks::SplitLong(Small, 0.5, 500);
    TestTrue(TEXT("splitting stops at the triangles allowed"), Small.TriangleCount() >= 500 && Small.TriangleCount() <= 502);

    // Corners are wanted only where a mask turns: the same rims and faces with a third of the triangles or fewer.
    FDynamicMesh3 Few = Box();
    Settings.Reach = 3.0;
    McpMeshMasks::SplitLong(Few, 24.0, 200000);
    const int32 Coarse = Few.TriangleCount();
    McpMeshMasks::SplitToMasks(Few, Settings, 6.0, 200000);
    const McpMeshMasks::FBaked Sparse = McpMeshMasks::Bake(Few, Settings);
    TestTrue(FString::Printf(TEXT("split to its masks a box takes %d triangles, evenly split %d"), Few.TriangleCount(), Crate.TriangleCount()),
             Few.TriangleCount() > Coarse && Few.TriangleCount() * 3 < Crate.TriangleCount() && FMath::IsNearlyEqual(Area(Few), Before, 0.01));
    float Off = 0.0f;
    for (const int32 Id : Few.VertexIndicesItr())
    {
        const FVector3d Place = Few.GetVertex(Id);
        const double Along = FMath::Min(50.0 - FMath::Abs(Place.Y), FMath::Min(Place.Z, 100.0 - Place.Z)); // from the nearest rim of the side at X 50
        Off = Place.X > 49.99 ? FMath::Max(Off, FMath::Abs(Sparse.Colors[Id].Y - FMath::Min(1.0f, float(Along / 6.0)))) : Off;
    }
    TestTrue(FString::Printf(TEXT("a side is worn by the distance from its rims, whatever its triangles (off by %.3f)"), Off), Off < 0.01f);
    TestTrue(TEXT("and is worn at the rim, not beside it"), At(Few, Sparse, FVector3d(50.0, 50.0, 50.0)).Y < 0.05f && At(Few, Sparse, FVector3d(50.0, 44.0, 50.0)).Y > 0.99f && At(Few, Sparse, FVector3d(50.0, 0.0, 50.0)).Y > 0.99f);
    Settings.Reach = 0.0;

    // Most rims are rounded: three or four small folds, none of them an edge by itself. The side of a drum has folds as well.
    FDynamicMesh3 Soft = Box();
    McpMeshMasks::SplitLong(Soft, 2.5, 200000);
    for (const int32 Id : Soft.VertexIndicesItr())
    {
        const FVector3d Place = Soft.GetVertex(Id), Inner(FMath::Clamp(Place.X, -45.0, 45.0), FMath::Clamp(Place.Y, -45.0, 45.0), FMath::Clamp(Place.Z, 5.0, 95.0));
        Soft.SetVertex(Id, Inner + (Place - Inner).GetSafeNormal() * 5.0);
    }
    const FVector3d OnRim(48.5, 48.5, 50.0);
    const float Fold = At(Soft, McpMeshMasks::Bake(Soft, Settings), OnRim).Y;
    Settings.Reach = 7.0;
    const McpMeshMasks::FBaked Bent = McpMeshMasks::Bake(Soft, Settings);
    TestTrue(FString::Printf(TEXT("a rounded rim is an edge by what turns within reach (%.2f), not by its folds (%.2f)"), At(Soft, Bent, OnRim).Y, Fold), At(Soft, Bent, OnRim).Y < 0.1f && Fold > 0.5f);
    TestTrue(TEXT("and the middle of a side none"), At(Soft, Bent, FVector3d(50.0, 0.0, 50.0)).Y > 0.99f);
    FDynamicMesh3 Key = Box();
    Settings.Reach = 80.0;
    TestTrue(TEXT("a part that is rim all over is spared"), At(Key, McpMeshMasks::Bake(Key, Settings), FVector3d(50.0, 50.0, 100.0)).Y > 0.99f);
    Settings.Reach = 3.0;
    FCylinderGenerator Turned;
    Turned.Radius[0] = Turned.Radius[1] = 30.0f;
    Turned.Height = 60.0f;
    Turned.AngleSamples = 24;
    Turned.bCapped = true;
    Turned.Generate();
    FDynamicMesh3 Drum(&Turned);
    FMergeCoincidentMeshEdges Seam(&Drum); // it is made open along one line
    Seam.Apply();
    McpMeshMasks::SplitLong(Drum, 5.0, 200000);
    const McpMeshMasks::FBaked Barrel = McpMeshMasks::Bake(Drum, Settings);
    TestTrue(TEXT("the side of a drum is no edge, its rim is"), At(Drum, Barrel, FVector3d(30.0, 0.0, 30.0)).Y > 0.99f && At(Drum, Barrel, FVector3d(30.0, 0.0, 60.0)).Y < 0.05f);
    // Measured by the facets near a place the bend of a wide rounding was one more or one less from row to row, which shows as corduroy,
    // and another after each split.
    Turned.Radius[0] = Turned.Radius[1] = 10.0f;
    Turned.Generate();
    float Least = 1.0f, Most = 0.0f;
    for (const double Finest : {6.0, 1.5})
    {
        FDynamicMesh3 Post(&Turned);
        FMergeCoincidentMeshEdges PostSeam(&Post);
        PostSeam.Apply();
        McpMeshMasks::SplitLong(Post, Finest, 200000);
        TArray<float> Rims, Creases;
        McpMeshMasks::MaskParts::BakeBends(Post, McpMeshMasks::MaskParts::SmoothFaces(Post), 6.0, 1.0, Rims, Creases);
        for (const int32 Id : Post.VertexIndicesItr())
        {
            const bool bMiddle = FMath::Abs(Post.GetVertex(Id).Z - 30.0) < 5.0;
            Least = bMiddle ? FMath::Min(Least, Rims[Id]) : Least;
            Most = bMiddle ? FMath::Max(Most, Rims[Id]) : Most;
        }
    }
    TestTrue(FString::Printf(TEXT("a rounding is worn alike, on its folds and between them, split or not (%.3f to %.3f)"), Least, Most), Most - Least < 0.12f && Least > 0.2f && Most < 0.6f);

    // A lamp on its panel: its rims end there, and the panel is no more worn for it.
    const FDynamicMesh3 Lamp = Box(FVector3d(-10.0, -10.0, -5.0), FVector3d(10.0, 10.0, 20.0)), Panel = Box(FVector3d(-50.0, -50.0, -10.0), FVector3d(50.0, 50.0, 0.0));
    FDynamicMesh3 Both;
    FMeshBoolean Joined(&Panel, FTransformSRT3d::Identity(), &Lamp, FTransformSRT3d::Identity(), &Both, FMeshBoolean::EBooleanOp::Union);
    Joined.bPutResultInInputSpace = true;
    Joined.Compute();
    McpMeshMasks::SplitLong(Both, 24.0, 200000);
    McpMeshMasks::SplitToMasks(Both, Settings, 6.0, 200000);
    const McpMeshMasks::FBaked Lit = McpMeshMasks::Bake(Both, Settings);
    float Bare = 1.0f;
    for (const int32 Id : Both.VertexIndicesItr())
    {
        const FVector3d Place = Both.GetVertex(Id);
        Bare = FMath::Abs(Place.Z) < 0.01 && Place.GetAbsMax() < 40.0 ? FMath::Min(Bare, Lit.Colors[Id].Y) : Bare;
    }
    TestTrue(FString::Printf(TEXT("a lamp's rims are worn and its panel is not (%.2f)"), Bare), Bare > 0.99f && At(Both, Lit, FVector3d(10.0, 10.0, 20.0)).Y < 0.05f && At(Both, Lit, FVector3d(10.0, 10.0, 0.0)).Z < 0.05f);
    return true;
}

bool FMcpDailyMeshMasksTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    Daily->Start(TEXT(R"ew((let mesh "/Game/DAILY/SM_DAILY")
(asset.duplicate :sourcePath "/Engine/BasicShapes/Cube" :destinationPath mesh)
(asset.process_asset :process "mesh_materials" :assetPath mesh :materials (list (obj :slot 0 :materialPath "/Engine/EngineMaterials/DefaultMaterial")))
(let row (nth (asset.process_asset :process "mesh_masks" :assetPath mesh).meshes 0))
(let again (try (asset.process_asset :process "mesh_masks" :assetPath mesh) "refused"))
(let over (nth (asset.process_asset :process "mesh_masks" :assetPaths (list mesh) :overwrite true).meshes 0))
(let gone (try (asset.process_asset :process "mesh_masks" :assetPath "/Game/DAILY/SM_None") "refused"))
(return (list row.trianglesBefore (and (> row.triangles 500) (< row.triangles 8000)) (< row.edge 0.3) again (< (- over.triangles row.triangles) (/ row.triangles 10)) gone)))ew"), {TEXT("asset.process_asset")});
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, Until = FPlatformTime::Seconds() + 90.0]() -> bool
    {
        if (!Daily->bOff && !Daily->IsDone() && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        TestEqual(TEXT("a cube is split and baked; its colours are left alone then unless told, and a second bake splits hardly any more"), Daily->Finish(), FString(Daily->bOff ? TEXT("") : TEXT("48 1 1 refused 1 refused")));
        const UStaticMesh* Mesh = Daily->bOff ? nullptr : Daily->Asset<UStaticMesh>(TEXT("SM_"));
        const FStaticMeshRenderData* Drawn = Mesh ? Mesh->GetRenderData() : nullptr;
        if (Daily->bOff || !TestTrue(TEXT("it draws"), Drawn && Drawn->LODResources.Num() > 0))
        {
            return true;
        }
        const FColorVertexBuffer& Colors = Drawn->LODResources[0].VertexBuffers.ColorVertexBuffer;
        int32 Edge = 255, Face = 0;
        for (uint32 Index = 0; Index < Colors.GetNumVertices(); ++Index)
        {
            Edge = FMath::Min<int32>(Edge, Colors.VertexColor(Index).G);
            Face = FMath::Max<int32>(Face, Colors.VertexColor(Index).G);
        }
        TestTrue(FString::Printf(TEXT("the stored colour is the mask itself: %d at a rim, %d on a face"), Edge, Face), Colors.GetNumVertices() > 0 && Edge <= 5 && Face >= 250);
        const TArray<FStaticMaterial>& Slots = Mesh->GetStaticMaterials();
        TestTrue(TEXT("one slot, with the material it had, on every triangle"), Slots.Num() == 1 && Slots[0].MaterialInterface && Slots[0].MaterialInterface->GetName() == TEXT("DefaultMaterial") && Drawn->LODResources[0].Sections.Num() == 1);
        TestTrue(TEXT("and it is as large as before"), Mesh->GetBoundingBox().GetSize().Equals(FVector(100.0), 0.1));
        return true;
    }));
    return true;
}

// The finish itself is the Rendering pack's (Domains/Finish): a green cube keeps its green under it, a second call changes its numbers alone, and a
// mesh with nothing plain on it, or with what waves, is left as it was. A material whose name differs in its prefix alone has an instance of its
// own, which follows its colour, and undo gives the mesh its material back.
bool FMcpDailyFinishTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    Daily->Start(TEXT(R"ew((let mesh "/Game/DAILY/SM_DAILY")
(asset.duplicate :sourcePath "/Engine/BasicShapes/Cube" :destinationPath mesh)
(material.create_material_instance :name "MI_DAILY" :savePath "/Game/DAILY" :parentMaterial "/Engine/BasicShapes/BasicShapeMaterial")
(material.set_material_parameter :parameterKind "vector" :assetPath "/Game/DAILY/MI_DAILY" :parameterName "Color" :value (list 0 1 0 1))
(asset.process_asset :process "mesh_materials" :assetPath mesh :materials (list (obj :slot 0 :materialPath "/Game/DAILY/MI_DAILY")))
(let first (nth (asset.process_asset :process "finish" :assetPath mesh :wear 0.7).meshes 0))
(let second (nth (asset.process_asset :process "finish" :assetPath mesh :wear 0.2).meshes 0))
(let was (nth first.slots 0))
(let is (nth second.slots 0))
(let grid "/Game/DAILY/SM_DAILY_Grid")
(asset.duplicate :sourcePath "/Engine/BasicShapes/Cone" :destinationPath grid)
(asset.process_asset :process "mesh_materials" :assetPath grid :materials (list (obj :slot 0 :materialPath "/Engine/EngineMaterials/WorldGridMaterial")))
(let plain (try (asset.process_asset :process "finish" :assetPath grid) "refused"))
(material.create_material :kind "material" :name "M_DAILY_Wind" :path "/Game/DAILY")
(material.add_material_node :nodeKind "batch" :materialPath "/Game/DAILY/M_DAILY_Wind" :operations (list (obj :edit "add_vector_parameter" :id "c" :parameterName "Color" :defaultValue (list 1 0 0 1))
  (obj :edit "connect_nodes" :from "$c" :to "Main.BaseColor") (obj :edit "connect_nodes" :from "$c" :to "Main.WorldPositionOffset")))
(asset.process_asset :process "mesh_materials" :assetPath grid :materials (list (obj :slot 0 :materialPath "/Game/DAILY/M_DAILY_Wind")))
(let waves (try (asset.process_asset :process "finish" :assetPath grid) "refused"))
(let two "/Game/DAILY/SM_DAILY_Two")
(asset.duplicate :sourcePath "/Engine/BasicShapes/Cube" :destinationPath two)
(material.create_material_instance :name "M_DAILY" :savePath "/Game/DAILY" :parentMaterial "/Engine/BasicShapes/BasicShapeMaterial")
(for tint (list (list 1 0 0 1) (list 0 0 1 1))
  (material.set_material_parameter :parameterKind "vector" :assetPath "/Game/DAILY/M_DAILY" :parameterName "Color" :value tint)
  (asset.process_asset :process "mesh_materials" :assetPath two :materials (list (obj :slot 0 :materialPath "/Game/DAILY/M_DAILY")))
  (asset.process_asset :process "finish" :assetPath two))
(return (list (and (> first.triangles 500) (< first.triangles 8000)) (== was.material is.material) (try second.triangles "kept") plain waves)))ew"));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, Until = FPlatformTime::Seconds() + 90.0]() -> bool
    {
        if (!Daily->bOff && !Daily->IsDone() && FPlatformTime::Seconds() < Until)
        {
            return false;
        }
        TestEqual(TEXT("baked once, one instance for both calls, nothing plain on the grid"), Daily->Finish(), FString(Daily->bOff ? TEXT("") : TEXT("1 1 kept refused refused")));
        const UStaticMesh* Mesh = Daily->bOff ? nullptr : Daily->Asset<UStaticMesh>(TEXT("SM_"));
        const UMaterialInstanceConstant* Finish = Mesh ? Cast<UMaterialInstanceConstant>(Mesh->GetMaterial(0)) : nullptr;
        if (Daily->bOff || !TestTrue(TEXT("the slot holds an instance of the shared material"), Finish && Finish->Parent && Finish->Parent->GetName() == TEXT("M_Finish")))
        {
            return true;
        }
        FLinearColor Color, Worn;
        float Wear = 0.0f, Scale = 0.0f;
        Finish->GetVectorParameterValue(FMaterialParameterInfo(TEXT("Color")), Color);
        Finish->GetVectorParameterValue(FMaterialParameterInfo(TEXT("WearColor")), Worn);
        Finish->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Wear")), Wear);
        Finish->GetScalarParameterValue(FMaterialParameterInfo(TEXT("GrainScale")), Scale);
        TestTrue(FString::Printf(TEXT("green as before, brighter where it is worn, with the second call's wear (%s, %s, %g, %g)"), *Color.ToString(), *Worn.ToString(), Wear, Scale),
                 Color.Equals(FLinearColor::Green) && Worn.R > 0.3f && Worn.G > 0.8f && FMath::IsNearlyEqual(Wear, 0.2f) && FMath::IsNearlyEqual(Scale, 0.2f));
        const FString Two = FString::Printf(TEXT("SM_%s_Two"), *Daily->Name);
        const UStaticMesh* Other = LoadObject<UStaticMesh>(nullptr, *FString::Printf(TEXT("/Game/%s/%s.%s"), *Daily->Name, *Two, *Two));
        const UMaterialInstanceConstant* Its = Other ? Cast<UMaterialInstanceConstant>(Other->GetMaterial(0)) : nullptr;
        const auto Tint = [Its] { FLinearColor Read = FLinearColor::Black; Its->GetVectorParameterValue(FMaterialParameterInfo(TEXT("Color")), Read); return Read; };
        if (TestTrue(TEXT("M_X and MI_X have an instance each"), Its && Its != Finish && Its->Parent == Finish->Parent))
        {
            TestTrue(TEXT("which has the colour its material was given since: ") + Tint().ToString(), Tint().Equals(FLinearColor::Blue));
            GEditor->UndoTransaction();
            TestTrue(TEXT("undone in one step, the mesh has its own material again and the instance the colour before"), Other->GetMaterial(0) && Other->GetMaterial(0)->GetName() == TEXT("M_") + Daily->Name && Tint().Equals(FLinearColor::Red));
            Daily->Run(TEXT(R"((asset.process_asset :process "finish" :assetPath "/Game/DAILY/SM_DAILY_Two"))"));
            TestTrue(TEXT("and called again it follows the colour again"), Tint().Equals(FLinearColor::Blue));
        }
        return true;
    }));
    return true;
}
#endif
