// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Import/McpImportNamesPipeline.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_IMPORT_INTO_FOLDER
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/AssetWorkflow/Operations/McpAssetImportCollect.h"
#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"
#include "Curves/CurveFloat.h"
#include "Engine/StaticMesh.h"
#include "InterchangeAssetImportData.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/PackageName.h"
#include "Misc/Paths.h"
#include "PhysicsEngine/BodySetup.h"
#include "StaticMeshResources.h"
#include "UObject/Package.h"
#include "UObject/StrongObjectPtr.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpImportNormalsTest, "EngineWire.AssetWorkflow.ImportOverNormals", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpImportReusedTest, "EngineWire.AssetWorkflow.ImportReusedMaterials", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpImportOwnMaterialsTest, "EngineWire.AssetWorkflow.ImportOwnMaterials", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpImportOverDeletedTest, "EngineWire.AssetWorkflow.ImportOverDeleted", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpImportStoppedTest, "EngineWire.AssetWorkflow.ImportStopped", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpImportFinishedTest, "EngineWire.AssetWorkflow.ImportFinished", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The materials a file shares with those already in the folder are listed, not warned of: a set of imports gave 120 warnings a day.
bool FMcpImportReusedTest::RunTest(const FString& Parameters)
{
    TArray<FMcpImportClash> Clashes;
    for (const TCHAR* Name : {TEXT("Brass"), TEXT("Cream"), TEXT("Rope")})
    {
        Clashes.Add({TEXT("Material"), Name, FString(TEXT("/Game/Props/")) + Name, FString()});
        Clashes.Last().bReused = true;
    }
    const TSharedPtr<FJsonObject> Reply = MakeShared<FJsonObject>();
    McpAppendClashWarnings(Clashes, TSet<FString>(), FString(), FString(), Reply);
    TestFalse(TEXT("no warning"), Reply->HasField(TEXT("warnings")));
    return TestEqual(TEXT("the three names"), FString::Join(McpHandlerUtils::GetStringArrayField(Reply, TEXT("reusedMaterials")), TEXT(" ")), FString(TEXT("Brass Cream Rope")));
}

