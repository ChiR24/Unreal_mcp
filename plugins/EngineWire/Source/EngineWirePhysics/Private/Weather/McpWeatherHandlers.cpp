// Copyright (c) 2025 EngineWire Contributors
//
// animation_physics audit_weather_surfaces and compile_weather_surfaces (McpWeather.h): the precipitation read from the
// call and the weather laid (McpWeatherLay.cpp); compile also bakes it into a map per mesh shown by an overlay
// material (McpWeatherBake.cpp, McpWeatherLook.cpp) and, with keepPlayTest, places the probes and keeps their Play test.
// Compile refuses what it can before its first write (the probe sites, the probe Blueprint's path and whether another
// compile's probes use it, every map's and material's path), writes and saves the maps, materials and probe
// Blueprint, and only then edits the level, as one undo step: the overlays set and the probes placed, taken back when
// a probe cannot be placed, so a refusal never leaves the level part changed (each written row then says whether its
// mesh shows the look, as it now does) and puts the probe Blueprint's recipe back. A refusal after the first save
// lists what was saved.

#include "Weather/McpWeatherProbe.h"

#include "Engine/World.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "Foundation/McpScopedEditorTransaction.h"
#include "Domains/Play/Tests/McpPlayTests.h"
#include "Misc/PackageName.h"

namespace McpWeather
{
namespace
{
UWorld* EditWorld(UEngineWireSubsystem& Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    if (!World || McpHandlerUtils::IsPlaySessionRunning())
    {
        Bridge.SendAutomationError(Socket, RequestId, World ? TEXT("Stop Play first: weather is laid on the editor level.") : TEXT("No editor world."), World ? TEXT("PIE_ACTIVE") : TEXT("EDITOR_NOT_READY"));
        return nullptr;
    }
    return World;
}

/** Saved as the reply's saved list. */
void ListSaved(FJsonObject& Report, const TArray<FString>& Saved)
{
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const FString& Each : Saved)
    {
        Rows.Add(MakeShared<FJsonValueString>(Each));
    }
    Report.SetArrayField(TEXT("saved"), Rows);
}
} // namespace

bool HandleAuditWeather(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = EditWorld(Bridge, RequestId, Socket);
    if (!World)
    {
        return true;
    }
    FField Field;
    FString Why, Code;
    const TSharedPtr<FJsonObject> Report = Lay(*World, Payload, PrecipOf(Payload), SamplingOf(Payload), Field, Why, Code);
    if (!Report)
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    McpHandlerUtils::MarkNoAssetsChanged(Report);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Weather laid on %d surfaces over %d sites (nothing written)."), Field.Components.Num(), Field.Sites.Num()), Report);
    return true;
}

bool HandleCompileWeather(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    UWorld* World = EditWorld(Bridge, RequestId, Socket);
    if (!World)
    {
        return true;
    }
    const FPrecip Precip = PrecipOf(Payload);
    const FSampling Sampling = SamplingOf(Payload);
    FField Field;
    FString Why, Code;
    const TSharedPtr<FJsonObject> Report = Lay(*World, Payload, Precip, Sampling, Field, Why, Code);
    if (!Report)
    {
        Bridge.SendAutomationError(Socket, RequestId, Why, Code);
        return true;
    }
    // every refusal that needs no write first: the probes, then where each map and material goes
    FProbeTest Test;
    const double DepthScale = FMath::Max(0.1, GetJsonNumberField(Payload, TEXT("depthScaleCm"), 50.0));
    // the maps and their materials beside the level, unless the call names a folder
    const FString Folder = GetJsonStringField(Payload, TEXT("weatherFolder"), TEXT("/Game/Weather/") + FPackageName::GetShortName(World->GetOutermost()->GetName()));
    if (!PlanProbes(Payload, *World, Precip, Sampling, Field, Test, Why, Code) || !CheckWrites(Field, Folder, Why, Code))
    {
        Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("The weather was laid, and nothing was written: %s"), *Why), Code);
        return true;
    }
    TArray<FBaked> Baked;
    TArray<TSharedPtr<FJsonValue>> Looks;
    TArray<FString> Saved;
    if (!Bake(Field, Precip, DepthScale, Folder, Baked, Saved, Why, Code) || !ApplyLook(Bridge, RequestId, Baked, DepthScale, Folder, Looks, Saved, Why, Code)
        || !WriteProbes(Bridge, RequestId, Socket, Test, Saved, Why, Code))
    {
        ListSaved(*Report, Saved);
        const FString Message = Saved.Num() == 0 ? FString::Printf(TEXT("The weather was laid but not written, and the level was left as it was: %s"), *Why)
                                                 : FString::Printf(TEXT("The weather was laid, %d of its assets were saved (listed in saved) and the level was left as it was, when this failed: %s"), Saved.Num(), *Why);
        Bridge.SendAutomationResponse(Socket, RequestId, false, Message, Report, Code.IsEmpty() ? TEXT("WEATHER_WRITE_FAILED") : *Code);
        return true;
    }
    Report->SetArrayField(TEXT("written"), Looks);
    Report->SetStringField(TEXT("weatherFolder"), Folder);
    Report->SetNumberField(TEXT("depthScaleCm"), DepthScale);
    ListSaved(*Report, Saved);
    {
        FMcpScopedEditorTransaction Transaction(FText::FromString(TEXT("Compile Weather")), EMcpMutationDurability::EditorStateOnly, TArray<UObject*>());
        ShowLooks(Baked, Looks);
        if (!PlaceProbes(*World, Precip, Sampling, Field, Test, *Report, Why, Code))
        {
            // the overlays and probes undone, the rows saying so, and the probes placed before running what they ran
            Transaction.TakeBack();
            LooksTakenBack(Baked, Looks);
            const FString Back = Test.Before ? Test.Before->PutBack() : FString();
            Bridge.SendAutomationResponse(Socket, RequestId, false,
                                          FString::Printf(TEXT("The weather's maps, materials and probe Blueprint were saved (listed in saved), but %s; the level was left as it was.%s"), *Why, *Back),
                                          Report, Code);
            return true;
        }
        Transaction.DescribeInto(Report);
    }
    McpPlayTests::KeepCompiledInto(*Report, Payload, TEXT("animation_physics.compile_weather_surfaces"), Test.Facts, Test.Hold);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("Weather written to %d surfaces over %d sites."), Looks.Num(), Field.Sites.Num()), Report);
    return true;
}
} // namespace McpWeather
