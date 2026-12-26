#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor/Transactor.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsMeshSource.h"
#include "Misc/Base64.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"
#include "Testing/McpIsolatedTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAssetReloadTest, "EngineWire.AssetWorkflow.Reload", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAssetUnloadTest, "EngineWire.AssetWorkflow.Unload", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpImportedReloadTest, "EngineWire.AssetWorkflow.GivenBack", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Of a folder's four meshes the one nothing uses goes, and is there again when something asks for it. The one an undo would
// change back, the one changed since and the one in the level stay, each with its reason.
bool FMcpAssetUnloadTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"ew(
(for one (list "IDLE" "USED" "OPEN" "DONE") (asset.duplicate :sourcePath "/Engine/BasicShapes/Cone" :destinationPath (+ "/Game/DAILY/" one "_DAILY")))
(control_actor.spawn :spawnKind "class" :meshPath "/Game/DAILY/USED_DAILY" :actorName "DAILY_A" :location (list 0 0 300000))
)ew"));
    const TWeakObjectPtr<UStaticMesh> Idle = Daily.Asset<UStaticMesh>(TEXT("IDLE_")), Open = Daily.Asset<UStaticMesh>(TEXT("OPEN_"));
    if (Daily.bOff || !TestTrue(TEXT("the meshes are there"), Idle.IsValid() && Open.IsValid()))
    {
        return Daily.bOff;
    }
    GEditor->ResetTransaction(FText::FromString(TEXT("unload test")));
    Daily.Run(TEXT(R"((asset.process_asset :process "mesh_collision" :assetPath "/Game/DAILY/DONE_DAILY" :collisionType "none"))"));
    Open->GetPackage()->SetDirtyFlag(true);
    const int32 Steps = GEditor->Trans->GetQueueLength();
    const FString Said = Daily.Run(TEXT(R"((let r (asset.process_asset :process "unload" :folderPath "/Game/DAILY"))
(return (+ (list (len r.unloaded)) (map k r.kept k.reason))))"));
    TestFalse(TEXT("the idle one is gone"), Idle.IsValid());
    TestTrue(TEXT("the others say why they stay: ") + Said, Said.StartsWith(TEXT("1 a step of the undo history changed it it has unsaved changes it is used by /")));
    TestEqual(TEXT("and the undo history is as it was"), GEditor->Trans->GetQueueLength(), Steps);
    Open->GetPackage()->SetDirtyFlag(false);
    TestTrue(TEXT("asked for, the idle one is read again"), Daily.Asset<UStaticMesh>(TEXT("IDLE_")) != nullptr);
    return true;
}

// What a mesh's file holds takes the place of what the editor holds, for the actor that wears it too. Its unsaved changes are
// dropped only where that is asked.
bool FMcpAssetReloadTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"ew((asset.duplicate :sourcePath "/Engine/BasicShapes/Cone" :destinationPath "/Game/DAILY/SM_DAILY")
(control_actor.spawn :spawnKind "class" :meshPath "/Game/DAILY/SM_DAILY" :actorName "DAILY_A" :location (list 0 0 300000)))ew"));
    UStaticMesh* const Mesh = Daily.Asset<UStaticMesh>(TEXT("SM_"));
    if (Daily.bOff || !TestNotNull(TEXT("the mesh is there"), Mesh))
    {
        return Daily.bOff;
    }
    const int32 Was = Mesh->GetLightMapResolution();
    Mesh->SetLightMapResolution(Was + 64);
    Mesh->GetPackage()->SetDirtyFlag(true);
    Daily.bStops = true;
    Daily.Run(TEXT(R"((asset.process_asset :process "reload" :assetPaths (list "/Game/DAILY/SM_DAILY")))"));
    TestEqual(TEXT("unsaved changes are not dropped unasked"), Daily.ErrorCode, FString(TEXT("DIRTY_PACKAGES")));
    Daily.bStops = false;
    const FString Said = Daily.Run(TEXT(R"((let r (asset.process_asset :process "reload" :assetPaths (list "/Game/DAILY/SM_DAILY") :discardUnsaved true))
(return (list (len r.reloaded))))"));
    const UStaticMesh* const Now = Daily.Asset<UStaticMesh>(TEXT("SM_"));
    TestTrue(TEXT("asked for, the file is read again"), Said == TEXT("1") && Now && Now->GetLightMapResolution() == Was && !Now->GetPackage()->IsDirty());
    const AStaticMeshActor* const Wearer = Daily.Actor<AStaticMeshActor>(TEXT("_A"));
    TestTrue(TEXT("and the actor wears it"), Wearer && Wearer->GetStaticMeshComponent()->GetStaticMesh() == Now);
    // What the engine says of an import's notes, which are made anew at every read, reaches no reply; what it says of a part does.
    UEngineWireSubsystem* const Listens = NewObject<UEngineWireSubsystem>();
    Listens->BeginErrorCapture();
    for (const TCHAR* Lost : {TEXT("InterchangeAssetImportData_0"), TEXT("BodySetup_0")})
    {
        UE_LOG(LogUObjectGlobals, Warning, TEXT("ReloadPackage failed to find a replacement object for '/Game/SM_A.SM_A:%s' in the new package '/Game/SM_A'."), Lost);
    }
    const FString Heard = FString::Join(Listens->EndErrorCapture(), TEXT(" "));
    TestTrue(TEXT("a reload tells of a lost part, not of the import's notes: ") + Heard, Heard.Contains(TEXT("BodySetup_0")) && !Heard.Contains(TEXT("ImportData")));
    return true;
}

