// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Audio/McpAudioPrivate.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Components/AudioComponent.h"
#include "Editor.h"
#include "Engine/Engine.h"
#include "Engine/World.h"
#include "Misc/AutomationTest.h"
#include "Sound/SoundWave.h"
#include "UObject/Package.h"
#include "UObject/UObjectGlobals.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpAudioSoundOwnerTest, "EngineWire.Audio.SoundOwner",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A sound the editor plays is no part of the open level: made in the level's WorldSettings, it was the last change the journal
// had of a level another session had left unsaved. Nothing is played here.
bool FMcpAudioSoundOwnerTest::RunTest(const FString& Parameters)
{
    (void)Parameters;
    UWorld* World = GEditor ? GEditor->GetEditorWorldContext().World() : nullptr;
    USoundWave* Sound = LoadObject<USoundWave>(nullptr, TEXT("/Engine/EngineSounds/WhiteNoise.WhiteNoise"));
    if (!TestNotNull(TEXT("the editor's world"), World) || !TestNotNull(TEXT("an engine sound"), Sound))
    {
        return false;
    }
    if (!GEngine->UseSound() || !World->GetAudioDevice().IsValid())
    {
        AddInfo(TEXT("This editor has no sound (-nosound): nothing to check."));
        return true;
    }
    FString Touched;
    FCoreUObjectDelegates::ObjectsModifiedThisFrame.Empty(); // the engine tells of an object once a frame
    const FDelegateHandle Handle = FCoreUObjectDelegates::OnObjectModified.AddLambda([World, &Touched](UObject* Object)
    {
        Touched += Object && Object->IsIn(World->GetOutermost()) ? Object->GetName() + TEXT(" ") : FString();
    });
    const TWeakObjectPtr<UAudioComponent> Made = McpAudioHandlers::McpCreateSound2D(World, Sound, 1.0f, 1.0f, 0.0f);
    CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
    if (TestTrue(TEXT("the sound's component outlives a garbage collection"), Made.IsValid()))
    {
        TestTrue(TEXT("and stands in no level"), Made->GetOutermost() == GetTransientPackage());
        Made->DestroyComponent();
        CollectGarbage(GARBAGE_COLLECTION_KEEPFLAGS);
        TestFalse(TEXT("ended, it is gone"), Made.IsValid(/*bEvenIfPendingKill=*/true));
    }
    FCoreUObjectDelegates::OnObjectModified.Remove(Handle);
    TestEqual(TEXT("nothing of the open level was touched"), Touched, FString());
    return true;
}
#endif // WITH_DEV_AUTOMATION_TESTS
