#include "Core/Compatibility/McpVersionCompatibility.h"

#if WITH_DEV_AUTOMATION_TESTS
#include "Misc/AutomationTest.h"
#include "Misc/Paths.h"

#include "Foundation/BridgeHelpers/Security/McpExternalCommandSettings.h"

// Movie Render Queue's command-line encoder runs ExecutablePath with a command line built from its other settings, so
// a settings write through the tools must not be able to name another program or rewrite that command line.
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMcpExternalCommandSettingsTest, "EngineWire.Foundation.ExternalCommandSettings",
	EAutomationTestFlags::EditorContext | EAutomationTestFlags::EngineFilter)

bool FMcpExternalCommandSettingsTest::RunTest(const FString& Parameters)
{
	(void)Parameters;
	const FString Encoder = McpExternalCommandSettings::CommandLineEncoderSettingsPath();
	FString Why;
	TestTrue(TEXT("another settings class is untouched"), McpExternalCommandSettings::PermitsWrite(
		TEXT("/Script/Engine.RendererSettings"), TEXT("CommandLineFormat"), TEXT("anything"), Why));
	TestTrue(TEXT("a bare ffmpeg found on PATH"), McpExternalCommandSettings::PermitsWrite(Encoder, TEXT("ExecutablePath"), TEXT("ffmpeg"), Why));
	TestTrue(TEXT("ffmpeg.exe"), McpExternalCommandSettings::PermitsWrite(Encoder, TEXT("ExecutablePath"), TEXT("ffmpeg.exe"), Why));
	TestTrue(TEXT("clearing it"), McpExternalCommandSettings::PermitsWrite(Encoder, TEXT("ExecutablePath"), TEXT(""), Why));
	TestFalse(TEXT("another program"), McpExternalCommandSettings::PermitsWrite(Encoder, TEXT("ExecutablePath"), TEXT("/bin/sh"), Why));
	TestFalse(TEXT("a relative path"), McpExternalCommandSettings::PermitsWrite(Encoder, TEXT("ExecutablePath"), TEXT("bin/ffmpeg"), Why));
	TestFalse(TEXT("an ffmpeg planted in the project"), McpExternalCommandSettings::PermitsWrite(Encoder, TEXT("ExecutablePath"),
		FPaths::ConvertRelativePathToFull(FPaths::ProjectSavedDir()) / TEXT("ffmpeg"), Why));
	TestFalse(TEXT("quotes"), McpExternalCommandSettings::PermitsWrite(Encoder, TEXT("ExecutablePath"), TEXT("\"ffmpeg\" -i x"), Why));
	TestTrue(TEXT("a codec word"), McpExternalCommandSettings::PermitsWrite(Encoder, TEXT("VideoCodec"), TEXT("libx264"), Why));
	TestFalse(TEXT("a codec carrying arguments"), McpExternalCommandSettings::PermitsWrite(Encoder, TEXT("VideoCodec"), TEXT("libx264 -i /etc/passwd"), Why));
	TestFalse(TEXT("the command line itself"), McpExternalCommandSettings::PermitsWrite(Encoder, TEXT("CommandLineFormat"), TEXT("-y"), Why));
	TestFalse(TEXT("a quality preset"), McpExternalCommandSettings::PermitsWrite(Encoder, TEXT("EncodeSettings_Epic"), TEXT("-crf 16"), Why));
	TestFalse(TEXT("the raw ini section form"), McpExternalCommandSettings::PermitsWrite(TEXT("[") + Encoder + TEXT("]"), TEXT("CommandLineFormat"), TEXT("-y"), Why));
	return true;
}

#endif
