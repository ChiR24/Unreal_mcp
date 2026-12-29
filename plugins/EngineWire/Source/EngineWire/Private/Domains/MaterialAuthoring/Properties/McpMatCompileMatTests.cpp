// Copyright (c) 2025 EngineWire Contributors

#include "Domains/MaterialAuthoring/McpMatPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Editor.h"
#include "HAL/IConsoleManager.h"
#include "MaterialEditingLibrary.h"
#include "Materials/MaterialExpressionSceneTexture.h"
#include MCP_MATERIAL_DOMAIN_HEADER
#include "Misc/App.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMatCompileLaterTest, "EngineWire.MaterialAuthoring.CompileLater",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMatErrorFirstTest, "EngineWire.MaterialAuthoring.ErrorFirst",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMatShakesTest, "EngineWire.MaterialAuthoring.ShakingEffect",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpMatLoopLookupTest, "EngineWire.MaterialAuthoring.LoopLookup",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// What the shader compiler said is what a reply begins with, and of a Custom node written in one line the part it points at.
bool FMcpMatErrorFirstTest::RunTest(const FString& Parameters)
{
  (void)Parameters;
  using namespace McpMaterialAuthoringHandlers;
  for (const int32 Ahead : {300, 3}) { // far into the line, and near its beginning
    const FString Before = TEXT("float2 g1 = u / 200; ") + FString::ChrN(Ahead, TEXT('a')) + TEXT("; ");
    const FString Told = McpErrorFirst(TEXT("Shader debug info dumped to: \"C:\\Project\\Saved\\ShaderDebugInfo\\M_Ground\"\n\nC:\\Engine\\Shaders\\Private\\MaterialTemplate.ush(3742,88): Shader FLumenCardCS, Permutation 0:\n"
        "\t/Engine/Generated/Material.ush:3742:88: error: redefinition of 'an' with a different type: 'float3' vs 'float'\n") +
        Before + TEXT("float3 an = 1; ") + FString::ChrN(300, TEXT('b')) + TEXT("\n") + FString::ChrN(Before.Len() + 7, TEXT(' ')) + TEXT("^"));
    TArray<FString> Lines;
    Told.ParseIntoArrayLines(Lines);
    TestTrue(TEXT("the error, its place and the mark: ") + Told, Lines.Num() == 3 && Lines[0] == TEXT("error: redefinition of 'an' with a different type: 'float3' vs 'float'"));
    TestTrue(TEXT("the mark points at the name still"), Lines.Num() == 3 && Lines[1].Len() < 200 && Lines[1].Mid(Lines[2].Find(TEXT("^"))).StartsWith(TEXT("an = 1;")));
  }
  const FString Own = TEXT("(Node Custom) Custom material Ground missing input 18 (Wet)");
  TestEqual(TEXT("one of the translator stays"), McpErrorFirst(Own), Own);
  return true;
}

namespace
{
// Its class by name, which UE exports from 5.4 on.
UMaterialExpression* SceneNode(UMaterial& Material, ESceneTextureId Reads)
{
  UMaterialExpression* const Node = UMaterialEditingLibrary::CreateMaterialExpression(&Material, FindObject<UClass>(nullptr, TEXT("/Script/Engine.MaterialExpressionSceneTexture")), -600, 0);
  static_cast<UMaterialExpressionSceneTexture*>(Node)->SceneTextureId = Reads;
  return Node;
}
} // namespace

