// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Import/McpImportNamesPipeline.h"

#if WITH_DEV_AUTOMATION_TESTS && MCP_IMPORT_INTO_FOLDER
#include "Domains/AssetWorkflow/Operations/McpAssetImportCollect.h"
#include "Domains/AssetWorkflow/Optimization/McpAssetNanite.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"
#include "Materials/Material.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Testing/McpIsolatedTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpImportMovementsTest, "EngineWire.AssetWorkflow.ImportMovements", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpImportFigurePaintTest, "EngineWire.AssetWorkflow.ImportFigurePaint", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
// A strip two metres high as a glTF file, skinned to two bones: Hip, and Arm a metre above it. Two movements of a second move the Arm
// and put it back: Lift raises it by a metre, Turn turns it by a quarter. bBoth false: Turn is not in the file.
FString McpMovingStrip(bool bBoth)
{
    const float Places[] = {0, 0, 0, 1, 0, 0, 1, 2, 0, 0, 2, 0}, Normals[] = {0, 0, 1, 0, 0, 1, 0, 0, 1, 0, 0, 1};
    const uint8 Joints[] = {0, 0, 0, 0, 0, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    const float Weights[] = {1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0, 1, 0, 0, 0};
    const uint16 Corners[] = {0, 1, 2, 0, 2, 3};
    const float Unbound[] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, -1, 0, 1};
    const float Times[] = {0, 0.5f, 1}, Lift[] = {0, 1, 0, 0, 2, 0, 0, 1, 0}, Turn[] = {0, 0, 0, 1, 0, 0, 0.70710678f, 0.70710678f, 0, 0, 0, 1};
    TArray<uint8> Bytes;
    TArray<FString> Views, Accessors;
    const auto Put = [&](const void* Data, int32 Size, int32 Component, int32 Count, const TCHAR* Type, const TCHAR* Range = TEXT(""))
    {
        Accessors.Add(FString::Printf(TEXT(R"({"bufferView":%d,"componentType":%d,"count":%d,"type":"%s"%s})"), Views.Num(), Component, Count, Type, Range));
        Views.Add(FString::Printf(TEXT(R"({"buffer":0,"byteOffset":%d,"byteLength":%d})"), Bytes.Num(), Size));
        Bytes.Append(static_cast<const uint8*>(Data), Size); // each a whole number of four bytes, as the format asks
    };
    Put(Places, sizeof(Places), 5126, 4, TEXT("VEC3"), TEXT(R"(,"min":[0,0,0],"max":[1,2,0])"));
    Put(Normals, sizeof(Normals), 5126, 4, TEXT("VEC3"));
    Put(Joints, sizeof(Joints), 5121, 4, TEXT("VEC4"));
    Put(Weights, sizeof(Weights), 5126, 4, TEXT("VEC4"));
    Put(Corners, sizeof(Corners), 5123, 6, TEXT("SCALAR"));
    Put(Unbound, sizeof(Unbound), 5126, 2, TEXT("MAT4"));
    Put(Times, sizeof(Times), 5126, 3, TEXT("SCALAR"), TEXT(R"(,"min":[0],"max":[1])"));
    Put(Lift, sizeof(Lift), 5126, 3, TEXT("VEC3"));
    Put(Turn, sizeof(Turn), 5126, 3, TEXT("VEC4"));
    return FString(TEXT(R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0,1]}],
"nodes":[{"name":"Strip","mesh":0,"skin":0},{"name":"Hip","children":[2]},{"name":"Arm","translation":[0,1,0]}],
"meshes":[{"name":"Strip","primitives":[{"attributes":{"POSITION":0,"NORMAL":1,"JOINTS_0":2,"WEIGHTS_0":3},"indices":4}]}],
"skins":[{"joints":[1,2],"inverseBindMatrices":5,"skeleton":1}],
"animations":[{"name":"Lift","samplers":[{"input":6,"output":7}],"channels":[{"sampler":0,"target":{"node":2,"path":"translation"}}]})")) + (bBoth ? TEXT(R"(,
{"name":"Turn","samplers":[{"input":6,"output":8}],"channels":[{"sampler":0,"target":{"node":2,"path":"rotation"}}]})") : TEXT("")) + TEXT(R"(],
"accessors":[)") + FString::Join(Accessors, TEXT(",")) + TEXT("],\"bufferViews\":[") + FString::Join(Views, TEXT(",")) +
        FString::Printf(TEXT("],\"buffers\":[{\"byteLength\":%d,\"uri\":\"data:application/octet-stream;base64,"), Bytes.Num()) + FBase64::Encode(Bytes) + TEXT("\"}]}");
}
} // namespace