namespace
{
// A flat plate of one metre as a glTF file, its normals leaning 45 degrees from up. bPainted: twice, once in the material Rust,
// which reads a texture, and once in the material Foo bar, plain orange and two-sided.
FString McpLeaningPlate(bool bPainted = false)
{
    const float L = FMath::Sqrt(0.5f);
    const float Numbers[] = {0, 0, 0, 0, 0, 1, 1, 0, 1, 1, 0, 0, L, L, 0, L, L, 0, L, L, 0, L, L, 0}; // four places, four normals
    const uint16 Corners[] = {0, 1, 2, 0, 2, 3};
    TArray<uint8> Bytes(reinterpret_cast<const uint8*>(Numbers), sizeof(Numbers));
    Bytes.Append(reinterpret_cast<const uint8*>(Corners), sizeof(Corners));
    const TCHAR* const Paint = TEXT(R"("meshes":[{"name":"Plate","primitives":[{"attributes":{"POSITION":0,"NORMAL":1},"indices":2,"material":0},{"attributes":{"POSITION":0,"NORMAL":1},"indices":2,"material":1}]}],
"materials":[{"name":"Rust","pbrMetallicRoughness":{"baseColorTexture":{"index":0}}},{"name":"Foo bar","doubleSided":true,"pbrMetallicRoughness":{"baseColorFactor":[1,0.2,0,1],"metallicFactor":0,"roughnessFactor":0.7}}],"textures":[{"source":0}],
"images":[{"name":"RustMap","uri":"data:image/png;base64,iVBORw0KGgoAAAANSUhEUgAAAAEAAAABCAYAAAAfFcSJAAAADUlEQVR42mNk+M9QDwADhgGAWjR9awAAAABJRU5ErkJggg=="}],)");
    const TCHAR* const Bare = TEXT(R"("meshes":[{"name":"Plate","primitives":[{"attributes":{"POSITION":0,"NORMAL":1},"indices":2}]}],)");
    return FString(TEXT(R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0,"name":"Plate"}],)")) + (bPainted ? Paint : Bare) + TEXT(R"(
"accessors":[{"bufferView":0,"componentType":5126,"count":4,"type":"VEC3","min":[0,0,0],"max":[1,0,1]},
{"bufferView":1,"componentType":5126,"count":4,"type":"VEC3"},{"bufferView":2,"componentType":5123,"count":6,"type":"SCALAR"}],
"bufferViews":[{"buffer":0,"byteOffset":0,"byteLength":48},{"buffer":0,"byteOffset":48,"byteLength":48},{"buffer":0,"byteOffset":96,"byteLength":12}],
"buffers":[{"byteLength":108,"uri":"data:application/octet-stream;base64,)") + FBase64::Encode(Bytes) + TEXT("\"}]}");
}
} // namespace

// A file imported over a mesh that computes its normals, as convert_to_static_mesh once left every mesh: the file's normals
// are the ones drawn, where the engine keeps that mesh's build settings and computes them away. Its Nanite, off there, is on
// and keeps the area of leaves, as the call asks. And its import notes hold nothing, over which the engine's importer closed the editor.
bool FMcpImportNormalsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    const FString File = FPaths::ProjectSavedDir() / TEXT("SM_") + Daily->Name + TEXT(".gltf");
    TestTrue(TEXT("the file is written"), FFileHelper::SaveStringToFile(McpLeaningPlate(), *File));
    Daily->Run(TEXT(R"((asset.duplicate :sourcePath "/Engine/BasicShapes/Cube" :destinationPath "/Game/DAILY/SM_DAILY"))"));
    UStaticMesh* There = Daily->Asset<UStaticMesh>(TEXT("SM_"));
    if (Daily->bOff || !TestNotNull(TEXT("a mesh there"), There))
    {
        IFileManager::Get().Delete(*File, false, true, true);
        return Daily->bOff;
    }
    There->GetSourceModel(0).BuildSettings.bRecomputeNormals = true;
    MCP_STATIC_MESH_NANITE_SETTINGS(There).bEnabled = false;
    There->SetAssetImportData(NewObject<UInterchangeAssetImportData>(There));
    There->MarkPackageDirty(); // as an edit does: before an import, a mesh with nothing unsaved is put away once the editor has grown
    const TSharedRef<int32> Builds = MakeShared<int32>(0);
    There->OnPostMeshBuild().AddLambda([Builds](UStaticMesh*) { ++*Builds; });
    Daily->Start(TEXT(R"((let made (asset.import :sourcePath "Saved/SM_DAILY.gltf" :destinationPath "/Game/DAILY/SM_DAILY.SM_DAILY" :overwrite true :preserveArea true))
(let seen (inspect.inspect_object :objectKind "mesh" :objectPath made.assetPath))
(return (list made.assetPath made.mesh.triangles seen.naniteTriangleCount (len made.mesh.materials) made.mesh.collisionShapes (if (> made.mesh.size.x 0) "sized" "flat"))))"), {TEXT("asset.import")});
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, File, Builds, From = FPlatformTime::Seconds()]() -> bool
    {
        if (!Daily->IsDone() && FPlatformTime::Seconds() < From + 90.0)
        {
            return false;
        }
        TestTrue(TEXT("the import answers"), Daily->IsDone());
        const FString Said = Daily->Finish();
        TestTrue(TEXT("the asset is where it was"), Said.Contains(TEXT("/SM_") + Daily->Name));
        TestTrue(TEXT("and the answer says what mesh it is now: ") + Said, Said.EndsWith(TEXT(" 2 2 1 1 sized")));
        UStaticMesh* const Mesh = Daily->Asset<UStaticMesh>(TEXT("SM_"));
        const FStaticMeshRenderData* Drawn = Mesh ? Mesh->GetRenderData() : nullptr;
        TestTrue(FString::Printf(TEXT("it was built once, not twice (%d), and is no template, which the engine would never build again"), *Builds), *Builds == 1 && Mesh && !Mesh->IsTemplate());
        TestTrue(TEXT("the file has no collision, so the cube's box stays alone"), Mesh && Mesh->GetBodySetup() && Mesh->GetBodySetup()->AggGeom.BoxElems.Num() == 1);
        if (TestTrue(TEXT("a mesh with something to draw"), Drawn && Drawn->LODResources.Num() > 0 && Drawn->LODResources[0].GetNumTriangles() == 2))
        {
            const FStaticMeshVertexBuffer& Corners = Drawn->LODResources[0].VertexBuffers.StaticMeshVertexBuffer;
            for (uint32 Corner = 0; Corner < Corners.GetNumVertices(); ++Corner)
            {
                TestEqual(TEXT("each normal leans as in the file"), static_cast<double>(Corners.VertexTangentZ(Corner).Z), 0.707, 0.03);
            }
            TestFalse(TEXT("the mesh computes none from now on"), Mesh->GetSourceModel(0).BuildSettings.bRecomputeNormals);
            TestTrue(TEXT("it has the Nanite the call asked for"), MCP_STATIC_MESH_NANITE_ENABLED(Mesh));
            FString Settings;
            FMeshNaniteSettings::StaticStruct()->ExportText(Settings, &MCP_STATIC_MESH_NANITE_SETTINGS(Mesh), nullptr, nullptr, PPF_None, nullptr);
            TestTrue(TEXT("which keeps the area of its leaves: ") + Settings, !Settings.Contains(TEXT("Preserv")) || (Settings.Contains(TEXT("PreserveArea")) && !Settings.Contains(TEXT("bPreserveArea=False"))));
            {
                const McpMeshCollision::FBeforeImport Shapes(Mesh);
                Mesh->GetBodySetup()->AggGeom.SphereElems.AddDefaulted(); // as the importer adds a shape out of the file
            }
            TestEqual(TEXT("a shape out of the file is counted as given"), McpMeshCollision::GivenShapes(*Mesh), 1);
            TestTrue(TEXT("a shape out of the file takes the place of the old"), Mesh->GetBodySetup()->AggGeom.SphereElems.Num() == 1 && Mesh->GetBodySetup()->AggGeom.BoxElems.Num() == 0);
            Mesh->GetBodySetup()->AggGeom.EmptyElements();
            {
                const McpMeshCollision::FBeforeImport Shapes(Mesh);
                Mesh->GetBodySetup()->AggGeom.BoxElems.AddDefaulted_GetRef().bIsGenerated = true; // as the importer fits one itself
                TestEqual(TEXT("and that one is not"), McpMeshCollision::GivenShapes(*Mesh), 0);
            }
            TestEqual(TEXT("a mesh freed of its collision gets none back"), Mesh->GetBodySetup()->AggGeom.GetElementCount(), 0);
            // For a call that sets the collision of what came in: an import that made nothing of the mesh left it with none.
            for (const bool bMade : {true, false})
            {
                Mesh->GetBodySetup()->AggGeom.EmptyElements();
                Mesh->GetBodySetup()->AggGeom.BoxElems.AddDefaulted();
                {
                    McpMeshCollision::FBeforeImport Shapes(Mesh);
                    Shapes.LeaveTo({bMade ? Mesh->GetPathName() : FString(TEXT("/Game/Other.Other"))});
                }
                TestEqual(bMade ? TEXT("made anew it keeps none of its own") : TEXT("not made anew it keeps its own"), Mesh->GetBodySetup()->AggGeom.BoxElems.Num(), bMade ? 0 : 1);
            }
        }
        IFileManager::Get().Delete(*File, false, true, true);
        return true;
    }));
    return true;
}

