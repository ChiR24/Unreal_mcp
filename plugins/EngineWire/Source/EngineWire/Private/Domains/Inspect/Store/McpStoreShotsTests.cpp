// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Inspect/Look/McpLook.h"
#include "Domains/Inspect/Store/McpStoreShots.h"
#include "Domains/Inspect/Store/McpStoreShotsViews.h"
#include "Domains/Inspect/Store/McpStoreSpec.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "HAL/FileManager.h"
#include "Misc/FileHelper.h"
#include "Misc/Guid.h"
#include "Misc/Paths.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpStoreShotsTest, "EngineWire.Inspect.StoreShots",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// On random instances the lazy greedy picks what the plain greedy picks while grading fewer frames, is within 1 - 1/e of
// the exhaustive best, and its bound is never below that best; the exposure grade tells a good frame from a black or
// flat one.
bool FMcpStoreShotsTest::RunTest(const FString&)
{
    using namespace McpStoreShots;
    FRandomStream Random(98);
    double WorstRatio = 1.0, WorstCertified = 1.0;
    bool bSame = true, bBounded = true, bCertifiedHonest = true;
    int32 LazyGraded = 0, PlainGraded = 0;
    for (int32 Trial = 0; Trial < 60; ++Trial)
    {
        FProblem Problem;
        const int32 Views = 12, Subjects = 6;
        Problem.Count = 1 + Trial % 4;
        for (int32 I = 0; I < Subjects; ++I)
        {
            Problem.Weights.Add(Random.FRandRange(0.2, 3.0));
        }
        TArray<FVector2D> Places;
        TArray<double> Grades;
        for (int32 V = 0; V < Views; ++V)
        {
            TArray<double> Row;
            for (int32 I = 0; I < Subjects; ++I)
            {
                Row.Add(Random.FRand() < 0.4 ? Random.FRand() : 0.0);
            }
            Problem.Coverage.Add(Row);
            Places.Add(FVector2D(Random.FRand(), Random.FRand()));
            Grades.Add(Random.FRand());
        }
        Problem.Similarity.SetNum(Views);
        for (int32 V = 0; V < Views; ++V)
        {
            for (int32 U = 0; U < Views; ++U)
            {
                Problem.Similarity[V].Add(FMath::Exp(-FVector2D::DistSquared(Places[V], Places[U]) / 0.08));
            }
        }
        Problem.Grade = [&Grades](int32 V) { return Grades[V]; };
        if (Trial % 5 == 0)
        {
            Problem.Allowed.Init(true, Views);
            Problem.Allowed[Trial % Views] = false;
        }
        const FSelection Lazy = Select(Problem);
        const FSelection Plain = SelectPlain(Problem);
        TArray<int32> Best;
        const double Opt = Optimum(Problem, Best);
        bSame &= Lazy.Picks.Num() == Plain.Picks.Num() && FMath::IsNearlyEqual(Lazy.Value, Plain.Value, 1e-9);
        for (int32 K = 0; bSame && K < Lazy.Picks.Num(); ++K)
        {
            bSame &= Lazy.Picks[K].View == Plain.Picks[K].View;
        }
        for (const FPick& Pick : Lazy.Picks)
        {
            bSame &= !Problem.Allowed.IsValidIndex(Pick.View) || Problem.Allowed[Pick.View];
        }
        bBounded &= Lazy.Bound + 1e-9 >= Opt;
        WorstRatio = FMath::Min(WorstRatio, Opt > 0.0 ? Lazy.Value / Opt : 1.0);
        WorstCertified = FMath::Min(WorstCertified, Lazy.Certified);
        bCertifiedHonest &= Opt <= 0.0 || Lazy.Certified <= Lazy.Value / Opt + 1e-9;
        LazyGraded += Lazy.Graded;
        PlainGraded += Plain.Graded;
    }
    TestTrue(TEXT("the lazy greedy picks what the plain greedy picks"), bSame);
    TestTrue(FString::Printf(TEXT("within 1 - 1/e of the best (worst %.3f)"), WorstRatio), WorstRatio >= 1.0 - FMath::Exp(-1.0));
    TestTrue(TEXT("the bound is never below the best"), bBounded);
    // The bound is the instance's own certificate: it may be looser than 1 - 1/e, but never claims more than the truth.
    TestTrue(FString::Printf(TEXT("the certified ratio never exceeds the true ratio (worst certified %.3f)"), WorstCertified), bCertifiedHonest);
    TestTrue(FString::Printf(TEXT("frames are drawn only when they reach the top (%d against %d)"), LazyGraded, PlainGraded), LazyGraded < PlainGraded);

    TArray<FLinearColor> Black, Flat, Ramp;
    for (int32 P = 0; P < 64 * 36; ++P)
    {
        Black.Add(FLinearColor::Black);
        Flat.Add(FLinearColor(0.45f, 0.45f, 0.45f));
        const float L = float(P % 64) / 63.f;
        Ramp.Add(FLinearColor(L, L, L));
    }
    TestTrue(TEXT("a black frame grades nothing"), ExposureOf(Black).Grade < 1e-6);
    TestTrue(TEXT("a flat grey frame grades nothing"), ExposureOf(Flat).Grade < 1e-6);
    TestTrue(FString::Printf(TEXT("a full ramp grades well (%.3f)"), ExposureOf(Ramp).Grade), ExposureOf(Ramp).Grade > 0.85);
    const TArray<FLinearColor> Half = Shrink(Ramp, FIntPoint(64, 36), FIntPoint(32, 18));
    TestTrue(TEXT("shrinking keeps the mean"), FMath::IsNearlyEqual(ExposureOf(Half).MeanLuma, ExposureOf(Ramp).MeanLuma, 1e-3));

    // a bound given alone moves its pair's default to fit; two given bounds that clash are refused
    FString Why;
    const TSharedPtr<FJsonObject> AtMostThree = MakeShared<FJsonObject>();
    AtMostThree->SetNumberField(TEXT("maxCount"), 3);
    FSpec Few;
    TestTrue(TEXT("at most three reads, the fewest lowered to three"), ReadSpec(AtMostThree, Few, Why) && Few.MinCount == 3 && Few.MaxCount == 3);
    const TSharedPtr<FJsonObject> Bright = MakeShared<FJsonObject>();
    Bright->SetNumberField(TEXT("minLuma"), 0.95);
    FSpec Lit;
    TestTrue(TEXT("at least 0.95 bright reads, the brightest raised to 0.95"), ReadSpec(Bright, Lit, Why) && FMath::IsNearlyEqual(Lit.MaxLuma, 0.95));
    AtMostThree->SetNumberField(TEXT("minCount"), 4);
    FSpec Clash;
    TestFalse(TEXT("at least four and at most three is refused"), ReadSpec(AtMostThree, Clash, Why));
    // each field is read whole and within its range: a fraction, a number past the range or a value that is no number is
    // refused by name, not cut to a whole number, clamped or dropped for the default
    const auto Refuses = [&Why](const TCHAR* Field, const TSharedPtr<FJsonValue>& Value) {
        const TSharedPtr<FJsonObject> Asked = MakeShared<FJsonObject>();
        Asked->SetField(Field, Value);
        FSpec Read;
        Why.Reset();
        return !ReadSpec(Asked, Read, Why) && Why.Contains(Field);
    };
    TestTrue(TEXT("a fractional maxCount is refused"), Refuses(TEXT("maxCount"), MakeShared<FJsonValueNumber>(3.5)));
    TestTrue(TEXT("a minWidth past any store's is refused"), Refuses(TEXT("minWidth"), MakeShared<FJsonValueNumber>(1e12)));
    TestTrue(TEXT("a maxClipped over 1 is refused"), Refuses(TEXT("maxClipped"), MakeShared<FJsonValueNumber>(1.5)));
    TestTrue(TEXT("a minContrast below 0 is refused"), Refuses(TEXT("minContrast"), MakeShared<FJsonValueNumber>(-0.1)));
    TestTrue(TEXT("a duplicateFlip that is no number is refused"), Refuses(TEXT("duplicateFlip"), MakeShared<FJsonValueString>(TEXT("low"))));
    TestTrue(TEXT("a fractional maxBytes is refused"), Refuses(TEXT("maxBytes"), MakeShared<FJsonValueNumber>(1024.5)));

    // images smaller than the compare size are compared too, a pair at the size the two share: the same ramp drawn twice
    // at 64x36 and once at half that is one shot three times over; a black frame is none of them
    {
        const FString Small = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/Tests") / FGuid::NewGuid().ToString());
        TArray<FString> Files;
        const auto Draw = [&](const TCHAR* Name, const TArray<FLinearColor>& Pixels, const FIntPoint& Size) {
            FString Path;
            const bool bOk = McpLook::WriteCapture(Small / Name, Pixels, Size, McpLook::ESource::Ldr, Path, Why);
            Files.Add(Path);
            return bOk;
        };
        const bool bDrawn = Draw(TEXT("A"), Ramp, FIntPoint(64, 36)) && Draw(TEXT("B"), Ramp, FIntPoint(64, 36)) &&
                            Draw(TEXT("C"), Half, FIntPoint(32, 18)) && Draw(TEXT("D"), Black, FIntPoint(64, 36));
        FSpec Any;
        Any.MinWidth = Any.MinHeight = 1;
        Any.Aspect = 64.0 / 36.0;
        Any.MinCount = 0;
        int32 Found = 0;
        const TSharedPtr<FJsonObject> Audit = bDrawn ? AuditFiles(Files, Any, Found) : nullptr;
        const TArray<TSharedPtr<FJsonValue>>* Pairs = nullptr;
        bool bBlackAlone = true;
        if (TestTrue(TEXT("the small images are audited"), Audit.IsValid() && Audit->TryGetArrayField(TEXT("duplicates"), Pairs)))
        {
            for (const TSharedPtr<FJsonValue>& Pair : *Pairs)
            {
                bBlackAlone &= Pair->AsObject()->GetStringField(TEXT("a")) != TEXT("D.png") && Pair->AsObject()->GetStringField(TEXT("b")) != TEXT("D.png");
            }
            TestEqual(TEXT("the ramp three times over is three pairs of the same shot"), Pairs->Num(), 3);
            TestTrue(TEXT("the black frame is the same shot as none"), bBlackAlone);
        }
        IFileManager::Get().DeleteDirectory(*Small, false, true);
    }

    // a set's shots are <name>_<number> and nothing more: another set whose name starts the same is not this one's
    using McpStoreShots::Views::IsShotOf;
    TestTrue(TEXT("Arena_01 is a shot of Arena"), IsShotOf(TEXT("/Shots/Arena_01.png"), TEXT("Arena")));
    TestTrue(TEXT("Arena_120 is a shot of Arena"), IsShotOf(TEXT("/Shots/Arena_120.png"), TEXT("Arena")));
    TestFalse(TEXT("Arena_Store_01 is not a shot of Arena"), IsShotOf(TEXT("/Shots/Arena_Store_01.png"), TEXT("Arena")));
    TestTrue(TEXT("Arena_Store_01 is a shot of Arena_Store"), IsShotOf(TEXT("/Shots/Arena_Store_01.png"), TEXT("Arena_Store")));
    TestFalse(TEXT("Arena_ alone is no shot"), IsShotOf(TEXT("/Shots/Arena_.png"), TEXT("Arena")));
    TestFalse(TEXT("Arena_01b is no shot"), IsShotOf(TEXT("/Shots/Arena_01b.png"), TEXT("Arena")));

    // a set drawn again replaces the earlier one only whole: a move that fails leaves the earlier set as it was
    using namespace McpStoreShots::Views;
    const FString Folder = FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir() / TEXT("EngineWire/Tests") / FGuid::NewGuid().ToString());
    const FString Staging = StagingFolder(Folder, TEXT("Set"));
    const auto Text = [](const FString& Path) { FString Read; return FFileHelper::LoadFileToString(Read, *Path) ? Read : FString(TEXT("(none)")); };
    const auto Put = [&Why](const FString& Path, const TCHAR* Body) { return McpWriteProjectText(Path, Body, Why); };
    bool bWritten = Put(Folder / TEXT("Set_01.png"), TEXT("old 1")) && Put(Folder / TEXT("Set_02.png"), TEXT("old 2")) && Put(Folder / TEXT("Set.json"), TEXT("old poses")) &&
                    Put(Staging / TEXT("Set_01.png"), TEXT("new 1")) && Put(Staging / TEXT("Set.json"), TEXT("new poses"));
    const TArray<FString> Earlier = {Folder / TEXT("Set_01.png"), Folder / TEXT("Set_02.png")};
    TestTrue(TEXT("the new set is put in place"), bWritten && PutInPlace(Folder, TEXT("Set"), Earlier, {Staging / TEXT("Set_01.png"), Staging / TEXT("Set.json")}, Why));
    TestTrue(TEXT("its shot and manifest replace the earlier ones"), Text(Folder / TEXT("Set_01.png")) == TEXT("new 1") && Text(Folder / TEXT("Set.json")) == TEXT("new poses"));
    TestFalse(TEXT("an earlier shot the new set lacks goes"), IFileManager::Get().FileExists(*(Folder / TEXT("Set_02.png"))));
    TestFalse(TEXT("nothing is kept aside once it is in"), IFileManager::Get().FileExists(*(Folder / TEXT("Set_01.png.mcpold"))));
    TestFalse(TEXT("the staging folder goes"), IFileManager::Get().DirectoryExists(*Staging));
    bWritten = Put(Staging / TEXT("Set_01.png"), TEXT("newer 1"));
    // the file manager retries the move of the missing file, warning each time, then logs its failure
