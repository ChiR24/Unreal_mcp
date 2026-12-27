#include "Domains/Play/Through/McpTextWatch.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Dom/JsonObject.h"
#include "Misc/AutomationTest.h"
#include "UObject/Class.h"
#include "UObject/Package.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpTextWatchTest, "EngineWire.Play.TextWatch", EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// Twenty seconds of a game's texts, looked at five times a second: of all that go again only one is gone too soon.
bool FMcpTextWatchTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    using namespace McpTextWatch;
    TestTrue(TEXT("34 letters take two seconds and 0.9 to notice them, without their marks"), FMath::IsNearlyEqual(Needs(TEXT("THE BRIDGE IS OUT,<br>TAKE THE TUNNEL")), 2.9, 0.001));
    TestEqual(TEXT("a number takes none"), Needs(TEXT("+100")), 0.0);

    struct FLine
    {
        const UObject* By;
        const TCHAR* Text;
        double From, To;
        bool bInSight;
    };
    const FLine Lines[] = {
        {UObject::StaticClass(), TEXT("THE BRIDGE IS OUT, TAKE THE TUNNEL"), 2.0, 3.0, true},
        {UClass::StaticClass(), TEXT("THE TUNNEL IS OPEN AGAIN, GO ON"), 2.0, 6.0, true},
        {UStruct::StaticClass(), TEXT("A SIGN THAT WAS THERE BEFORE ANYBODY LOOKED"), 0.0, 1.0, true},
        {UPackage::StaticClass(), TEXT("+100"), 2.0, 2.4, true},
        {UField::StaticClass(), TEXT("BEHIND THE PLAYER'S BACK, READ BY NOBODY"), 2.0, 3.0, false},
        {UEnum::StaticClass(), TEXT("CUT OFF BY THE NEXT LEVEL, AS IT SHOULD BE"), 14.6, 30.0, true},
    };
    const FString Typed(TEXT("TYPED OUT LETTER BY LETTER, THEN LEFT TO STAND"));
    FWatch Watch;
    for (int32 Look = 0; Look <= 100; ++Look)
    {
        const double Clock = 0.2 * Look;
        TArray<FSaid> Now;
        for (const FLine& Line : Lines)
        {
            if (Clock >= Line.From && Clock < Line.To && (Look < 75 || Line.To < 20.0))
            {
                Now.Add({FObjectKey(Line.By), Line.Text, TEXT("Sign"), Line.bInSight});
            }
        }
        Now.Add({FObjectKey(UFunction::StaticClass()), FString::Printf(TEXT("TIME LEFT %d"), 100 - Look), TEXT("Clock"), true});
        if (Look >= 20 && Look < 60)
        {
            Now.Add({FObjectKey(UScriptStruct::StaticClass()), Typed.Left(4 * (Look - 19)), TEXT("Radio"), true});
        }
        if (Look >= 25 && Look % 10 < 5) // a second at each coin
        {
            Now.Add({FObjectKey(GetTransientPackage()), TEXT("ONE MORE TOKEN"), TEXT("Popup"), true});
        }
        if (Look == 75)
        {
            Watch.Forget();
        }
        Watch.See(Clock, Now);
    }
    const TArray<FGone> Short = Watch.TooShort();
    if (!TestEqual(TEXT("one was gone too soon"), Short.Num(), 1))
    {
        for (const FGone& Each : Short)
        {
            AddInfo(FString::Printf(TEXT("%s: %.1f s"), *Each.Text, Each.Seconds));
        }
        return false;
    }
    TestEqual(TEXT("the one that stood a second"), Short[0].Text, FString(Lines[0].Text));
    TestTrue(TEXT("with when and how long"), FMath::IsNearlyEqual(Short[0].At, 2.0, 0.01) && FMath::IsNearlyEqual(Short[0].Seconds, 1.0, 0.01) && Short[0].Times == 1);
    FJsonObject Data;
    const FString Said = Watch.Tell(Data);
    TestTrue(TEXT("it is told, with its need: ") + Said, Said.StartsWith(TEXT("1 text(s)")) && Said.Contains(TEXT("stood 1.0 s and needs 2.9")));
    TestTrue(TEXT("and listed"), Data.HasTypedField<EJson::Array>(TEXT("textsTooShort")) && Data.GetArrayField(TEXT("textsTooShort")).Num() == 1 && Data.GetNumberField(TEXT("textsCameUp")) > 4.0);
    return true;
}
#endif