// A script stopped after an import over a mesh: undo takes back the collision it gave the mesh, not the import, and both were
// saved. Its reply said all was undone, while the file and the editor held two different meshes. The registry is told of the mesh
// as of a new one, so the reply offered to delete what had been there before.
bool FMcpImportStoppedTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    const FString File = FPaths::ProjectSavedDir() / TEXT("SM_") + Daily->Name + TEXT(".gltf");
    TestTrue(TEXT("the file is written"), FFileHelper::SaveStringToFile(McpLeaningPlate(), *File));
    Daily->Run(TEXT(R"((asset.duplicate :sourcePath "/Engine/BasicShapes/Cube" :destinationPath "/Game/DAILY/SM_DAILY"))"));
    Daily->bStops = true;
    Daily->Start(TEXT(R"((asset.process_asset :process "mesh_collision" :assetPath "/Game/DAILY/SM_DAILY" :collisionType "none")
(asset.import :sourcePath "Saved/SM_DAILY.gltf" :destinationPath "/Game/DAILY/SM_DAILY.SM_DAILY" :overwrite true)
(asset.process_asset :process "mesh_collision" :assetPath "/Game/DAILY/SM_DAILY" :collisionType "box")
(control_actor.get_transform :actorName "DAILY_A"))"), {TEXT("asset.import")});
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, File, From = FPlatformTime::Seconds()]() -> bool
    {
        if (!Daily->bOff && !Daily->IsDone() && FPlatformTime::Seconds() < From + 90.0)
        {
            return false;
        }
        const FString Said = Daily->bOff ? FString() : Daily->Finish();
        TestTrue(TEXT("it stops where the actor is not: ") + Said, Daily->bOff || Daily->ErrorCode == TEXT("ACTOR_NOT_FOUND"));
        TestTrue(TEXT("says what undo does not reach, and not that it made it: ") + Said, Daily->bOff || Said.Contains(TEXT("the assets in notUndone stay")));
        TestTrue(TEXT("and that the file holds more than the editor"), Daily->bOff || Said.Contains(TEXT("The files of filesNotUndone still hold")));
        IFileManager::Get().Delete(*File, false, true, true);
        return true;
    }));
    return true;
}