#if MCP_HAS_AUTOMATION_EXPECTED_MESSAGE
    AddExpectedMessage(TEXT("MoveFile was unable to move"), ELogVerbosity::Warning, EAutomationExpectedMessageFlags::Contains, 0);
#endif
    AddExpectedError(TEXT("Error moving file"), EAutomationExpectedErrorFlags::Contains, 1);
    TestFalse(TEXT("a staged file that is not there fails the swap"),
              bWritten && PutInPlace(Folder, TEXT("Set"), {Folder / TEXT("Set_01.png")}, {Staging / TEXT("Set_01.png"), Staging / TEXT("Set_02.png")}, Why));
    TestTrue(TEXT("and the set before it is as it was"), Text(Folder / TEXT("Set_01.png")) == TEXT("new 1") && Text(Folder / TEXT("Set.json")) == TEXT("new poses"));
    TestFalse(TEXT("with none of the failed set left"), IFileManager::Get().FileExists(*(Folder / TEXT("Set_01.png.mcpold"))) || IFileManager::Get().DirectoryExists(*Staging));
    // a write that failed part way leaves a file at the path it was given: that path is staged too, and goes with the
    // rest (a capture that never came to a write stages no path)
    bWritten = Put(Staging / TEXT("Set_01.png"), TEXT("drawn")) && Put(Staging / TEXT("Set_02.png"), TEXT("half wri"));
    Unstage(Staging, {Staging / TEXT("Set_01.png"), Staging / TEXT("Set_02.png"), FString()});
    TestTrue(TEXT("a failed write leaves nothing staged behind"), bWritten && !IFileManager::Get().DirectoryExists(*Staging));
    IFileManager::Get().DeleteDirectory(*Folder, false, true);
    return true;
}
#endif
