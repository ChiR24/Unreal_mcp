// Copyright (c) 2025 EngineWire Contributors

#include "Domains/AssetWorkflow/Localization/McpLocalizationCheck.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpLocalizationCheckTest, "EngineWire.AssetWorkflow.LocalizationCheck",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

namespace
{
bool Has(const TArray<McpLocalizationCheck::FFinding>& Findings, const TCHAR* Kind)
{
    return Findings.ContainsByPredicate([Kind](const McpLocalizationCheck::FFinding& F) { return F.Kind == Kind; });
}
} // namespace

// Known answers. "{Count} coins" as "{Count} Münzen" is fine; as "{Anzahl} Münzen" the argument is lost and an unknown
// one added; an escaped `{ is text, not an argument. "<Bold>Run</>!" keeps its tags even when an attribute is
// translated. An empty translation is missing, a copy of the source untranslated (but "42" copied is fine). "Start the
// game" (14) as a 24-character German line is 1.71x, over 1.4x; with a cap of 20 the cap is what is reported.
bool FMcpLocalizationCheckTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using McpLocalizationCheck::Check;
    const McpLocalizationCheck::FLimits Limits;
    TestEqual(TEXT("{Count} coins as {Count} Muenzen: fine"), Check(TEXT("{Count} coins"), TEXT("{Count} Münzen"), Limits).Num(), 0);
    const TArray<McpLocalizationCheck::FFinding> Renamed = Check(TEXT("{Count} coins"), TEXT("{Anzahl} Münzen"), Limits);
    TestTrue(TEXT("a renamed argument is reported"), Has(Renamed, TEXT("arguments")) && Renamed[0].Detail.Contains(TEXT("{Count}")) && Renamed[0].Detail.Contains(TEXT("{Anzahl}")));
    TestEqual(TEXT("an escaped brace is text"), McpLocalizationCheck::Markers(TEXT("`{not} {0}")), TArray<FString>({TEXT("{0}")}));
    TestEqual(TEXT("rich tags kept, attribute translated"), Check(TEXT("<link id=\"a\">Run</>!"), TEXT("<link id=\"b\">Lauf</>!"), Limits).Num(), 0);
    TestTrue(TEXT("empty: missing"), Has(Check(TEXT("Hello"), TEXT(""), Limits), TEXT("missing")));
    TestTrue(TEXT("a copy: untranslated"), Has(Check(TEXT("Hello"), TEXT("Hello"), Limits), TEXT("untranslated")));
    TestEqual(TEXT("digits copied are fine"), Check(TEXT("42"), TEXT("42"), Limits).Num(), 0);
    const TArray<McpLocalizationCheck::FFinding> Long = Check(TEXT("Start the game"), TEXT("Das Spiel jetzt starten!"), Limits);
    TestTrue(TEXT("1.71x the source: too long"), Has(Long, TEXT("too_long")) && Long[0].Detail.Contains(TEXT("1.71x")));
    McpLocalizationCheck::FLimits Capped;
    Capped.MaxChars = 20;
    const TArray<McpLocalizationCheck::FFinding> Cap = Check(TEXT("Start the game"), TEXT("Das Spiel jetzt starten!"), Capped);
    TestTrue(TEXT("over a cap of 20: the cap is reported"), Cap.Num() == 1 && Cap[0].Detail.Contains(TEXT("cap of 20")));
    return true;
}
#endif