// What a delete leaves while the undo history holds it: an object of that name in its package, no asset any more. An import wrote
// the file's material into it, and no mesh that wears such a one can be saved; a new asset of another class over it ended the editor.
bool FMcpImportOverDeletedTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    const FString File = FPaths::ProjectSavedDir() / TEXT("SM_") + Daily->Name + TEXT(".gltf");
    TestTrue(TEXT("the file is written"), FFileHelper::SaveStringToFile(McpLeaningPlate(true), *File));
    TArray<TStrongObjectPtr<UObject>> Deleted;
    const auto Leave = [&](const FString& Name, UClass* Class) { Deleted.Emplace(NewObject<UObject>(CreatePackage(*(TEXT("/Game/") + Daily->Name + TEXT("/") + Name)), Class, FName(*Name))); };
    Leave(TEXT("Rust"), UMaterialInstanceConstant::StaticClass());
    Leave(TEXT("Foo_bar"), UCurveFloat::StaticClass());
    Leave(TEXT("M_") + Daily->Name, UCurveFloat::StaticClass());
    Daily->Start(TEXT(R"((material.create_material :kind "material" :name "M_DAILY" :path "/Game/DAILY")
(asset.import :sourcePath "Saved/SM_DAILY.gltf" :destinationPath "/Game/DAILY/SM_DAILY.SM_DAILY")
(return (list "through")))"), {TEXT("asset.import")});
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, File, Deleted, From = FPlatformTime::Seconds()]() -> bool
    {
        if (!Daily->bOff && !Daily->IsDone() && FPlatformTime::Seconds() < From + 90.0)
        {
            return false;
        }
        TestEqual(TEXT("a material and a model come in under the names of deleted ones"), Daily->Finish(), FString(Daily->bOff ? TEXT("") : TEXT("through")));
        const UStaticMesh* Mesh = Daily->bOff ? nullptr : Daily->Asset<UStaticMesh>(TEXT("SM_"));
        TestTrue(TEXT("the model has its two slots"), Daily->bOff || (Mesh && Mesh->GetStaticMaterials().Num() == 2));
        for (const FStaticMaterial& Slot : Mesh ? Mesh->GetStaticMaterials() : TArray<FStaticMaterial>())
        {
            TestTrue(TEXT("each wears a material of its own, an asset"), Slot.MaterialInterface && Slot.MaterialInterface->IsAsset());
        }
        for (const TStrongObjectPtr<UObject>& Each : Deleted)
        {
            TestTrue(TEXT("and the deleted one made room"), Daily->bOff || Each->GetOutermost() == GetTransientPackage());
        }
        IFileManager::Get().Delete(*File, false, true, true);
        return true;
    }));
    return true;
}

