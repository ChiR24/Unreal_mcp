#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "BlueprintActionDatabase.h"
#include "Components/SphereComponent.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraph.h"
#include "EdGraphSchema_K2.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "Engine/Engine.h"
#include "Engine/Level.h"
#include "Engine/LevelScriptBlueprint.h"
#include "Engine/SCS_Node.h"
#include "Engine/SimpleConstructionScript.h"
#include "Engine/World.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "GameFramework/Actor.h"
#include "K2Node_CallFunction.h"
#include "K2Node_ComponentBoundEvent.h"
#include "Kismet2/BlueprintEditorUtils.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Misc/PackageName.h"
#include "UObject/Package.h"

namespace McpGraphCodeWriteCases
{
using namespace McpGraphCode;

UPackage* ScratchPackage()
{
    return CreatePackage(*FString::Printf(TEXT("/Temp/McpGraphCodeWriteCases_%s"), *FGuid::NewGuid().ToString(EGuidFormats::Digits)));
}

// An Actor Blueprint of its own, in memory only.
struct FScratch
{
    UPackage* Package = ScratchPackage();
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), Package, TEXT("BP_Cases"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UEdGraph* Events = Blueprint && Blueprint->UbergraphPages.Num() > 0 ? Blueprint->UbergraphPages[0] : nullptr;

    void AddVariable(const TCHAR* Name, const FName Category)
    {
        FEdGraphPinType Type;
        Type.PinCategory = Category;
        FBlueprintEditorUtils::AddMemberVariable(Blueprint, Name, Type);
    }

    // Compiled, and its actions on the menu: an asset the registry never heard of is not listed by itself.
    void List()
    {
        McpSafeCompileBlueprint(Blueprint);
        FBlueprintActionDatabase::Get().RefreshAssetActions(Blueprint);
    }

    ~FScratch()
    {
        if (Blueprint)
        {
            FBlueprintActionDatabase::Get().ClearAssetActions(Blueprint);
            Blueprint->ClearFlags(RF_Public | RF_Standalone);
            Blueprint->MarkAsGarbage();
        }
        Package->MarkAsGarbage();
    }
};

// Code written into Graph as write_graph_from_code writes it: why it was refused, empty when it was not.
FString WriteInto(UBlueprint* Blueprint, UEdGraph* Graph, const FString& Code)
{
    TArray<FSExpr> Forms;
    FString Error;
    if (!ParseSExpr(Code, Forms, Error))
    {
        return Error;
    }
    Write::OperatorHeadsToForms(Forms);
    Write::FGraphPlan Plan;
    Plan.Graph = Graph;
    for (int32 At = 0; At < Forms.Num(); ++At)
    {
        Plan.Forms.Add(At);
    }
    const TSet<FString> Titles = Write::CodeTitles(Forms);
    TArray<FMenuEntry> Candidates = MenuCandidates(Titles);
    TMap<UEdGraphNode*, int32> Made;
    TArray<TSharedPtr<FJsonValue>> Rows;
    const bool bWritten = Write::PlanGraph(Forms, Plan, Error) && Write::BuildForms(Blueprint, Forms, Candidates, Titles, Plan, Made, Rows, Error);
    return bWritten ? FString() : Error;
}

FString ReadOf(UBlueprint* Blueprint, UEdGraph* Graph, const TCHAR* Entry)
{
    const TSharedPtr<FJsonObject> Read = MakeShared<FJsonObject>();
    TArray<FString> Names;
    ReadAsCode(Blueprint, {Graph}, {Entry}, true, *Read, Names);
    FString Text;
    Read->TryGetStringField(TEXT("code"), Text);
    return Text;
}

// An input of the first call of Function in Graph; null when nothing calls it.
const UEdGraphPin* InputOf(const UEdGraph* Graph, const TCHAR* Function, const TCHAR* Pin)
{
    for (const UEdGraphNode* Node : Graph->Nodes)
    {
        const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
        if (Call && Call->FunctionReference.GetMemberName() == FName(Function))
        {
            return Call->FindPin(Pin, EGPD_Input);
        }
    }
    return nullptr;
}
} // namespace McpGraphCodeWriteCases

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeLevelBlueprintTest, "EngineWire.BlueprintGraph.Code.LevelBlueprint",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// The engine lists a level Blueprint's own members under its world. Asked for under the Blueprint, a custom event the code
// had just made could not be called ("no CallFunction|OpenGate; it offers CallFunction|OpenGate"), and its bOpen read back
// under a name the writer does not find.
bool FMcpGraphCodeLevelBlueprintTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpGraphCodeWriteCases;
    UPackage* Package = ScratchPackage();
    Package->SetFlags(RF_Transient);
    UWorld* World = UWorld::CreateWorld(EWorldType::Editor, false, FName(*FPackageName::GetShortName(Package)), Package, true);
    if (!TestNotNull(TEXT("a level of its own"), World))
    {
        return false;
    }
    GEngine->CreateNewWorldContext(EWorldType::Editor).SetCurrentWorld(World); // the action menu follows the worlds that have one
    UBlueprint* Level = World->PersistentLevel->GetLevelScriptBlueprint(false);
    UEdGraph* Events = Level && Level->UbergraphPages.Num() > 0 ? Level->UbergraphPages[0] : nullptr;
    if (TestNotNull(TEXT("its Blueprint has an event graph"), Events))
    {
        FEdGraphPinType Flag;
        Flag.PinCategory = UEdGraphSchema_K2::PC_Boolean;
        FBlueprintEditorUtils::AddMemberVariable(Level, TEXT("bOpen"), Flag);
        const FString Code = TEXT("(event Custom|OpenGate\n  (Variables|Default|SetOpen true))\n(event Custom|Knock\n  (CallFunction|OpenGate))");
        TestEqual(TEXT("an event the code makes can be called by the code"), WriteInto(Level, Events, Code), FString());
        TestTrue(TEXT("and is"), Events->Nodes.ContainsByPredicate([](const UEdGraphNode* Node) {
            const UK2Node_CallFunction* Call = Cast<UK2Node_CallFunction>(Node);
            return Call && Call->FunctionReference.GetMemberName() == FName(TEXT("OpenGate"));
        }));
        const FString Text = ReadOf(Level, Events, TEXT("Custom|OpenGate"));
        TestTrue(FString::Printf(TEXT("its variable reads back as the menu names it:\n%s"), *Text), Text.Contains(TEXT("(Variables|Default|SetOpen true)")));
    }
    if (Level)
    {
        FBlueprintActionDatabase::Get().ClearAssetActions(Level);
    }
    FBlueprintActionDatabase::Get().ClearAssetActions(World);
    World->DestroyWorld(false);
    GEngine->DestroyWorldContext(World);
    Package->MarkAsGarbage();
    return true;
}
#endif
