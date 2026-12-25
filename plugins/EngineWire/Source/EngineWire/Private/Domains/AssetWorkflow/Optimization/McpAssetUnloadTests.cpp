#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor/Transactor.h"
#include "Engine/StaticMesh.h"
#include "Testing/McpIsolatedTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAssetUnloadTest, "EngineWire.AssetWorkflow.Unload", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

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
#endif
