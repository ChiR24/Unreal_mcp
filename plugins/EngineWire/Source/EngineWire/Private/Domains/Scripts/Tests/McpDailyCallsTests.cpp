// McpDailyCallsTests.cpp — the calls a level, a material, a Blueprint and a mesh are made with most, sent as a client sends
// them: steps of a script, by the names their contracts give, through the same checks. A third of the real calls counted in
// December 2026 went to actions no other test runs. Each test compares what the tool reads back with what it wrote, and
// looks at the engine's own objects beside it.

#include "Testing/McpIsolatedTest.h"
#include "Domains/Scripts/Tests/McpDailyCalls.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/PointLightComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/StaticMesh.h"
#include "Engine/StaticMeshActor.h"
#include "Materials/Material.h"
#include "Materials/MaterialExpressionMultiply.h"
#include "Materials/MaterialExpressionStaticSwitchParameter.h"
#include "Materials/MaterialInstanceConstant.h"
#include "PhysicsEngine/BodySetup.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyActorsTest, "EngineWire.Daily.Actors", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyStaticPartsTest, "EngineWire.Daily.StaticParts", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyMaterialsTest, "EngineWire.Daily.Materials", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyBlueprintsTest, "EngineWire.Daily.Blueprints", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpDailyMeshesTest, "EngineWire.Daily.Meshes", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpDailyActorsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"(
(control_actor.spawn :spawnKind "class" :meshPath "/Engine/BasicShapes/Cube.Cube" :actorName "DAILY_A" :location (list 0 0 300000) :tags (list "DAILY"))
(control_actor.set_transform :transformMode "rotation" :actorName "DAILY_A" :rotation (list 0 90 0))
(control_actor.set_transform :transformMode "scale" :actorName "DAILY_A" :scale (list 2 2 2))
(control_actor.set_transform :actorName "DAILY_A" :offset (list 100 0 0))
(let there (control_actor.get_transform :actorName "DAILY_A"))
(control_actor.set_transform :transformMode "location" :actorName "DAILY_A" :location (list there.location.x 50 300000))
(inspect.set_property :actorName "DAILY_A" :propertyName "InitialLifeSpan" :value 7)
(inspect.set_property :actorName "DAILY_A" :propertyName "StaticMeshComponent.CastShadow" :value false)
(control_actor.call_actor_function :actorName "DAILY_A" :functionName "SetActorHiddenInGame" :arguments (obj :bNewHidden true))
(control_actor.duplicate :actorName "DAILY_A" :newName "DAILY_B" :offset (list 0 500 0))
(inspect.set_property :actorName "DAILY_B" :propertyName "StaticMeshComponent.CollisionProfileName" :value "NoCollision")
(let filed (control_actor.set_folder :actorNames (list "DAILY_A" "DAILY_B" "DAILY_None") :folder "DAILY"))
(let at (control_actor.get_transform :actorName "DAILY_B"))
(let below (inspect.raycast_world :rays (list (obj :start (obj :x 100 :y 50 :z 301000) :end (obj :x 100 :y 50 :z 299000)))))
(let life (inspect.get_property :actorName "DAILY_B" :propertyName "InitialLifeSpan"))
(return (list at.location.x at.location.y at.rotation.yaw (nth at.scale 2) life.value filed.movedCount (len filed.missing) below.hitCount below.hits.0.location.z (if below.hits.0.drawsNothing "unseen" "seen")))
)"), {TEXT("control_actor.call_actor_function")});
    const AStaticMeshActor* One = Daily.Actor<AStaticMeshActor>(TEXT("_A"));
    const AStaticMeshActor* Two = Daily.Actor<AStaticMeshActor>(TEXT("_B"));
    if (Daily.bOff || !TestTrue(TEXT("a cube and its copy stand in the level"), One && Two))
    {
        return Daily.bOff;
    }
    TestEqual(TEXT("the reads answer what was written"), Read, FString(TEXT("100 550 90 2 7 2 1 1 300100 unseen")));
    const auto Stands = [](const AActor* Actor, const FVector& At)
    {
        return Actor->GetActorLocation().Equals(At, 0.1) && Actor->GetActorRotation().Equals(FRotator(0.0, 90.0, 0.0), 0.1) && Actor->GetActorScale3D().Equals(FVector(2.0), 0.01);
    };
    TestTrue(TEXT("a turn, a size and a move each leave the others"), Stands(One, FVector(100.0, 50.0, 300000.0)));
    TestTrue(TEXT("the copy stands beside it, turned and sized alike"), Stands(Two, FVector(100.0, 550.0, 300000.0)));
    TestTrue(TEXT("with its mesh, its properties and its state"), Two->GetStaticMeshComponent()->GetStaticMesh() && Two->GetStaticMeshComponent()->GetStaticMesh() == One->GetStaticMeshComponent()->GetStaticMesh() &&
             Two->InitialLifeSpan == 7.0f && !Two->GetStaticMeshComponent()->CastShadow && Two->IsHidden());
    TestTrue(TEXT("a collision preset is written by its bare name behind the part, and holds"), Two->GetStaticMeshComponent()->GetCollisionProfileName() == FName(TEXT("NoCollision")) &&
             Two->GetStaticMeshComponent()->GetCollisionEnabled() == ECollisionEnabled::NoCollision);
    TestTrue(TEXT("both are in the folder"), One->GetFolderPath() == FName(*Daily.Name) && Two->GetFolderPath() == FName(*Daily.Name));

    Daily.Run(TEXT(R"((control_actor.delete :actorName "DAILY_A"))"), {TEXT("control_actor.delete")});
    TestTrue(TEXT("one is deleted by its name, the other stays"), !Daily.Actor<AActor>(TEXT("_A")) && Daily.Actor<AActor>(TEXT("_B")));
    TestTrue(TEXT("one undo brings it back"), GEditor->UndoTransaction() && Daily.Actor<AActor>(TEXT("_A")));
    Daily.Run(TEXT(R"((control_actor.delete :deleteScope "by_tag" :tag "DAILY"))"), {TEXT("control_actor.delete")});
    TestTrue(TEXT("both go by their tag"), !Daily.Actor<AActor>(TEXT("_A")) && !Daily.Actor<AActor>(TEXT("_B")));
    return true;
}

