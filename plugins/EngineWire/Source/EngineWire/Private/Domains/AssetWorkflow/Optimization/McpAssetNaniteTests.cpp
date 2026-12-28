// Copyright (c) 2025 EngineWire Contributors

#include "Core/Requests/McpVisitAssets.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Animation/MorphTarget.h"
#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/AssetWorkflow/Optimization/McpAssetNanite.h"
#include "Engine/SkeletalMesh.h"
#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"
#include "Engine/StaticMesh.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpNaniteListTest, "EngineWire.AssetWorkflow.NaniteList", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
const TCHAR* const McpTwoMeshes = TEXT(R"((asset.duplicate :sourcePath "/Engine/BasicShapes/Cube" :destinationPath "/Game/DAILY/SM_DAILY")
(asset.duplicate :sourcePath "/Engine/BasicShapes/Cone" :destinationPath "/Game/DAILY/CO_DAILY"))");
} // namespace

// A script waits for a list of meshes as for an import, and one that is not there does not stop the others.
bool FMcpNaniteListTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    Daily->Run(McpTwoMeshes);
    for (const TCHAR* Which : {TEXT("SM_"), TEXT("CO_")})
    {
        UStaticMesh* Mesh = Daily->Asset<UStaticMesh>(Which);
        if (Daily->bOff || !TestNotNull(Which, Mesh))
        {
            return Daily->bOff;
        }
        MCP_STATIC_MESH_NANITE_SETTINGS(Mesh).bEnabled = false;
    }
    Daily->Start(TEXT(R"((material.create_material :kind "material" :name "M_DAILY" :path "/Game/DAILY")
(let on (try (asset.nanite_rebuild_mesh :assetPaths (list "/Game/DAILY/SM_DAILY" "/Game/DAILY/None" "/Game/DAILY/CO_DAILY")) "partly"))
(return (list on)))"));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, From = FPlatformTime::Seconds()]() -> bool
    {
        if (!Daily->IsDone() && FPlatformTime::Seconds() < From + 60.0)
        {
            return false;
        }
        TestTrue(TEXT("the script answers"), Daily->IsDone());
        TestEqual(TEXT("the call says that one failed"), Daily->Finish(), FString(TEXT("partly")));
        for (const TCHAR* Which : {TEXT("M_"), TEXT("SM_"), TEXT("CO_")}) // made before the wait, and changed in it
        {
            TestTrue(FString(TEXT("the script names what it changed: ")) + Which, Daily->Changed.Contains(TEXT("/Game/") + Daily->Name + TEXT("/") + Which + Daily->Name));
        }
        for (const TCHAR* Which : {TEXT("SM_"), TEXT("CO_")})
        {
            const UStaticMesh* Mesh = Daily->Asset<UStaticMesh>(Which);
            TestTrue(Which, Mesh && MCP_STATIC_MESH_NANITE_ENABLED(Mesh) && !Mesh->GetPackage()->IsDirty());
        }
        // Glass on them: such a slot is drawn with the default material, which only the engine's log said.
        Daily->Run(TEXT(R"((asset.process_asset :process "mesh_materials" :assetPaths (list "/Game/DAILY/SM_DAILY" "/Game/DAILY/CO_DAILY") :materials (list (obj :slot 0 :materialPath "/Engine/EngineDebugMaterials/M_SimpleUnlitTranslucent"))))"));
        TestEqual(TEXT("each is warned of"), Daily->Warnings.FilterByPredicate([](const FString& Line) { return Line.Contains(TEXT("Nanite draws only opaque")); }).Num(), 2);
        return true;
    }));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpNaniteMovingTest, "EngineWire.AssetWorkflow.NaniteOnAMovingMesh", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A mesh on a skeleton takes Nanite as a static one does, on an engine that draws such meshes by it, and what stands still on it from
