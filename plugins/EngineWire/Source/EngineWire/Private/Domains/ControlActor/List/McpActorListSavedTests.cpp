// McpActorListSavedTests.cpp — control_actor list and inspect get_level_details on a saved level that is not open
// (McpLevelFile.cpp).
#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Editor/Transactor.h"
#include "Engine/PointLight.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Assets/McpAssetCreation.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsUnload.h"
#include "Materials/MaterialInterface.h"
#include "Safety/McpSafeOperationsAssetSave.h"
#include "Testing/McpIsolatedTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSavedLevelTest, "EngineWire.ControlActor.SavedLevel",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A lamp and a painted prop hung from it, in a level saved and gone from memory, answer a script as those of the open level
// do: where they stand, how bright, what paints them. Neither read opens the level, leaves it or a mesh it names in memory,
// or costs the editor its undo history, as get_level_details did.
bool FMcpSavedLevelTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"((asset.duplicate :sourcePath "/Engine/BasicShapes/Cone" :destinationPath "/Game/DAILY/SM_DAILY"))"));
    UStaticMesh* const Cone = Daily.Asset<UStaticMesh>(TEXT("SM_"));
    if (Daily.bOff || !TestNotNull(TEXT("a mesh of the project's"), Cone))
    {
        return Daily.bOff;
    }
    const FString Mesh = Cone->GetPackage()->GetName(), Level = FString::Printf(TEXT("/Game/%s/L_%s"), *Daily.Name, *Daily.Name);
    UPackage* const Package = McpCreatePackageOrNull(Level);
    if (!TestNotNull(TEXT("a package for the level"), Package))
    {
        return false;
    }
    UWorld* const Made = UWorld::CreateWorld(EWorldType::Inactive, false, *FPackageName::GetShortName(Level), Package);
    Made->SetFlags(RF_Public | RF_Standalone);
    APointLight* const Lamp = Made->SpawnActor<APointLight>(FVector(100, 0, 300), FRotator(0, 90, 0));
    Lamp->SetActorLabel(TEXT("Lamp"));
    Lamp->PointLightComponent->SetIntensity(1234.0f);
    AStaticMeshActor* const Prop = Made->SpawnActor<AStaticMeshActor>();
    Prop->SetActorLabel(TEXT("Prop"));
    Prop->SetMobility(EComponentMobility::Movable);
    Prop->GetStaticMeshComponent()->SetStaticMesh(Cone);
    Prop->GetStaticMeshComponent()->SetMaterial(0, LoadObject<UMaterialInterface>(nullptr, TEXT("/Engine/EngineMaterials/WorldGridMaterial.WorldGridMaterial")));
    Prop->AttachToActor(Lamp, FAttachmentTransformRules::KeepRelativeTransform);
    Prop->SetActorRelativeLocation(FVector(50, 0, 0)); // the lamp looks along Y, so it stands at 100, 50, 300
    TestTrue(TEXT("the level is saved"), McpSafeOperations::McpSafeAssetSave(Made));
    Made->DestroyWorld(false);
    McpHandlerUtils::UnloadUnused({Package, Cone->GetPackage()});
    const auto Gone = [&] { return !FindObject<UWorld>(nullptr, *(Level + TEXT(".") + FPackageName::GetShortName(Level))) && !FindObject<UStaticMesh>(nullptr, *(Mesh + TEXT(".") + FPackageName::GetShortName(Mesh))); };
    if (!TestTrue(TEXT("neither the level nor its mesh is in memory"), Gone()))
    {
        return false;
    }

    // A file copy can still have the source world's export name until opened and saved.
    TestEqual(TEXT("a copied map is found by package before its first load"), Daily.Run(TEXT(R"ew(
(manage_level.duplicate_level :sourcePath "/Game/DAILY/L_DAILY" :destinationPath "/Game/DAILY/Copy_DAILY")
(let copy (manage_level.get_summary :levelPath "/Game/DAILY/Copy_DAILY"))
(return (list copy.packageName (if copy.loaded "loaded" "saved")))
)ew")), FString::Printf(TEXT("/Game/%s/Copy_%s saved"), *Daily.Name, *Daily.Name));
    Daily.Run(TEXT(R"((control_actor.spawn :spawnKind "class" :classPath "/Script/Engine.TargetPoint" :actorName "DAILY_A"))"));
    const int32 Steps = GEditor->Trans->GetQueueLength();
    TestTrue(TEXT("there is something to undo"), Steps > 0);
    TestEqual(TEXT("what the saved level holds"), Daily.Run(TEXT(R"ew(
(let r (control_actor.list :levelPath "/Game/DAILY/L_DAILY" :propertyNames (list "PointLightComponent.Intensity" "StaticMeshComponent.OverrideMaterials")))
(let lamp (nth (filter a r.actors (== a.label "Lamp")) 0))
(let prop (nth (filter a r.actors (== a.label "Prop")) 0))
(let lights (control_actor.list :levelPath "/Game/DAILY/L_DAILY" :className "Light"))
(let whole (inspect.get_level_details :objectPath "/Game/DAILY/L_DAILY"))
(return (list r.count r.readFrom lamp.location.z lamp.properties.PointLightComponent.Intensity prop.location.x prop.location.y
  (if (contains (nth prop.properties.StaticMeshComponent.OverrideMaterials 0) "WorldGridMaterial") "painted" "plain") lights.count whole.readFrom))
)ew")), FString(TEXT("2 file 300 1234 100 50 painted 1 file")));
    TestTrue(TEXT("both are gone from memory again"), Gone());
    TestEqual(TEXT("and every undo step is still there"), GEditor->Trans->GetQueueLength(), Steps);

    Daily.bStops = true;
    TestTrue(TEXT("a box is not to be had of it"), Daily.Run(TEXT(R"((control_actor.list :levelPath "/Game/DAILY/L_DAILY" :bounds true))")).Contains(TEXT("only an open level has")));
    Daily.Run(TEXT(R"((control_actor.list :levelPath "/Game/DAILY/L_NONE"))"));
    TestEqual(TEXT("nor anything of one that is not there"), Daily.ErrorCode, FString(TEXT("LEVEL_NOT_FOUND")));
    return true;
}
#endif