// Floor tiles on an empty actor, whose root is made movable, as the editor makes it: the static part was attached to nothing, stood
// at the level's origin, and the call answered success. On a mesh that moves it is refused.
bool FMcpDailyStaticPartsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"(
(control_actor.spawn :spawnKind "class" :classPath "/Script/Engine.Actor" :actorName "DAILY_A" :location (list 0 0 320000))
(control_actor.edit_component :edit "add" :actorName "DAILY_A" :componentType "InstancedStaticMeshComponent" :componentName "Tiles" :meshPath "/Engine/BasicShapes/Cube" :properties (obj :Mobility "Static"))
(control_actor.spawn :spawnKind "class" :meshPath "/Engine/BasicShapes/Cube.Cube" :actorName "DAILY_B" :location (list 900 0 320000))
(control_actor.edit_component :edit "set_property" :actorName "DAILY_B" :componentName "StaticMeshComponent" :propertyName "Mobility" :value "Movable")
(let lid (try (control_actor.edit_component :edit "add" :actorName "DAILY_B" :componentType "StaticMeshComponent" :componentName "Lid" :meshPath "/Engine/BasicShapes/Cube" :properties (obj :Mobility "Static")) "refused"))
(return (list (if (== lid "refused") "refused" "taken")))
)"));
    AActor* const Empty = Daily.Actor<AActor>(TEXT("_A"));
    AActor* const Moving = Daily.Actor<AActor>(TEXT("_B"));
    if (Daily.bOff || !TestTrue(TEXT("both stand in the level"), Empty && Moving))
    {
        return Daily.bOff;
    }
    const USceneComponent* const Tiles = FindObject<USceneComponent>(Empty, TEXT("Tiles"));
    TestTrue(TEXT("the tiles stand at their actor, which is static with them"), Tiles && Tiles->GetAttachParent() && Tiles->GetAttachParent() == Empty->GetRootComponent() &&
             Tiles->Mobility == EComponentMobility::Static && Tiles->GetComponentLocation().Equals(FVector(0.0, 0.0, 320000.0), 0.1));
    TestEqual(TEXT("a static part of a moving mesh is refused"), Read, FString(TEXT("refused")));
    const USceneComponent* const Lid = FindObject<USceneComponent>(Moving, TEXT("Lid"));
    TestTrue(TEXT("and hangs on it all the same"), Lid && Lid->GetAttachParent() == Moving->GetRootComponent());
    return true;
}