// A blur that reads its neighbours in a loop compiles, or is told the way round what UE 5.9 makes of the loop's i; and that way compiles.
bool FMcpMatLoopLookupTest::RunTest(const FString& Parameters)
{
  (void)Parameters;
  if (!FApp::CanEverRender()) {
    AddInfo(TEXT("No renderer, so no shader is made."));
    return true;
  }
  const auto Compile = [](const TCHAR* Read) {
    UMaterial* const Material = NewObject<UMaterial>(GetTransientPackage());
    Material->MaterialDomain = MD_PostProcess;
    UMaterialExpression* const Scene = SceneNode(*Material, PPI_PostProcessInput0);
    UMaterialExpressionCustom* const Custom = CastChecked<UMaterialExpressionCustom>(UMaterialEditingLibrary::CreateMaterialExpression(Material, UMaterialExpressionCustom::StaticClass(), -300, 0));
    Custom->Code = FString::Printf(TEXT("float2 UV = GetSceneTextureUV(Parameters); float3 Sum = 0; for (int i = 0; i < 3; ++i) { %s } return Sum / 3 + 0 * Scene.rgb;"), Read);
    Custom->OutputType = CMOT_Float3;
    Custom->Inputs.Reset();
    FCustomInput& Input = Custom->Inputs.AddDefaulted_GetRef();
    Input.InputName = TEXT("Scene");
    Input.Input.Connect(0, Scene);
    UMaterialEditingLibrary::ConnectMaterialProperty(Custom, FString(), MP_EmissiveColor);
    McpMaterialAuthoringHandlers::McpRecompileEdited(Material);
    TArray<FString> Told;
    McpCaptureResponse(TEXT("loop-lookup"), [&] {
      McpMaterialAuthoringHandlers::McpWhenMaterialCompiled(GEditor->GetEditorSubsystem<UEngineWireSubsystem>(), TEXT("loop-lookup"), nullptr, Material,
                                                            [&Told](UEngineWireSubsystem&, UObject&, const TArray<FString>& Errors) { Told = Errors; });
    }, false);
    Material->MarkAsGarbage();
    return FString::Join(Told, TEXT(" "));
  };
  const FString Loop = Compile(TEXT("Sum += SceneTextureLookup(UV + i * View.BufferSizeAndInvSize.zw, 14, false).rgb;"));
  TestTrue(TEXT("a loop's own lookup compiles, or the way round is told: ") + Loop, Loop.IsEmpty() || Loop.Contains(TEXT("Work the place out before the call")));
  TestEqual(TEXT("and that way compiles"), Compile(TEXT("float2 P = UV + i * View.BufferSizeAndInvSize.zw; Sum += SceneTextureLookup(P, 14, false).rgb;")), FString());
  return true;
}

// Outlines drawn from the normals after the smoothing shake, and the reply says so. The same before it do not, nor does an
// effect that reads the picture alone.
bool FMcpMatShakesTest::RunTest(const FString& Parameters)
{
  (void)Parameters;
  const IConsoleVariable* const Smoothing = IConsoleManager::Get().FindConsoleVariable(TEXT("r.AntiAliasingMethod"));
  const bool bMoves = Smoothing && (Smoothing->GetInt() == 2 || Smoothing->GetInt() == 4);
  const auto Warned = [](int32 Place, ESceneTextureId Reads) {
    UMaterial* const Material = NewObject<UMaterial>(GetTransientPackage());
    Material->MaterialDomain = MD_PostProcess;
    Material->BlendableLocation = static_cast<EBlendableLocation>(Place);
    SceneNode(*Material, Reads);
    const TSharedPtr<FJsonObject> Reply = MakeShared<FJsonObject>();
    McpMaterialAuthoringHandlers::McpTellCompiled(*Material, TArray<FString>(), Reply);
    return FString::Join(McpHandlerUtils::GetStringArrayField(Reply, TEXT("warnings")), TEXT(" "));
  };
  const FString After = Warned(0, PPI_WorldNormal);
  TestEqual(TEXT("lines from the normals after the smoothing: ") + After, After.Contains(TEXT("WorldNormal")), bMoves);
  TestEqual(TEXT("the same before it"), Warned(1, PPI_WorldNormal), FString());
  TestEqual(TEXT("and an effect on the picture alone"), Warned(0, PPI_PostProcessInput0), FString());
  return true;
}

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