// With materialPrefix a file's Rust is the project's MI_Rust: on a mesh made new and on one written over, which the importer
// leaves its old materials. A slot somebody gave another material keeps that through the next import. The file's own Rust is
// not made then, nor its texture; Foo bar, which the project has not, is. And
// folder.name is that name in the folder: taken by its package it made an asset beside the folder, called as the folder is.
bool FMcpImportOwnMaterialsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    const FString File = FPaths::ProjectSavedDir() / TEXT("SM_") + Daily->Name + TEXT(".gltf");
    TestTrue(TEXT("the file is written"), FFileHelper::SaveStringToFile(McpLeaningPlate(true), *File));
    Daily->Start(TEXT(R"ew((for name (list "MI_Rust" "Chosen") (material.create_material :kind "material" :name name :path "/Game/DAILY/Mats"))
(asset.import :sourcePath "Saved/SM_DAILY.gltf" :destinationPath "/Game/DAILY/Kept/SM_DAILY.SM_DAILY" :materialPrefix "/Game/DAILY/Mats/MI_")
(asset.process_asset :process "mesh_materials" :assetPath "/Game/DAILY/Kept/SM_DAILY" :materials (list (obj :slot "Rust" :materialPath "/Game/DAILY/Mats/Chosen")))
(asset.import :sourcePath "Saved/SM_DAILY.gltf" :destinationPath "/Game/DAILY/Kept/SM_DAILY.SM_DAILY" :overwrite true :materialPrefix "/Game/DAILY/Mats/MI_")
(asset.import :sourcePath "Saved/SM_DAILY.gltf" :destinationPath "/Game/DAILY/Old/SM_DAILY.SM_DAILY")
(asset.import :sourcePath "Saved/SM_DAILY.gltf" :destinationPath "/Game/DAILY/Old/SM_DAILY.SM_DAILY" :overwrite true :materialPrefix "/Game/DAILY/Mats/MI_")
(let boxed (asset.import :sourcePath "Saved/SM_DAILY.gltf" :destinationPath "/Game/DAILY/New/SM_DAILY.SM_DAILY" :materialPrefix "/Game/DAILY/Mats/MI_" :collisionType "box"))
(let bare (asset.import :sourcePath "Saved/SM_DAILY.gltf" :destinationPath "/Game/DAILY/New.SM_In" :materialPrefix "/Game/DAILY/Mats/MI_" :collisionType "none"))
(let none (try (asset.import :sourcePath "Saved/SM_DAILY.gltf" :destinationPath "/Game/DAILY/NoFolder.SM_In") "refused"))
(return (list "through" none boxed.mesh.collisionShapes bare.mesh.collisionShapes)))ew"), {TEXT("asset.import")});
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, File, From = FPlatformTime::Seconds()]() -> bool
    {
        if (!Daily->IsDone() && FPlatformTime::Seconds() < From + 120.0)
        {
            return false;
        }
        TestEqual(TEXT("six imports, one with a box and one with no collision, and one refused that names an asset in another"), Daily->IsDone() ? Daily->Finish() : FString(), FString(Daily->bOff ? TEXT("") : TEXT("through refused 1 0")));
        const FString Root = TEXT("/Game/") + Daily->Name;
        TestTrue(TEXT("folder.name goes into the folder, not beside it"), Daily->bOff || (FPackageName::DoesPackageExist(Root + TEXT("/New/SM_In")) && !FPackageName::DoesPackageExist(Root + TEXT("/New")) && !FPackageName::DoesPackageExist(Root + TEXT("/NoFolder"))));
        for (const TCHAR* Folder : {TEXT("/Old"), TEXT("/New"), TEXT("/Kept")})
        {
            const UStaticMesh* Mesh = Daily->bOff ? nullptr : LoadObject<UStaticMesh>(nullptr, *(Root + Folder + TEXT("/SM_") + Daily->Name));
            FString Worn;
            for (const FStaticMaterial& Slot : Mesh ? Mesh->GetStaticMaterials() : TArray<FStaticMaterial>())
            {
                Worn += (Slot.MaterialInterface ? Slot.MaterialInterface->GetPathName().RightChop(Root.Len()) : TEXT("none")) + TEXT(" ");
            }
            const TCHAR* const Rust = FCString::Strcmp(Folder, TEXT("/Kept")) == 0 ? TEXT("Chosen.Chosen") : TEXT("MI_Rust.MI_Rust");
            TestEqual(FString(TEXT("what the mesh wears in ")) + Folder, Worn, FString::Printf(TEXT("/Mats/%s %s/Foo_bar.Foo_bar "), Rust, Folder));
        }
        TestTrue(TEXT("without the option the file's own are made"), FPackageName::DoesPackageExist(Root + TEXT("/Old/Rust")) && FPackageName::DoesPackageExist(Root + TEXT("/Old/RustMap")));
        TestFalse(TEXT("with it no Rust, nor its texture"), FPackageName::DoesPackageExist(Root + TEXT("/New/Rust")) || FPackageName::DoesPackageExist(Root + TEXT("/New/RustMap")));
        IFileManager::Get().Delete(*File, false, true, true);
        return true;
    }));
    return true;
}