// The movements of a glTF go onto the skeleton a figure has already, all of the file at once and each under its own name, and nothing
// else of the file comes with them. The skeleton had sent such a file to the FBX importer, which cannot read it.
bool FMcpImportMovementsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    const FString File = FPaths::ProjectSavedDir() / TEXT("SK_") + Daily->Name + TEXT(".gltf"), Single = FPaths::ProjectSavedDir() / TEXT("One_") + Daily->Name + TEXT(".gltf");
    TestTrue(TEXT("the files are written"), FFileHelper::SaveStringToFile(McpMovingStrip(true), *File) && FFileHelper::SaveStringToFile(McpMovingStrip(false), *Single));
    Daily->Start(TEXT(R"((let body (asset.import :sourcePath "Saved/SK_DAILY.gltf" :destinationPath "/Game/DAILY/SK_DAILY.SK_DAILY" :importAnimations false :createPhysicsAsset false :nanite true))
(let moves (asset.import :sourcePath "Saved/SK_DAILY.gltf" :destinationPath "/Game/DAILY/Moves" :skeletonPath body.skeleton))
(let one (asset.import :sourcePath "Saved/One_DAILY.gltf" :destinationPath "/Game/DAILY/A_Up.A_Up" :skeletonPath body.skeleton))
(let again (asset.import :sourcePath "Saved/One_DAILY.gltf" :destinationPath "/Game/DAILY/A_Up.A_Up" :skeletonPath body.skeleton :overwrite true))
(return (list (try body.takes 0) moves.takes body.mesh.triangles (len body.mesh.materials) one.assetPath again.assetPath body.physicsAsset moves.assetPath)))"), {TEXT("asset.import")});
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, File, Single, From = FPlatformTime::Seconds()]() -> bool
    {
        if (!Daily->IsDone() && FPlatformTime::Seconds() < From + 90.0)
        {
            return false;
        }
        TestTrue(TEXT("both imports answer"), Daily->IsDone());
        const FString Said = Daily->Finish();
        IFileManager::Get().Delete(*File, false, true, true);
        IFileManager::Get().Delete(*Single, false, true, true);
        if (Daily->bOff)
        {
            return true;
        }
        const FString Folder = TEXT("/Game/") + Daily->Name;
        TestTrue(TEXT("the figure comes without its movements and with no physics asset, then the two of them alone; it has two triangles and a slot: ") + Said, Said.StartsWith(TEXT("0 2 2 1 ")) && !Said.Contains(TEXT("_Physics")));
        const FString Up = Folder + TEXT("/A_Up");
        TestTrue(TEXT("a single movement takes the name the call gives, and is written over there"), Said.Contains(FString::Printf(TEXT(" %s %s "), *Up, *Up)));
        TestEqual(TEXT("nothing else of the file lies beside them"), McpAssetPathsIn(Folder / TEXT("Moves")).Num(), 2);
        const USkeletalMesh* const Figure = Daily->Asset<USkeletalMesh>(TEXT("SK_"));
        TestTrue(TEXT("the figure is built for Nanite, as the call asked, where the project's shader formats have it"), McpAssetNanite::HasData(Figure) || !McpAssetNanite::IsTargeted());
        const auto ArmAt = [&](const TCHAR* Name, double Time)
        {
            const UAnimSequence* const Move = LoadObject<UAnimSequence>(nullptr, *FString::Printf(TEXT("%s/Moves/%s.%s"), *Folder, Name, Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
            if (!TestTrue(FString::Printf(TEXT("%s is there, on the figure's skeleton"), Name), Move && Figure && Move->GetSkeleton() == Figure->GetSkeleton()))
            {
                return FTransform::Identity;
            }
            FAnimPose Pose;
            UAnimPoseExtensions::GetAnimPoseAtTime(Move, Time, FAnimPoseEvaluationOptions(), Pose);
            return UAnimPoseExtensions::GetBonePose(Pose, TEXT("Arm"), EAnimPoseSpaces::Local);
        };
        TestEqual(TEXT("the arm stands a metre up"), ArmAt(TEXT("Lift"), 0.0).GetLocation().Size(), 100.0, 1.0);
        TestEqual(TEXT("and is lifted to two"), ArmAt(TEXT("Lift"), 0.5).GetLocation().Size(), 200.0, 2.0);
        TestEqual(TEXT("or turned by a quarter"), FMath::RadiansToDegrees(ArmAt(TEXT("Turn"), 0.5).GetRotation().GetAngle()), 90.0, 2.0);
        return true;
    }));
    return true;
}