// Of an imported mesh the editor keeps the source it saved until the mesh is read again: 21 GB after an evening of imports. A
// reload gives it back, with the mesh in the level all the while.
bool FMcpImportedReloadTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    const TSharedRef<FMcpDaily> Daily = MakeShared<FMcpDaily>(*this);
    const FString File = FPaths::ProjectSavedDir() / TEXT("SM_") + Daily->Name + TEXT(".gltf");
    constexpr int32 Side = 400; // a folded sheet of 320,000 triangles
    TArray<float> Corners;
    Corners.Reserve(Side * Side * 18);
    for (int32 At = 0; At < Side * Side * 6; ++At)
    {
        static const int32 Steps[6][2] = {{0, 0}, {0, 1}, {1, 1}, {0, 0}, {1, 1}, {1, 0}};
        const int32 X = At / 6 % Side + Steps[At % 6][0], Z = At / 6 / Side + Steps[At % 6][1];
        Corners.Add(X * 0.01f);
        Corners.Add((X + Z) % 2 * 0.002f);
        Corners.Add(Z * 0.01f);
    }
    const int32 Bytes = Corners.Num() * sizeof(float);
    TestTrue(TEXT("the file is written"), FFileHelper::SaveStringToFile(FString::Printf(TEXT(R"({"asset":{"version":"2.0"},"scene":0,"scenes":[{"nodes":[0]}],"nodes":[{"mesh":0,"name":"Sheet"}],
"meshes":[{"name":"Sheet","primitives":[{"attributes":{"POSITION":0}}]}],"accessors":[{"bufferView":0,"componentType":5126,"count":%d,"type":"VEC3","min":[0,0,0],"max":[4,0.002,4]}],
"bufferViews":[{"buffer":0,"byteLength":%d}],"buffers":[{"byteLength":%d,"uri":"data:application/octet-stream;base64,)"), Corners.Num() / 3, Bytes, Bytes) +
        FBase64::Encode(reinterpret_cast<const uint8*>(Corners.GetData()), Bytes) + TEXT("\"}]}"), *File));
    Daily->Start(TEXT(R"ew((let made (asset.import :sourcePath "Saved/SM_DAILY.gltf" :destinationPath "/Game/DAILY/SM_DAILY.SM_DAILY" :nanite false :collisionType "none"))
(control_actor.spawn :spawnKind "class" :meshPath "/Game/DAILY/SM_DAILY" :actorName "DAILY_A" :location (list 0 0 300000))
(return (list made.mesh.triangles)))ew"));
    ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Daily, File, From = FPlatformTime::Seconds()]() -> bool
    {
        if (!Daily->IsDone() && FPlatformTime::Seconds() < From + 120.0)
        {
            return false;
        }
        IFileManager::Get().Delete(*File, false, true, true);
        const FString Made = Daily->IsDone() ? Daily->Finish() : FString();
        if (Daily->bOff || !TestEqual(TEXT("the sheet is imported"), Made, FString(TEXT("320000"))))
        {
            return true;
        }
        McpHandlerUtils::TrimMeshSources(0); // its loaded source, which goes between two calls anyway
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
        FString Count, Freed;
        Daily->Run(TEXT(R"((let r (asset.process_asset :process "reload" :assetPaths (list "/Game/DAILY/SM_DAILY")))
(return (list (len r.reloaded) r.freedMegabytes)))")).Split(TEXT(" "), &Count, &Freed);
        TestTrue(FString::Printf(TEXT("a reload gives back what the import left (%s MB)"), *Freed), Count == TEXT("1") && FCString::Atof(*Freed) >= 40.0f);
        const AStaticMeshActor* const Wearer = Daily->Actor<AStaticMeshActor>(TEXT("_A"));
        const UStaticMesh* const Worn = Wearer ? Wearer->GetStaticMeshComponent()->GetStaticMesh() : nullptr;
        TestTrue(TEXT("and the level draws the same mesh"), Worn && Worn == Daily->Asset<UStaticMesh>(TEXT("SM_")) && Worn->GetNumTriangles(0) == 320000);
        AddInfo(FString::Printf(TEXT("%s MB given back of 320,000 triangles"), *Freed));
        return true;
    }));
    return true;
}
#endif
