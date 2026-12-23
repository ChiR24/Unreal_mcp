// Copyright (c) 2025 EngineWire Contributors

#include "Domains/ControlEditor/McpEditorVideoCapture.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "HAL/IConsoleManager.h"
#include "Misc/AutomationTest.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpVideoCaptureSilencedTest, "EngineWire.ControlEditor.CaptureSoundInBackground",
                                 EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

// A capture whose editor is not in front records the game at its own volume, muted past the recording, and leaves both
// console variables as it found them.
bool FMcpVideoCaptureSilencedTest::RunTest(const FString &Parameters) {
  (void)Parameters;
  IConsoleVariable *Mute = IConsoleManager::Get().FindConsoleVariable(TEXT("au.MuteAudio"));
  IConsoleVariable *NoAppVolume = IConsoleManager::Get().FindConsoleVariable(TEXT("au.DisableAppVolume"));
  if (!Mute || !NoAppVolume) return true;  // an engine without them: the reply says the sound was lost
  const int32 MuteWas = Mute->GetInt(), VolumeWas = NoAppVolume->GetInt();
  McpVideoCapture::FMcpVideoCapture C;
  for (int32 Tick = 0; Tick < 3; ++Tick) McpVideoCapture::RecordSilencedForMcp(C, true);
  TestTrue(TEXT("the mixer leaves the editor's volume out"), NoAppVolume->GetInt() == 1);
  TestTrue(TEXT("and the output is muted"), Mute->GetInt() == 1);
  McpVideoCapture::RecordSilencedForMcp(C, false);
  TestTrue(TEXT("in front again, or stopped, the volume is back first, still muted"), NoAppVolume->GetInt() == VolumeWas && Mute->GetInt() == 1);
  for (int32 Tick = 0; Tick < 3; ++Tick) McpVideoCapture::RecordSilencedForMcp(C, false);
  TestTrue(TEXT("then both are as they were"), Mute->GetInt() == MuteWas && NoAppVolume->GetInt() == VolumeWas);
  TestFalse(TEXT("no sound was lost"), C.bSoundLost);
  return true;
}
#endif