// A figure that takes the project's paint. The engine drew it in the middle of its import, for its physics asset, and flagged the instance
// it wore by itself: shaders of its own, and an asset left unsaved.
bool FMcpImportFigurePaintTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    const FString File = FPaths::ProjectSavedDir() / TEXT("SK_") + Daily->Name + TEXT(".gltf");
    const FString Strip = McpMovingStrip(false).Replace(TEXT("\"indices\":4"), TEXT("\"indices\":4,\"material\":0")).Replace(TEXT("\"skins\":"), TEXT("\"materials\":[{\"name\":\"Skin\"}],\"skins\":"));
    TestTrue(TEXT("the file is written"), Strip.Contains(TEXT("\"material\":0")) && Strip.Contains(TEXT("\"Skin\"")) && FFileHelper::SaveStringToFile(Strip, *File));
    Daily->Start(TEXT(R"((material.create_material :kind "material" :name "M_DAILY" :path "/Game/DAILY")
(material.create_material_instance :name "MI_Skin" :savePath "/Game/DAILY" :parentMaterial "/Game/DAILY/M_DAILY")
(let body (asset.import :sourcePath "Saved/SK_DAILY.gltf" :destinationPath "/Game/DAILY/SK_DAILY.SK_DAILY" :importAnimations false :materialPrefix "/Game/DAILY/MI_"))
(return (list body.mesh.materials.0.materialPath)))"));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, File, From = FPlatformTime::Seconds()]() -> bool
    {
        if (!Daily->IsDone() && FPlatformTime::Seconds() < From + 60.0)
        {
            return false;
        }
        TestTrue(TEXT("the import answers"), Daily->IsDone());
        const FString Said = Daily->Finish();
        IFileManager::Get().Delete(*File, false, true, true);
        const UMaterial* const Paint = Daily->Asset<UMaterial>(TEXT("M_"));
        const UMaterialInstanceConstant* const Skin = LoadObject<UMaterialInstanceConstant>(nullptr, *FString::Printf(TEXT("/Game/%s/MI_Skin.MI_Skin"), *Daily->Name), nullptr, LOAD_NoWarn | LOAD_Quiet);
        if (Daily->bOff || !TestTrue(TEXT("the figure wears the project's paint: ") + Said, Said.EndsWith(TEXT("/MI_Skin.MI_Skin")) && Paint && Skin))
        {
            return true;
        }
        TestTrue(TEXT("the material holds the flag for skinned meshes"), Paint->GetUsageByFlag(MATUSAGE_SkeletalMesh));
        TestFalse(TEXT("its instance has no shaders of its own"), Skin->bHasStaticPermutationResource);
        TestFalse(TEXT("and both are saved"), Paint->GetOutermost()->IsDirty() || Skin->GetOutermost()->IsDirty());
        return true;
    }));
    return true;
}
#endif