bool FMcpDailyMaterialsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"(
(let made (material.create_material :kind "material" :name "M_DAILY" :path "/Game/DAILY" :shadingModel "Unlit"))
(let graph (material.add_material_node :nodeKind "batch" :materialPath made.assetPath :operations (list
  (obj :edit "add_vector_parameter" :id "tint" :parameterName "Tint" :defaultValue (list 1 0.5 0 1))
  (obj :edit "add_scalar_parameter" :id "glow" :parameterName "Glow" :defaultValue 2)
  (obj :edit "add_math_node" :id "lit" :operation "Multiply")
  (obj :edit "add_static_switch_parameter" :id "shine" :parameterName "Shine" :defaultValue false)
  (obj :edit "connect_nodes" :from "$tint" :to "$lit.A")
  (obj :edit "connect_nodes" :from "$glow" :to "$lit.B")
  (obj :edit "connect_nodes" :from "$lit" :to "$shine.True")
  (obj :edit "connect_nodes" :from "$tint" :to "$shine.False")
  (obj :edit "connect_nodes" :from "$shine" :to "Main.EmissiveColor"))))
(let copies (material.create_material_instance :parentMaterial made.assetPath :savePath "/Game/DAILY" :instances (list
  (obj :name "MI_DAILY" :parameters (list (obj :parameterName "Tint" :value (list 0 1 0 1)) (obj :parameterName "Shine" :parameterType "staticSwitch" :value true))))))
(material.set_material_parameter :parameterKind "scalar" :assetPath "/Game/DAILY/MI_DAILY" :parameterName "Glow" :value 5)
(let info (material.get_material_info :info "material" :assetPath made.assetPath))
(let copy (material.get_material_info :info "material" :assetPath "/Game/DAILY/MI_DAILY"))
(return (list graph.compiled info.nodeCount copies.created copy.shadingModel copy.blendMode copy.domain))
)"));
    UMaterial* Base = Daily.Asset<UMaterial>(TEXT("M_"));
    const UMaterialInstanceConstant* Copy = Daily.Asset<UMaterialInstanceConstant>(TEXT("MI_"));
    if (Daily.bOff || !TestTrue(TEXT("a material and its instance are there"), Base && Copy))
    {
        return Daily.bOff;
    }
    TestEqual(TEXT("it compiles, with four nodes and one instance, which says how it is drawn"), Read, FString(TEXT("1 4 1 Unlit Opaque Surface")));
    const FExpressionInput* Emissive = Base->GetExpressionInputForProperty(MP_EmissiveColor);
    const UMaterialExpressionStaticSwitchParameter* Shine = Emissive ? Cast<UMaterialExpressionStaticSwitchParameter>(Emissive->Expression) : nullptr;
    const UMaterialExpressionMultiply* Lit = Shine ? Cast<UMaterialExpressionMultiply>(Shine->A.Expression) : nullptr;
    TestTrue(TEXT("tint times glow is what it emits"), Lit && Lit->A.Expression && Lit->B.Expression && Lit->A.Expression != Lit->B.Expression);
    FLinearColor Tint = FLinearColor::Black;
    float Glow = 0.0f;
    TestTrue(TEXT("the instance has the colour it was made with and the glow set after"), Copy->Parent == Base && Copy->GetVectorParameterValue(FName(TEXT("Tint")), Tint) &&
             Tint.Equals(FLinearColor(0.0f, 1.0f, 0.0f)) && Copy->GetScalarParameterValue(FName(TEXT("Glow")), Glow) && Glow == 5.0f);
    bool bShine = false;
    FGuid Node;
    TestTrue(TEXT("and the switch it was made with turned on"), Copy->GetStaticSwitchParameterValue(FMaterialParameterInfo(TEXT("Shine")), bShine, Node) && bShine);
    return true;
}

bool FMcpDailyBlueprintsTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"(
(let made (blueprint.create :name "BP_DAILY" :savePath "/Game/DAILY" :parentClass "Actor"))
(blueprint.edit_variable :edit "add_variable" :blueprintPath made.blueprintPath :variableName "Charge" :variableType "Float")
(blueprint.edit_scs :edit "modify" :blueprintPath made.blueprintPath :compile true :applyAndSave true :operations (list
  (obj :type "add_component" :componentName "Lamp" :componentClass "PointLightComponent" :properties (obj :Intensity 123))
  (obj :type "add_component" :componentName "Crate" :componentClass "StaticMeshComponent" :meshPath "/Engine/BasicShapes/Cube")))
(let say (blueprint.edit_graph :edit "create_node" :blueprintPath made.blueprintPath :graphName "EventGraph" :nodeType "CallFunction" :memberName "PrintString"))
(blueprint.edit_graph :edit "set_pin_default_value" :blueprintPath made.blueprintPath :graphName "EventGraph" :nodeId say.nodeId :pinName "InString" :value "Hello DAILY")
(let found (blueprint.inspect_graph :info "graph" :blueprintPath made.blueprintPath :graphName "EventGraph" :filter "Hello DAILY"))
(let parts (blueprint.get_scs :blueprintPath made.blueprintPath))
(let all (inspect.get_blueprint_details :blueprintPath made.blueprintPath))
(control_actor.spawn :spawnKind "batch" :defaults (obj :folder "DAILY") :actors (list
  (obj :blueprintPath made.blueprintPath :actorName "DAILY_P" :location (list 0 0 330000))
  (obj :blueprintPath made.blueprintPath :actorName "DAILY_Q" :location (list 900 0 330000) :variables (obj :Charge 1))))
