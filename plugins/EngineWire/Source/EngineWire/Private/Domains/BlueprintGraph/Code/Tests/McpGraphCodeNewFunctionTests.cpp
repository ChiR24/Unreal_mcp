#include "Domains/BlueprintGraph/Code/McpGraphCodeWrite.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Core/Requests/McpResponseCaptureRegistry.h"
#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "EdGraph/EdGraph.h"
#include "Editor.h"
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Blueprints/McpBPCompileHelpers.h"
#include "Foundation/BridgeHelpers/Blueprints/McpNewBlueprint.h"
#include "GameFramework/Actor.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "UObject/Package.h"
#include "UObject/UnrealType.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpGraphCodeNewFunctionTest, "EngineWire.BlueprintGraph.Code.NewFunction",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Code for a function the Blueprint lacks makes it, with the inputs its head types, and an event of the same code calls it.
// An input without a type, or a value returned, cannot be made from the head: the refusal says what to write. A write that
// is refused after the function was made leaves none behind.
bool FMcpGraphCodeNewFunctionTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    const FString Path = TEXT("/Temp/McpNewFunction_") + FGuid::NewGuid().ToString(EGuidFormats::Digits) + TEXT("/BP_New");
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(AActor::StaticClass(), CreatePackage(*Path), TEXT("BP_New"), BPTYPE_Normal,
                                                                    UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    McpSafeCompileBlueprint(Blueprint);
    const auto Write = [&Path](const TCHAR* Code)
    {
        const TSharedPtr<FJsonObject> Payload = MakeShared<FJsonObject>();
        Payload->SetStringField(TEXT("action"), TEXT("write_graph_from_code"));
        Payload->SetStringField(TEXT("blueprintPath"), Path);
        Payload->SetStringField(TEXT("code"), Code);
        const FString Id = TEXT("new-function-test");
        return McpCaptureResponse(Id, [&]
        {
            GEditor->GetEditorSubsystem<UEngineWireSubsystem>()->RunHandlerInProcess(Id, TEXT("manage_blueprint"), Payload, nullptr);
        }, false);
    };
    const auto Has = [Blueprint](const TCHAR* Name) { return McpGraphCode::Write::FindFunction(Blueprint, Name) != nullptr; };

    const FMcpCapturedResponse Made = Write(TEXT("(event EventBeginPlay\n  (CallFunction|Crack 2.5 \"hi\")\n  (CallFunction|Once))\n"
                                                 "(fn Crack (To:Float Word:String)\n  (Development|PrintString Word))\n"
                                                 "(fn Once ()\n  (Development|PrintString \"once\"))"));
    TestTrue(FString::Printf(TEXT("two functions are made, and called by an event of the same code (%s)"), *Made.Message), Made.bSuccess);
    const UFunction* Crack = Blueprint->GeneratedClass->FindFunctionByName(TEXT("Crack"));
    TestTrue(TEXT("the one with the inputs its head types"), Crack && Crack->NumParms == 2 && CastField<FNumericProperty>(Crack->FindPropertyByName(TEXT("To"))) &&
             CastField<FStrProperty>(Crack->FindPropertyByName(TEXT("Word"))));
    TestTrue(TEXT("the other with none"), Blueprint->GeneratedClass->FindFunctionByName(TEXT("Once")) != nullptr && Blueprint->Status == BS_UpToDate);
    const TArray<TSharedPtr<FJsonValue>>* Rows = nullptr;
    const auto IsMade = [](const TSharedPtr<FJsonValue>& Row) { return Row->AsObject()->GetStringField(TEXT("form")).StartsWith(TEXT("fn ")) == Row->AsObject()->GetBoolField(TEXT("entryMade")); };
    TestTrue(TEXT("the reply says which were made"), Made.Result.IsValid() && Made.Result->TryGetArrayField(TEXT("forms"), Rows) && Rows->Num() == 3 &&
             IsMade((*Rows)[0]) && IsMade((*Rows)[1]) && IsMade((*Rows)[2]));
    TestTrue(TEXT("a head that types the inputs of a function that is there is read as its names"), Write(TEXT("(fn Crack (To:Float Word:String))")).bSuccess);
    const FMcpCapturedResponse Other = Write(TEXT("(fn Crack (To:Float Word:Int)\n  (Development|PrintString \"no\"))"));
    TestTrue(FString::Printf(TEXT("but not with a type it does not have (%s)"), *Other.Message),
             !Other.bSuccess && Other.ErrorCode == TEXT("CODE_INVALID") && Other.Message.Contains(TEXT("Word is string, not Int")));

    const FMcpCapturedResponse Paired = Write(TEXT("(fn Drift ((By Float))\n  (Development|PrintString \"drift\"))"));
    const UFunction* Drift = Blueprint->GeneratedClass->FindFunctionByName(TEXT("Drift"));
    TestTrue(FString::Printf(TEXT("an input and its type in brackets are one too (%s)"), *Paired.Message),
             Paired.bSuccess && Drift && Drift->NumParms == 1 && CastField<FNumericProperty>(Drift->FindPropertyByName(TEXT("By"))));

    const FMcpCapturedResponse Untyped = Write(TEXT("(fn Fade (To)\n  (Development|PrintString \"fade\"))"));
    TestTrue(FString::Printf(TEXT("an input without a type is refused, with how to write it (%s)"), *Untyped.Message),
             !Untyped.bSuccess && Untyped.ErrorCode == TEXT("FUNCTION_NOT_FOUND") && Untyped.Message.Contains(TEXT("(fn Fade (To:Float) ...)")) && !Has(TEXT("Fade")));
    const FMcpCapturedResponse Returning = Write(TEXT("(fn Same (A:Int)\n  (return A))"));
    TestTrue(FString::Printf(TEXT("so is a function that returns a value (%s)"), *Returning.Message),
             !Returning.bSuccess && Returning.Message.Contains(TEXT("add_function")) && !Has(TEXT("Same")));
    const FMcpCapturedResponse Wrong = Write(TEXT("(fn Glow (To:Float)\n  (NoSuch|Thing To))"));
    TestTrue(FString::Printf(TEXT("a body that cannot be written takes the function back out (%s)"), *Wrong.Message), !Wrong.bSuccess && !Has(TEXT("Glow")) && Has(TEXT("Once")));

    McpLetGoBlueprint(Blueprint);
    Blueprint->GetPackage()->MarkAsGarbage();
    return true;
}
#endif
