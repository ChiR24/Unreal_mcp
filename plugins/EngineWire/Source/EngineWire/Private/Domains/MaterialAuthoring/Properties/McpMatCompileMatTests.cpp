// Copyright (c) 2025 EngineWire Contributors

#include "Domains/MaterialAuthoring/McpMatPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "MaterialEditingLibrary.h"
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMatCompileLaterTest, "EngineWire.MaterialAuthoring.CompileLater",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
struct FCompileLaterSeen
{
  bool bAnswered = false;
  TArray<FString> Errors;
};

// A material whose Custom node calls a function that does not exist: only the shader compiler finds that. Its name is new
// each time, so no cache answers for it.
UMaterial* CompileLaterMaterial()
{
  const FString Name = TEXT("M_CompileLater_") + FGuid::NewGuid().ToString(EGuidFormats::Digits);
  UMaterial* Material = NewObject<UMaterial>(CreatePackage(*(TEXT("/Temp/") + Name)), *Name, RF_Public | RF_Standalone);
  UMaterialExpressionCustom* Custom = Cast<UMaterialExpressionCustom>(
      UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionCustom::StaticClass(), -300, 0));
  Custom->Code = FString::Printf(TEXT("return NoSuchFunction_%s();"), *Name);
  Custom->OutputType = CMOT_Float3;
  Custom->Inputs.Reset();
  UMaterialEditingLibrary::ConnectMaterialProperty(Custom, FString(), MP_EmissiveColor);
  return Material;
}
} // namespace

// While a material's shaders compile the editor stood still for every client. The call returns now, the reply follows when
// they are done, with the error only their compiler finds; a step, which the call that runs it reads, still waits.
bool FMcpMatCompileLaterTest::RunTest(const FString& Parameters)
{
  (void)Parameters;
  using namespace McpMaterialAuthoringHandlers;
  UEngineWireSubsystem* Bridge = GEditor->GetEditorSubsystem<UEngineWireSubsystem>();
  const auto Ask = [Bridge](const FString& Id, const TSharedRef<FCompileLaterSeen>& Seen) {
    UMaterial* Material = CompileLaterMaterial();
    McpRecompileEdited(Material);
    McpWhenMaterialCompiled(Bridge, Id, nullptr, Material, [Seen](UEngineWireSubsystem&, UObject& Host, const TArray<FString>& Errors) {
      Seen->bAnswered = true;
      Seen->Errors = Errors;
      Host.ClearFlags(RF_Public | RF_Standalone);
      Host.MarkAsGarbage();
    });
  };
  const TSharedRef<FCompileLaterSeen> Step = MakeShared<FCompileLaterSeen>();
  McpCaptureResponse(TEXT("compile-later-step"), [&] { Ask(TEXT("compile-later-step"), Step); }, false);
  TestTrue(TEXT("a step is answered before it returns"), Step->bAnswered);
  const TSharedRef<FCompileLaterSeen> Own = MakeShared<FCompileLaterSeen>();
  Ask(TEXT("compile-later-own"), Own);
  if (!FApp::CanEverRender()) {
    TestTrue(TEXT("with no renderer nothing compiles, so a call of its own is answered at once"), Own->bAnswered);
    return true;
  }
  TestFalse(TEXT("a call of its own returns while the shaders compile"), Own->bAnswered);
  const double Until = FPlatformTime::Seconds() + 180.0;
  ADD_LATENT_AUTOMATION_COMMAND(FFunctionLatentCommand([this, Own, Step, Until]() {
    if (!Own->bAnswered && FPlatformTime::Seconds() < Until) {
      return false;
    }
    for (const TSharedRef<FCompileLaterSeen>& Each : {Step, Own}) {
      TestTrue(TEXT("and is answered with what the shader compiler says"), Each->Errors.ContainsByPredicate([](const FString& Error) { return Error.Contains(TEXT("NoSuchFunction_")); }));
    }
    return true;
  }));
  return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