(control_actor.set_blueprint_variables :actorName "DAILY_P" :variables (obj :Charge 2.5))
(control_actor.spawn :spawnKind "blueprint" :blueprintPath made.blueprintPath :actorName "DAILY_B" :location (list 0 900 330000) :variables (obj :Charge 4) :attachTo "DAILY_P")
(let b (inspect.get_property :actorName "DAILY_B" :propertyName "Charge"))
(let lit (control_actor.spawn :spawnKind "class" :classPath "/Script/Engine.PointLight" :actorName "DAILY_S" :location (list 0 1800 330000) :properties (obj :Intensity 5000 :LightColor (list 96 255 176))))
(let p (inspect.get_property :actorName "DAILY_P" :propertyName "Charge"))
(let q (inspect.get_property :actorName "DAILY_Q" :propertyName "Charge"))
(let parents (map part parts.components part.parentComponent))
(return (list (len found.nodes) (== parts.components.2.staticMesh "/Engine/BasicShapes/Cube.Cube") (len all.variables) p.value q.value b.value (== lit.actorName "DAILY_S") (== (len parents) parts.componentCount)))
)"));
    const UBlueprint* Blueprint = Daily.Asset<UBlueprint>(TEXT("BP_"));
    if (Daily.bOff || !TestTrue(TEXT("a Blueprint is there"), Blueprint && Blueprint->GeneratedClass))
    {
        return Daily.bOff;
    }
    TestEqual(TEXT("its node, its parts and the parent of each, its variable and the copies' values are read"), Read, FString(TEXT("1 1 1 2.5 1 4 1 1")));
    const USCS_Node* Lamp = Blueprint->SimpleConstructionScript->FindSCSNode(TEXT("Lamp"));
    const UPointLightComponent* Light = Lamp ? Cast<UPointLightComponent>(Lamp->ComponentTemplate) : nullptr;
    TestTrue(TEXT("the lamp shines as asked"), Light && Light->Intensity == 123.0f && Blueprint->Status == BS_UpToDate);
    const AActor* Placed = Daily.Actor<AActor>(TEXT("_P"));
    TestTrue(TEXT("the placed copy is of the class it is now, lamp and all"), Placed && Placed->GetClass() == Blueprint->GeneratedClass && Placed->FindComponentByClass<UPointLightComponent>() &&
             Placed->GetFolderPath() == FName(*Daily.Name));
    const AActor* Rider = Daily.Actor<AActor>(TEXT("_B"));
    const AActor* Lit = Daily.Actor<AActor>(TEXT("_S"));
    const UPointLightComponent* Glow = Lit ? Lit->FindComponentByClass<UPointLightComponent>() : nullptr;
    TestTrue(TEXT("one placed alone rides the other, a light shines as it was placed"), Rider && Rider->GetAttachParentActor() == Placed && Glow && Glow->Intensity == 5000.0f && Glow->LightColor == FColor(96, 255, 176));
    return true;
}

bool FMcpDailyMeshesTest::RunTest(const FString& Parameters)
{
    if (!McpRequireIsolatedTest(*this)) return false;
    FMcpDaily Daily(*this);
    const FString Read = Daily.Run(TEXT(R"(
(manage_geometry.create_primitive :primitive "sdf" :name "DAILY_S" :location (obj :x 0 :y 0 :z 360000) :resolution 40 :shapes (list
  (obj :type "sphere" :center (obj :x 0 :y 0 :z 0) :radius 50)
  (obj :type "sphere" :center (obj :x 60 :y 0 :z 0) :radius 40 :blend 10)))
(let less (manage_geometry.optimize_mesh :optimization "simplify_mesh" :actorName "DAILY_S" :targetTriangleCount 600))
(let shade (manage_geometry.edit_dynamic_mesh :edit "bake_vertex_colors" :actorName "DAILY_S" :aoRays 16))
(let mesh (manage_geometry.convert_to_nanite :actorName "DAILY_S" :outputPath "/Game/DAILY/SM_DAILY" :collision "box" :materials (list "/Engine/BasicShapes/BasicShapeMaterial")))
(return (list (< less.trianglesAfter 601) (< 100 less.trianglesAfter) shade.aoRays mesh.naniteEnabled mesh.collision mesh.replaced))
)"));
    const UStaticMesh* Mesh = Daily.Asset<UStaticMesh>(TEXT("SM_"));
    if (Daily.bOff || !TestTrue(TEXT("a static mesh is there"), Mesh != nullptr))
    {
        return Daily.bOff;
    }
    TestEqual(TEXT("simplified, shaded and baked"), Read, FString(TEXT("1 1 16 1 box 0")));
    const FBox Box = Mesh->GetBoundingBox();
    TestTrue(FString::Printf(TEXT("two blended balls, 150 cm long and 100 high (%s)"), *Box.GetSize().ToString()), FMath::IsNearlyEqual(Box.GetSize().X, 150.0, 6.0) && FMath::IsNearlyEqual(Box.GetSize().Z, 100.0, 6.0));
    TestTrue(TEXT("with one box to stand on and the material asked for"), Mesh->GetBodySetup() && Mesh->GetBodySetup()->AggGeom.BoxElems.Num() == 1 && Mesh->GetMaterial(0) &&
             Mesh->GetMaterial(0)->GetName() == TEXT("BasicShapeMaterial"));
    return true;
}
#endif
