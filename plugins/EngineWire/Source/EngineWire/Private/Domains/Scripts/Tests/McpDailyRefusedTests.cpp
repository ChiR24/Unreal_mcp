// McpDailyRefusedTests.cpp — a widget's property and a node's setting, sent as text or as an object: a struct's text keeps the
// fields it does not name, a value that is refused leaves nothing of itself, and a word that is no boolean is refused. What a
// refusal says of a word another capability takes, and of a statement where a script needs a value.

#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Blueprint/WidgetTree.h"
#include "Components/TextBlock.h"
#include "Domains/ControlEditor/McpEditorSupport.h"
#include "Domains/WidgetAuthoring/Styling/McpWidgetStyleText.h"
#include "Engine/StaticMeshActor.h"
#include "Foundation/Blueprint/McpBlueprintUtils.h"
#include "K2Node_InputKey.h"
#include "Materials/MaterialInstanceConstant.h"
#include "ScopedTransaction.h"
#include "WidgetBlueprint.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyHalfMadeTest, "EngineWire.Daily.HalfMade", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyRefusedTest, "EngineWire.Daily.Refused", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A script that stops after it made a material instance and set its colour: undo takes the colour back and the instance stays, while
// its file holds both. Instances saved so later drew their parent for hours. The answer says it, and the file read again has the colour.
bool FMcpDailyHalfMadeTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    Daily.bStops = true;
    const FString Said = Daily.Run(TEXT(R"ew(
(material.create_material_instance :name "MI_DAILY" :savePath "/Game/DAILY" :parentMaterial "/Engine/BasicShapes/BasicShapeMaterial")
(material.set_material_parameter :parameterKind "vector" :assetPath "/Game/DAILY/MI_DAILY" :parameterName "Color" :value (list 0 1 0 1))
(control_actor.get_transform :actorName "DAILY_None")
)ew"));
    Daily.bStops = false;
    const auto IsGreen = [&Daily]
    {
        const UMaterialInstanceConstant* const Made = Daily.Asset<UMaterialInstanceConstant>(TEXT("MI_"));
        FLinearColor Is = FLinearColor::Black;
        return Made && Made->GetVectorParameterValue(FName(TEXT("Color")), Is) && Is.Equals(FLinearColor(0.0f, 1.0f, 0.0f));
    };
    if (Daily.bOff || !TestTrue(TEXT("it stops where no actor is, the instance made: ") + Said, Daily.ErrorCode == TEXT("ACTOR_NOT_FOUND") && Daily.Asset<UMaterialInstanceConstant>(TEXT("MI_"))))
    {
        return Daily.bOff;
    }
    TestFalse(TEXT("its colour is undone"), IsGreen());
    TestTrue(TEXT("which is said, with the way back: ") + Said, Said.Contains(TEXT("cleanupCall deletes them")) && Said.Contains(TEXT("process reload")));
    Daily.Run(TEXT(R"((asset.process_asset :process "reload" :assetPaths (list "/Game/DAILY/MI_DAILY") :discardUnsaved true))"));
    TestTrue(TEXT("read from its file it has its colour"), IsGreen());
    // An asset that was there before the script goes back in its file too: undo reaches the editor's copy alone.
    Daily.bStops = true;
    const FString Again = Daily.Run(TEXT(R"ew(
(material.set_material_parameter :parameterKind "vector" :assetPath "/Game/DAILY/MI_DAILY" :parameterName "Color" :value (list 0 0 1 1))
(control_actor.get_transform :actorName "DAILY_None")
)ew"));
    Daily.bStops = false;
    TestTrue(TEXT("one that was there has its colour back, with nothing left to say of its file: ") + Again, IsGreen() && !Again.Contains(TEXT("filesNotUndone")));
    Daily.Run(TEXT(R"((asset.process_asset :process "reload" :assetPaths (list "/Game/DAILY/MI_DAILY") :discardUnsaved true))"));
    TestTrue(TEXT("and has it in its file"), IsGreen());

    // Creation alone leaves the same instance in memory and on disk. Cleanup is still needed, a reload is not.
    Daily.bStops = true;
    const FString Only = Daily.Run(TEXT(R"ew(
(material.create_material_instance :name "MI_Only_DAILY" :savePath "/Game/DAILY" :parentMaterial "/Engine/BasicShapes/BasicShapeMaterial")
(control_actor.get_transform :actorName "DAILY_None")
)ew"));
    const auto* Instance = Daily.Asset<UMaterialInstanceConstant>(TEXT("MI_Only_"));
    TestTrue(TEXT("the failed script left a saved instance: ") + Only, Daily.ErrorCode == TEXT("ACTOR_NOT_FOUND") && Instance &&
             FPackageName::DoesPackageExist(Instance->GetOutermost()->GetName()) && !Instance->GetOutermost()->IsDirty());
    TestTrue(TEXT("only cleanup is suggested: ") + Only, Only.Contains(TEXT("cleanupCall")) &&
             !Only.Contains(TEXT("filesNotUndone")) && !Only.Contains(TEXT("discardUnsaved")));

    // An effect a failed script made is there to go on with, as any other asset: making one is no undo step.
    Daily.bStops = true;
    Daily.Run(TEXT(R"ew(
(manage_effect.create_effect :kind "niagara_system" :name "NS_Left_DAILY" :path "/Game/DAILY")
(control_actor.get_transform :actorName "DAILY_None")
)ew"));
    Daily.bStops = false;
    TestTrue(TEXT("the effect is there, whole"), IsValid(FindObject<UObject>(nullptr, *FString::Printf(TEXT("/Game/%s/NS_Left_%s.NS_Left_%s"), *Daily.Name, *Daily.Name, *Daily.Name))));

    // One made inside somebody's own undo step (a Python script's) counts as garbage once that is undone, and its file stays. By its own path
    // its delete was refused as long as the undo history held it; with the folder, once nothing did, it read freed memory and the editor closed.
    {
        const FScopedTransaction Own(FText::FromString(Daily.Name));
        Daily.Run(TEXT(R"ew(
(manage_effect.create_effect :kind "niagara_system" :name "NS_DAILY" :path "/Game/DAILY")
(manage_effect.create_effect :kind "niagara_system" :name "NS_Two_DAILY" :path "/Game/DAILY")
)ew"));
    }
    GEditor->UndoTransaction(); // kept for a redo, as after a failed script
    const FString Folder = TEXT("/Game/") + Daily.Name, Effect = Folder + TEXT("/NS_") + Daily.Name, Two = Folder + TEXT("/NS_Two_") + Daily.Name;
    const UObject* const Undone = FindObject<UObject>(nullptr, *FString::Printf(TEXT("%s.NS_%s"), *Effect, *Daily.Name));
    TestTrue(TEXT("two effects undone, their files there"), Undone && !IsValid(Undone) && FPackageName::DoesPackageExist(Effect) && FPackageName::DoesPackageExist(Two));
    Daily.Run(TEXT(R"((asset.delete :paths (list "/Game/DAILY/NS_DAILY") :force true))"), {TEXT("asset.delete")});
    TestTrue(TEXT("the one goes by its path, the other stays"), !FPackageName::DoesPackageExist(Effect) && FPackageName::DoesPackageExist(Two));
    GEditor->ResetTransaction(FText::FromString(Daily.Name));
    Daily.Run(TEXT(R"((asset.delete :paths (list "/Game/DAILY") :force true))"), {TEXT("asset.delete")});
    TestFalse(TEXT("and that goes with the folder"), FPackageName::DoesPackageExist(Two));
    return true;
}

bool FMcpDailyRefusedTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    AddExpectedError(TEXT("OutlineSettings"), EAutomationExpectedErrorFlags::Contains, 0); // the engine's converter logs what it refuses
    FMcpDaily Daily(*this);
    Daily.Run(TEXT(R"ew(
(blueprint.edit_widget_blueprint :edit "create" :widgetPath "/Game/DAILY/WBP_DAILY")
(blueprint.add_panel_widget :widgetKind "widget_tree" :widgetPath "/Game/DAILY/WBP_DAILY" :tree (obj :type "CanvasPanel" :name "Root" :children (list (obj :type "TextBlock" :name "Word" :text "READY" :fontSize 46))))
(blueprint.set_widget_layout :layoutProperty "style" :widgetPath "/Game/DAILY/WBP_DAILY" :slotName "Word" :propertyName "Font" :value "(Size=24)")
(let made (blueprint.create :name "BP_DAILY" :savePath "/Game/DAILY" :parentClass "Actor"))
(let key (blueprint.edit_graph :edit "batch" :blueprintPath made.blueprintPath :operations (list (obj :edit "create_node" :nodeType "K2Node_InputKey" :properties (obj :InputKey "F")))))
(return (list "made"))
)ew"));
    const UWidgetBlueprint* Widget = Daily.Asset<UWidgetBlueprint>(TEXT("WBP_"));
    const UBlueprint* Board = Daily.Asset<UBlueprint>(TEXT("BP_"));
    const UTextBlock* Word = Widget && Widget->WidgetTree ? Cast<UTextBlock>(Widget->WidgetTree->FindWidget(TEXT("Word"))) : nullptr;
    const UK2Node_InputKey* Key = Board && Board->UbergraphPages.Num() > 0 ? McpBlueprintUtils::FirstNodeOfClass<UK2Node_InputKey>(Board->UbergraphPages[0]) : nullptr;
    if (Daily.bOff || !TestTrue(TEXT("a text block and a key node are there"), Word && Key))
    {
        return Daily.bOff;
    }
    const UObject* const Face = McpTextBlockFont(Word).FontObject;
    TestTrue(TEXT("a text that names the font's size keeps its face"), Face && McpTextBlockFont(Word).Size == 24);

    Daily.bStops = true;
    Daily.Run(TEXT(R"ew((blueprint.set_widget_layout :layoutProperty "style" :widgetPath "/Game/DAILY/WBP_DAILY" :slotName "Word" :propertyName "Font" :value (obj :FontObject "/Engine/EngineFonts/RobotoDistanceField.RobotoDistanceField" :OutlineSettings 5)))ew"));
    TestEqual(TEXT("a font with a field it cannot take is refused"), Daily.ErrorCode, FString(TEXT("SET_PROPERTY_FAILED")));
    TestTrue(TEXT("and nothing of it is written"), McpTextBlockFont(Word).FontObject == Face && McpTextBlockFont(Word).Size == 24);
    const auto Consume = [&Daily, Key](const TCHAR* Value)
    {
        Daily.Run(*FString::Printf(TEXT(R"ew((blueprint.edit_graph :edit "set_node_property" :blueprintPath "/Game/DAILY/BP_DAILY" :nodeId "%s" :propertyName "bConsumeInput" :propertyValue "%s"))ew"),
                                   *Key->NodeGuid.ToString(), Value));
        return Key->bConsumeInput != 0;
    };
    TestTrue(TEXT("a word that is no boolean leaves the setting on"), Consume(TEXT("perhaps")));
    TestEqual(TEXT("and is refused with the reason"), Daily.ErrorCode, FString(TEXT("PROPERTY_SET_FAILED")));
    TestTrue(TEXT("a choice the family has not got is told what a search for it finds"),
             Daily.Run(TEXT(R"ew((asset.query_asset :lookup "referencers" :assetPath "/Game/DAILY/BP_DAILY"))ew")).Contains(TEXT("a search for 'asset referencers' finds asset.inspect_asset")));
    TestTrue(TEXT("a choice that is a field of the reply is told which choice answers with it"),
             Daily.Run(TEXT(R"ew((blueprint.get_blueprint :blueprintPath "/Game/DAILY/BP_DAILY" :info "variables"))ew")).Contains(TEXT("is a field of what info 'blueprint' answers")));
    TestTrue(TEXT("a statement in a value's place is told where it goes"),
             Daily.Run(TEXT(R"ew((return (filter a (list 1 2) (+ a (wait 0)))))ew")).Contains(TEXT("(wait ...) is a statement")));
    Daily.bStops = false;
    TestFalse(TEXT("no turns it off"), Consume(TEXT("no")));
    TestEqual(TEXT("a filter looks each item up before it judges it, and a function search lists no more than asked"), Daily.Run(TEXT(R"ew(
(let there (filter at (list "/Game/DAILY/BP_DAILY" "/Game/DAILY/BP_NONE") (let r (try (asset.query_asset :lookup "exists" :assetPath at) (obj :exists false))) r.exists))
(let found (blueprint.inspect_graph :blueprintPath "/Game/DAILY/BP_DAILY" :info "functions" :words "print string" :limit 3))
(return (list (len there) (if (and (> (len found.functions) 0) (< (len found.functions) 4)) "found" "none")))
)ew")), FString(TEXT("1 found")));
    // Of a copy whose one variable took and whose other got a word that is no value of it, a batch says that it changed.
    Daily.Run(TEXT(R"ew(
(blueprint.edit_variable :edit "add_variable" :blueprintPath "/Game/DAILY/BP_DAILY" :variableName "Charge" :variableType "Float" :instanceEditable true)
(control_actor.spawn :spawnKind "blueprint" :blueprintPath "/Game/DAILY/BP_DAILY" :actorName "DAILY_A" :location (list 0 0 300000))
)ew"));
    TSharedPtr<FJsonObject> Batch;
    FJsonSerializer::Deserialize(TJsonReaderFactory<>::Create(FString::Printf(
        TEXT(R"({"subAction":"set_blueprint_variables","actors":[{"actorName":"%s_A","variables":{"Charge":7,"bHidden":"perhaps"}}]})"), *Daily.Name)), Batch);
    const FMcpCapturedResponse Part = McpCaptureResponse(TEXT("daily-variables"), [&] { GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(TEXT("daily-variables"), TEXT("control_actor"), Batch, nullptr); }, false);
    const TArray<TSharedPtr<FJsonValue>>* Affected = nullptr;
    TestTrue(FString::Printf(TEXT("a copy changed in part is among the changed (%s)"), *Part.Message),
             !Part.bSuccess && Part.Result.IsValid() && Part.Result->TryGetArrayField(TEXT("affectedActors"), Affected) && Affected->Num() == 1);
    Daily.bStops = true;
    Daily.Run(TEXT(R"ew((control_actor.spawn :spawnKind "class" :classPath "BP_NoSuchThing" :meshPath "/Engine/BasicShapes/Cube" :actorName "DAILY_P" :location (list 900 0 300000)))ew"));
    TestTrue(TEXT("a class that is not there is told, not passed over for the mesh beside it: ") + Daily.ErrorCode,
             Daily.ErrorCode == TEXT("CLASS_NOT_FOUND") && !Daily.Actor<AActor>(TEXT("_P")));
    Daily.bStops = false;
    Daily.Run(TEXT(R"ew(
(control_actor.spawn :spawnKind "class" :meshPath "/Engine/BasicShapes/Cube" :actorName "DAILY_B" :location (list 900 0 300000))
(control_actor.set_actor_collision :actorName "DAILY_B" :componentName "StaticMeshComponent0" :collisionEnabled false)
)ew"));
    const AStaticMeshActor* Cube = Daily.Actor<AStaticMeshActor>(TEXT("_B"));
    TestTrue(TEXT("one part gives up its collision, and the actor keeps its own switch"),
             Cube && Cube->GetActorEnableCollision() && Cube->GetStaticMeshComponent()->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
    Daily.bStops = true;
    const FString Whose = Daily.Run(TEXT(R"((inspect.get_property :actorName "DAILY_B" :propertyName "CastShadow"))"));
    TestTrue(TEXT("a property the actor has not got is told with the part that has it: ") + Whose, Whose.Contains(TEXT("a property of its StaticMeshComponent0: send that as componentName")));
    Daily.bStops = false;
    // The engine calls this part HeightFogComponent0, unlike nearly every other.
    TestEqual(TEXT("a part goes by its class and the number most of them have"), Daily.Run(TEXT(R"ew(
(control_actor.spawn :spawnKind "class" :classPath "/Script/Engine.ExponentialHeightFog" :actorName "DAILY_F" :location (list 0 0 300000))
(inspect.set_property :actorName "DAILY_F" :propertyName "ExponentialHeightFogComponent0.FogDensity" :value 0.25)
(let dense (inspect.get_property :actorName "DAILY_F" :propertyName "HeightFogComponent0.FogDensity"))
(return (list dense.value))
)ew")), FString(TEXT("0.25")));
    Daily.bStops = true;
    const FString Parts = Daily.Run(TEXT(R"((inspect.get_property :actorName "DAILY_F" :propertyName "NoSuchPart.FogDensity"))"));
    TestTrue(TEXT("a part the actor has not got is refused with those it has: ") + Parts, Parts.Contains(TEXT("its components: ")) && Parts.Contains(TEXT("HeightFogComponent0 (")));
    const FString Ground = Daily.Run(TEXT(R"((build_environment.edit_landscape :edit "configure_landscape_material" :landscapeName "DAILY_None" :materialPath "/Engine/BasicShapes/BasicShapeMaterial"))"));
    TestTrue(TEXT("so is a landscape: ") + Ground, Daily.ErrorCode == TEXT("LANDSCAPE_NOT_FOUND") && Ground.Contains(TEXT("The open level has no landscape")));
    Daily.bStops = false;
    const TSharedPtr<FJsonObject> Press = MakeShared<FJsonObject>();
    Press->SetStringField(TEXT("type"), TEXT("key_press"));
    TestEqual(TEXT("a key press is a tap"), NormalizeSimulatedInputTypeForMcp(Press), FString(TEXT("key_tap")));
    return true;
}
#endif
