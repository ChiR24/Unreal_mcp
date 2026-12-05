// Copyright (c) 2025 EngineWire Contributors

#include "Domains/SystemControl/SaveGames/McpSaveGameAudit.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Engine/Blueprint.h"
#include "Engine/BlueprintGeneratedClass.h"
#include "GameFramework/SaveGame.h"
#include "Kismet2/KismetEditorUtilities.h"
#include "Kismet/GameplayStatics.h"
#include "Misc/AutomationTest.h"
#include "Misc/Guid.h"
#include "Serialization/MemoryReader.h"
#include "Serialization/MemoryWriter.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpSaveGameAuditTest, "EngineWire.SystemControl.SaveGameAudit",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpSaveGameAuditTest::RunTest(const FString&)
{
    using namespace McpSaveGameAudit;
    // The engine's own writer, on a Blueprint SaveGame as a game makes one (SaveGame itself is abstract): the header
    // names the class and this engine.
    UBlueprint* Blueprint = FKismetEditorUtilities::CreateBlueprint(USaveGame::StaticClass(), GetTransientPackage(), MakeUniqueObjectName(GetTransientPackage(), UBlueprint::StaticClass(), TEXT("BP_McpAuditSave")),
                                                                    BPTYPE_Normal, UBlueprint::StaticClass(), UBlueprintGeneratedClass::StaticClass());
    UClass* SaveClass = Blueprint ? Blueprint->GeneratedClass.Get() : nullptr;
    if (!TestNotNull(TEXT("a Blueprint SaveGame class"), SaveClass))
    {
        return false;
    }
    TArray<uint8> Bytes;
    USaveGame* Save = NewObject<USaveGame>(GetTransientPackage(), SaveClass);
    TestTrue(TEXT("engine writes a save"), UGameplayStatics::SaveGameToMemory(Save, Bytes));
    FMemoryReader Reader(Bytes, true);
    FHeader Header;
    TestTrue(TEXT("header reads"), ReadHeader(Reader, Header));
    TestTrue(TEXT("tagged"), Header.bTagged);
    TestEqual(TEXT("class"), Header.ClassName, SaveClass->GetPathName());
    TestEqual(TEXT("engine"), Header.EngineVersion.GetMinor(), FEngineVersion::Current().GetMinor());
    TestTrue(TEXT("file version 3 or later"), Header.FileVersion >= 3);

    // Object references as a slot stores them: path names. One resolves, one names nothing, an empty one is null.
    TArray<uint8> Refs;
    FMemoryWriter Writer(Refs);
    FString Good = UObject::StaticClass()->GetPathName();
    // Names of this run only, so no earlier run in the same editor can have made them.
    const FString Run = FGuid::NewGuid().ToString(EGuidFormats::Digits);
    FString Bad = FString::Printf(TEXT("/Game/NoSuchFolder/NoSuchAsset%s.NoSuchAsset%s"), *Run, *Run);
    FString None;
    FSoftObjectPath SoftBad(FString::Printf(TEXT("/Game/NoSuchFolder/Gone%s.Gone%s"), *Run, *Run));
    FSoftObjectPath SoftGood(UObject::StaticClass());
    Writer << Good << Bad << None;
    FString SoftBadText = SoftBad.ToString(), SoftGoodText = SoftGood.ToString();
    {
        FObjectAndNameAsStringProxyArchive Out(Writer, false);
        Out << SoftBad << SoftGood;
    }
    FMemoryReader In(Refs);
    FScanArchive Scan(In);
    UObject* First = nullptr;
    UObject* Second = nullptr;
    UObject* Third = nullptr;
    Scan << First << Second << Third;
    FSoftObjectPath ReadBad, ReadGood;
    Scan << ReadBad << ReadGood;
    TestEqual(TEXT("good path resolves"), First, static_cast<UObject*>(UObject::StaticClass()));
    TestNull(TEXT("bad path is null"), Second);
    TestNull(TEXT("empty is null"), Third);
    TestEqual(TEXT("soft path read back"), ReadBad.ToString(), SoftBadText);
    TestEqual(TEXT("two broken"), Scan.Broken.Num(), 2);
    TestTrue(TEXT("bad named"), Scan.Broken.Contains(Bad));
    TestTrue(TEXT("soft bad named"), Scan.Broken.Contains(SoftBadText));
    TestFalse(TEXT("soft good not named"), Scan.Broken.Contains(SoftGoodText));
    return true;
}
#endif
