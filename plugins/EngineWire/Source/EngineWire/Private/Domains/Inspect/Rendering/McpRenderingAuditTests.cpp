// McpRenderingAuditTests.cpp — two parts that draw one Nanite mesh with two materials: each finding names its own.

#include "Domains/Inspect/Rendering/McpRenderingAudit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpRenderingAuditTest, "EngineWire.Inspect.RenderingFindings",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpRenderingAuditTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpRenderingAudit;
    using McpDatalog::FValue;
    FRead Read;
    Read.Meshes = {TEXT("/Game/SM_Window")};
    Read.Triangles = {0};
    Read.Facts.Add(TEXT("mesh"), {FValue::Number(0), FValue::Bool(true), FValue::Number(0)});
    Read.Facts.Add(TEXT("slot"), {FValue::Number(0), FValue::Number(0), FValue::Symbol(TEXT("translucent")), FValue::Bool(false)});
    Read.Facts.Add(TEXT("slot"), {FValue::Number(0), FValue::Number(0), FValue::Symbol(TEXT("masked")), FValue::Bool(false)});
    const TPair<int32, int32> Slot(0, 0);
    Read.UndrawnMaterial.Add(Slot, TEXT("M_Glass"));
    Read.SlowMaterial.Add(Slot, TEXT("M_Curtain"));
    Read.MaskedSlots.Add(Slot);
    FString Error;
    const TArray<FFinding> Found = Judge(Read, MakeShared<FJsonObject>(), &Error);
    const auto Names = [&Found](const TCHAR* Kind, const TCHAR* Material)
    {
        return Found.ContainsByPredicate([&](const FFinding& Each) { return Each.Kind == Kind && Each.Detail.Contains(Material); });
    };
    TestTrue(TEXT("what Nanite does not draw is the glass ") + Error, Names(TEXT("nanite_translucent"), TEXT("M_Glass")));
    TestTrue(TEXT("what it draws slowly is the curtain"), Names(TEXT("nanite_programmable"), TEXT("M_Curtain")));
    return true;
}
#endif
