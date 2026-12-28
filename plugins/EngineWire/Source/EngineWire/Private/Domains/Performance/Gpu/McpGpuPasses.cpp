// Copyright (c) 2025 EngineWire Contributors

#include "Domains/Performance/Gpu/McpGpuPasses.h"

#include "Foundation/HandlerUtils/McpHandlerUtilsResponses.h"
#include "Foundation/HandlerUtils/McpHandlerUtilsWorlds.h"

#include "Dom/JsonObject.h"
#include "Dom/JsonValue.h"
#include "Engine/Engine.h"
#include "HAL/IConsoleManager.h"
#include "Internationalization/Regex.h"
#include "Misc/OutputDeviceRedirector.h"
#include "Misc/ScopeLock.h"
#include "Templates/Greater.h"

namespace
{
// Set over what set it last, whoever that was, and so put back.
void McpSetAsBefore(IConsoleVariable& Setting, const FString& Value)
{
    Setting.Set(*Value, static_cast<EConsoleVariableFlags>(Setting.GetFlags() & ECVF_SetByMask));
}
} // namespace

FMcpGpuPasses::FMcpGpuPasses()
{
    // Plain lines, not the table UE 5.6 and later draw, and no profiler window over the editor.
    for (const TCHAR* Name : {TEXT("r.ProfileGPU.TableFormatting"), TEXT("r.ProfileGPU.ShowUI")})
    {
        if (IConsoleVariable* const Setting = IConsoleManager::Get().FindConsoleVariable(Name))
        {
            Before.Emplace(Setting, Setting->GetString());
            McpSetAsBefore(*Setting, TEXT("0"));
        }
    }
    GLog->AddOutputDevice(this);
    UWorld* const Playing = McpHandlerUtils::GetPlayWorld();
    GEngine->Exec(Playing ? Playing : McpHandlerUtils::GetEditorWorld(), TEXT("ProfileGPU"));
}

FMcpGpuPasses::~FMcpGpuPasses()
{
    if (GLog)
    {
        GLog->RemoveOutputDevice(this);
    }
    for (const TPair<IConsoleVariable*, FString>& Each : Before)
    {
        McpSetAsBefore(*Each.Key, Each.Value);
    }
}

void FMcpGpuPasses::Serialize(const TCHAR* V, ELogVerbosity::Type, const FName& Category)
{
    static const FName Rhi(TEXT("LogRHI"));
    if (Category == Rhi)
    {
        const FScopeLock Lock(&Guard);
        Lines.Add(V);
    }
}

bool FMcpGpuPasses::IsDone()
{
    const FScopeLock Lock(&Guard);
    Quiet = Lines.Num() == Seen ? Quiet + 1 : 0;
    Seen = Lines.Num();
    return (Seen > 0 && Quiet > 2) || FPlatformTime::Seconds() > Asked + 5.0;
}

// "      99.4% 16.80ms   Scene", three spaces a step inward; before UE 5.6 the draws stand behind the name.
TArray<FMcpGpuPass> FMcpGpuPasses::Read(const TArray<FString>& Lines)
{
    const FRegexPattern Row(TEXT("^( *)([0-9.]+)% *([0-9.]+)ms(?: \\+ ([0-9.]+) Wait)? +(.+?)(?: +[0-9]+ (?:draws?|dispatch(?:es)?) .*)?$"));
    TArray<FMcpGpuPass> Passes;
    for (const FString& Line : Lines)
    {
        FRegexMatcher Of(Row, Line.TrimEnd());
        if (Of.FindNext())
        {
            FMcpGpuPass& Pass = Passes.AddDefaulted_GetRef();
            Pass.Depth = Of.GetCaptureGroup(1).Len() / 3;
            Pass.Percent = FCString::Atod(*Of.GetCaptureGroup(2));
            Pass.Ms = FCString::Atod(*Of.GetCaptureGroup(3)) + FCString::Atod(*Of.GetCaptureGroup(4));
            Pass.Name = Of.GetCaptureGroup(5).TrimEnd();
        }
    }
    return Passes;
}

void FMcpGpuPasses::DescribeInto(const TSharedRef<FJsonObject>& Reply) const
{
    TArray<FMcpGpuPass> Passes;
    {
        const FScopeLock Lock(&Guard);
        Passes = Read(Lines);
    }
    if (Passes.Num() == 0)
    {
        McpHandlerUtils::AppendWarning(Reply, TEXT("The engine's ProfileGPU brought no passes, so gpuPasses is not here: this editor's graphics API times none, or nothing was drawn."));
        return;
    }
    TArray<double> Costs;
    for (const FMcpGpuPass& Each : Passes)
    {
        Costs.Add(Each.Ms);
    }
    Costs.Sort(TGreater<double>());
    const double Least = FMath::Max(0.05, Costs[FMath::Min(39, Costs.Num() - 1)]);
    TArray<TSharedPtr<FJsonValue>> Rows;
    for (const FMcpGpuPass& Each : Passes)
    {
        if (Each.Ms < Least || Rows.Num() >= 40)
        {
            continue;
        }
        const TSharedRef<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("pass"), Each.Name);
        Row->SetNumberField(TEXT("ms"), Each.Ms);
        Row->SetNumberField(TEXT("percent"), Each.Percent);
        Row->SetNumberField(TEXT("depth"), Each.Depth);
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    Reply->SetArrayField(TEXT("gpuPasses"), Rows);
}