// The finish on an imported model: a plain material is read by the names the importer gives its parameters, a textured one stays.
bool FMcpImportFinishedTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    const FString File = FPaths::ProjectSavedDir() / TEXT("SM_") + Daily->Name + TEXT(".gltf");
    TestTrue(TEXT("the file is written"), FFileHelper::SaveStringToFile(McpLeaningPlate(true), *File));
    Daily->Start(TEXT(R"ew((asset.import :sourcePath "Saved/SM_DAILY.gltf" :destinationPath "/Game/DAILY/SM_DAILY.SM_DAILY")
(let row (nth (asset.process_asset :process "finish" :assetPath "/Game/DAILY/SM_DAILY").meshes 0))
(return (map s row.slots (try s.left (+ "given " (len (split s.material "MI_Foo_bar_Finish")))))))ew"));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, File, From = FPlatformTime::Seconds()]() -> bool
    {
        if (!Daily->IsDone() && FPlatformTime::Seconds() < From + 120.0)
        {
            return false;
        }
        TestEqual(TEXT("the textured slot says why it stays"), Daily->IsDone() ? Daily->Finish() : FString(), FString(Daily->bOff ? TEXT("") : TEXT("its look comes from textures (RustMap) given 2")));
        const UMaterialInterface* Finish = Daily->bOff ? nullptr : LoadObject<UMaterialInterface>(nullptr, *(TEXT("/Game/") + Daily->Name + TEXT("/MI_Foo_bar_Finish")));
        FLinearColor Color;
        float Rough = 0.0f;
        TestTrue(TEXT("the plain one keeps its colour, its roughness and both sides"), Daily->bOff || (Finish && Finish->GetVectorParameterValue(FMaterialParameterInfo(TEXT("Color")), Color) &&
            Color.Equals(FLinearColor(1.0f, 0.2f, 0.0f), 0.01f) && Finish->GetScalarParameterValue(FMaterialParameterInfo(TEXT("Rough")), Rough) && FMath::IsNearlyEqual(Rough, 0.7f, 0.01f) && Finish->IsTwoSided()));
        IFileManager::Get().Delete(*File, false, true, true);
        return true;
    }));
    return true;
}
#endif
