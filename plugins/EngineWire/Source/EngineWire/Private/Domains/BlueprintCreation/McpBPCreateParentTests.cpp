// Copyright (c) 2025 EngineWire Contributors

#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "AssetRegistry/AssetRegistryModule.h"
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "EngineWireSubsystem.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpBlueprintCreateParentTest, "EngineWire.Blueprint.CreateParent",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A parent class that resolves to nothing is refused: blueprintType stood in for it, so an Actor Blueprint was made and
// saved in its place, and a Blueprint already at the path answered as the one asked for.
bool FMcpBlueprintCreateParentTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Folder = TEXT("/Game/McpCreateParent_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
    const auto Create = [&Folder](const TCHAR* Name, const TCHAR* Parent)
    {
        const FString Id = TEXT("blueprint-create-parent-test");
        const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
        Payload->SetStringField(TEXT("action"), TEXT("create"));
        Payload->SetStringField(TEXT("blueprintPath"), Folder / Name);
        Payload->SetStringField(TEXT("parentClass"), Parent);
        Payload->SetStringField(TEXT("blueprintType"), TEXT("Actor"));
        return McpCaptureResponse(Id, [&]
        {
            GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("manage_blueprint"), Payload, nullptr);
        }, false);
    };
    const TCHAR* const NoClass = TEXT("/Script/NoSuchModule.NoSuchClass");
    TestEqual(TEXT("a parent that is no class is refused, whatever the type"), Create(TEXT("BP_New"), NoClass).ErrorCode, FString(TEXT("CLASS_NOT_FOUND")));
    TestNull(TEXT("and nothing was made"), FindPackage(nullptr, *(Folder / TEXT("BP_New"))));

    UPackage* const Package = CreatePackage(*(Folder / TEXT("BP_There")));
    UBlueprint* const There = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_There"), BPTYPE_Normal,
                                                                      UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    if (TestNotNull(TEXT("an Actor Blueprint already at the path"), There))
    {
        FAssetRegistryModule::AssetCreated(There);
        TestEqual(TEXT("it is not answered for a parent that is no class"), Create(TEXT("BP_There"), NoClass).ErrorCode, FString(TEXT("CLASS_NOT_FOUND")));
        TestTrue(TEXT("and is for the parent it has"), Create(TEXT("BP_There"), TEXT("/Script/Engine.Actor")).bSuccess);
        FAssetRegistryModule::AssetDeleted(There);
        McpLetGoBlueprint(There);
    }
    Package->ClearDirtyFlag();
    Package->MarkAsGarbage();
    return true;
}
#endif
