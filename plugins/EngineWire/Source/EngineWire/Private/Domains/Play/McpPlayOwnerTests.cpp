#include "Domains/Play/McpPlaySession.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBrokenBlueprintsTest, "EngineWire.Play.BrokenBlueprints",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A Play a call starts leaves out the editor's question about Blueprints that do not compile, so its answer names them.
bool FMcpBrokenBlueprintsTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UPackage* Package = CreatePackage(*FString::Printf(TEXT("/Temp/McpBroken_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Broken"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (!TestNotNull(TEXT("a Blueprint"), Blueprint))
    {
        return false;
    }
    // The warning starts with how many there are: this project may hold some of its own.
    const int32 Before = FCString::Atoi(*McpPlaySession::BrokenBlueprints());
    const EBlueprintStatus Was = Blueprint->Status;
    Blueprint->Status = BS_Error;
    const FString Now = McpPlaySession::BrokenBlueprints();
    TestEqual(TEXT("one more does not compile"), FCString::Atoi(*Now), Before + 1);
    TestTrue(TEXT("and is named"), Before >= 6 || Now.Contains(Package->GetName()));
    Blueprint->Status = Was;
    TestEqual(TEXT("one that compiles is not counted"), FCString::Atoi(*McpPlaySession::BrokenBlueprints()), Before);
    Blueprint->ClearFlags(RF_Public | RF_Standalone);
    Blueprint->MarkAsGarbage();
    Package->MarkAsGarbage();
    return true;
}
#endif