// then on is told.
bool FMcpNaniteMovingTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    Daily->Run(TEXT(R"((asset.duplicate :sourcePath "/Engine/EngineMeshes/SkeletalCube" :destinationPath "/Game/DAILY/SK_DAILY"))"));
    USkeletalMesh* Mesh = Daily->Asset<USkeletalMesh>(TEXT("SK_"));
    if (Daily->bOff || !TestNotNull(TEXT("the mesh"), Mesh))
    {
        return Daily->bOff;
    }
    const FMeshNaniteSettings* Settings = McpAssetNanite::SettingsOf(Mesh);
    if (!Settings)
    {
        AddInfo(TEXT("This engine draws no skeletal mesh by Nanite."));
        return true;
    }
    const FString Said = Daily->Run(TEXT(R"((let on (asset.nanite_rebuild_mesh :assetPath "/Game/DAILY/SK_DAILY" :trianglePercent 50))
(return (list on.naniteEnabled on.trianglePercent)))"));
    TestEqual(TEXT("the call says what it set"), Said, FString(TEXT("1 50")));
    TestTrue(TEXT("the mesh has it on and is saved"), Settings->bEnabled && !Mesh->GetPackage()->IsDirty());
    const FString Warned = FString::Join(Daily->Warnings, TEXT("; "));
    TestTrue(TEXT("it is built with data to be drawn by it, where the project's shader formats have it"), McpAssetNanite::HasData(Mesh) || !McpAssetNanite::IsTargeted());
    TestEqual(TEXT("where they have not, that is said, and else nothing: ") + Warned, Warned.Contains(TEXT("SM6")), !McpAssetNanite::IsTargeted());

    const TSharedPtr<FJsonObject> Told = MakeShared<FJsonObject>();
    Mesh->GetMorphTargets().Add(NewObject<UMorphTarget>(Mesh, TEXT("Smile")));
    McpAssetNanite::Warn(Mesh, Told);
    Mesh->GetMorphTargets().Pop();
    TestTrue(TEXT("a mesh with a morph target is, which Nanite does not play"), FString::Join(McpHandlerUtils::GetStringArrayField(Told, TEXT("warnings")), TEXT("; ")).Contains(TEXT("by its bones alone")));

    Daily->Run(TEXT(R"((asset.nanite_rebuild_mesh :assetPath "/Game/DAILY/SK_DAILY" :enabled false))"));
    TestFalse(TEXT("and it goes off again"), Settings->bEnabled || McpAssetNanite::HasData(Mesh));
    return true;
}

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVisitChangesTest, "EngineWire.Core.Requests.VisitChanges", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Assets changed one a turn: the reply comes in the last turn and names what each of them changed.
bool FMcpVisitChangesTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    Daily->Run(McpTwoMeshes);
    TArray<FSoftObjectPath> Meshes;
    for (const TCHAR* Which : {TEXT("SM_"), TEXT("CO_")})
    {
        Meshes.Emplace(Daily->Asset<UStaticMesh>(Which));
    }
    if (Daily->bOff || !TestTrue(TEXT("two meshes"), Meshes[0].IsValid() && Meshes[1].IsValid()))
    {
        return Daily->bOff;
    }
    const FString Id = Daily->Name + TEXT("_visit");
    const TSharedPtr<FJsonObject> Changes = MakeShared<FJsonObject>();
    UEngineWireSubsystem* Subsystem = GEditor->GetEditorSubsystem<UEngineWireSubsystem>();
    const TSharedRef<bool> bLater = MakeShared<bool>(false);
    FMcpResponseCaptureRegistry::Get().Begin(Id, false);
    Subsystem->RunLatentReply(Id, TEXT("visit test"), [Subsystem, Id, Meshes, Changes, bLater]()
    {
        McpVisitAssets(*Subsystem, Id, TEXT("visit test"), nullptr, Meshes, [](int32, UObject* Asset) { Asset->Modify(); Asset->MarkPackageDirty(); },
            [Id, Changes](UEngineWireSubsystem& Live) { Live.SendAutomationResponse(nullptr, Id, true, TEXT("done"), Changes); }, 0.0, Changes);
        *bLater = !FMcpResponseCaptureRegistry::Get().HasReply(Id);
    });
    TestTrue(TEXT("the second mesh waits for a later turn"), *bLater);
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, Id, Meshes, From = FPlatformTime::Seconds()]() -> bool
    {
        if (!FMcpResponseCaptureRegistry::Get().HasReply(Id) && FPlatformTime::Seconds() < From + 20.0)
        {
            return false;
        }
        const FMcpCapturedResponse Reply = FMcpResponseCaptureRegistry::Get().End(Id);
        const TArray<FString> Changed = McpHandlerUtils::GetStringArrayField(Reply.Result, TEXT("changedPackages"));
        for (const FSoftObjectPath& Mesh : Meshes)
        {
            TestTrue(TEXT("the reply names ") + Mesh.GetLongPackageName(), Changed.Contains(Mesh.GetLongPackageName()));
        }
        return true;
    }));
    return true;
}
#endif
