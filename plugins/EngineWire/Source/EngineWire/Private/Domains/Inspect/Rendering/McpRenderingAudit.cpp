// Copyright (c) 2025 EngineWire Contributors
//
// inspect audit_rendering (McpRenderingAudit.h): the checks asked read as facts, judged at once, then one list of
// findings.

#include "Domains/Inspect/Rendering/McpRenderingAudit.h"

#include "Algo/Find.h"
#include "Domains/Inspect/Look/McpLook.h"
#include "Components/StaticMeshComponent.h"
#include "Editor.h"
#include "Engine/StaticMesh.h"
#include "EngineUtils.h"
#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/Responses/McpJsonFields.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"
#include "HAL/FileManager.h"
#include "HAL/IConsoleManager.h"
#include "Interfaces/IProjectManager.h"
#include "Misc/ConfigCacheIni.h"
#include "Misc/Paths.h"
#include "ProjectDescriptor.h"

namespace McpRenderingAudit
{
namespace
{
const TCHAR* const Checks[] = {TEXT("lumen"), TEXT("nanite"), TEXT("pso"), TEXT("shader_complexity"), TEXT("permutations"), TEXT("looks")};

// A console variable's value; INDEX_NONE when this engine has none of that name.
int32 Var(const TCHAR* Name)
{
    const IConsoleVariable* Variable = IConsoleManager::Get().FindConsoleVariable(Name);
    return Variable ? Variable->GetInt() : INDEX_NONE;
}

// The RHIs (BothCaches' index) each platform the project ships on draws with, and whether that platform's own
// settings let the file cache run beside precaching: the platforms the .uproject targets, or the editor's own.
void ReadShips(FRead& Read)
{
    using McpDatalog::FValue;
    TArray<FString> Platforms;
    if (const FProjectDescriptor* Project = IProjectManager::Get().GetCurrentProject())
    {
        for (const FName& Name : Project->TargetPlatforms) Platforms.AddUnique(Name.ToString());
    }
    if (Platforms.Num() == 0) Platforms.Add(FPlatformProperties::IniPlatformName());
    for (const FString& Platform : Platforms)
    {
        FConfigFile Engine;
        FConfigCacheIni::LoadLocalIniFile(Engine, TEXT("Engine"), true, *Platform);
        auto Flag = [&Engine](const TCHAR* Section, const TCHAR* Key) { bool B = false; Engine.GetBool(Section, Key, B); return B; };
        TArray<int32> Rhis;
        const TCHAR* Android = TEXT("/Script/AndroidRuntimeSettings.AndroidRuntimeSettings");
        FString WindowsRhi;
        Engine.GetString(TEXT("/Script/WindowsTargetPlatform.WindowsTargetSettings"), TEXT("DefaultGraphicsRHI"), WindowsRhi);
        if (Platform == TEXT("Linux") || (Platform == TEXT("Android") && Flag(Android, TEXT("bSupportsVulkan"))) ||
            (Platform == TEXT("Windows") && WindowsRhi.EndsWith(TEXT("_Vulkan")))) Rhis.Add(0);
        if (Platform == TEXT("Android") && Flag(Android, TEXT("bBuildForES31"))) Rhis.Add(1);
        if (Platform == TEXT("Mac") || Platform == TEXT("IOS") || Platform == TEXT("TVOS")) Rhis.Add(2);
        for (int32 Rhi : Rhis)
        {
            int32 Both = 0;
            Engine.GetInt(TEXT("SystemSettings"), BothCaches[Rhi], Both) || Engine.GetInt(TEXT("ConsoleVariables"), BothCaches[Rhi], Both);
            Read.Facts.Add(TEXT("ships"), {FValue::Symbol(Platform), FValue::Number(Rhi), FValue::Number(Both != 0)});
            Read.Ships.Add({Platform, Rhi});
        }
    }
}
} // namespace

void ReadLumen(UWorld* World, FRead& Read, const TSharedPtr<FJsonObject>& Facts)
{
    using McpDatalog::FValue;
    for (const TCHAR* Name : {TEXT("r.DynamicGlobalIlluminationMethod"), TEXT("r.ReflectionMethod"), TEXT("r.Lumen.HardwareRayTracing"), TEXT("r.RayTracing"),
                              TEXT("r.GenerateMeshDistanceFields"), TEXT("r.AllowStaticLighting")})
    {
        Read.Facts.Add(TEXT("cvar"), {FValue::Symbol(Name), FValue::Number(Var(Name))});
    }
    Read.Facts.Add(TEXT("lumen_asked"), {});
    const bool bFields = Var(TEXT("r.GenerateMeshDistanceFields")) == 1;
    Facts->SetBoolField(TEXT("lumenGlobalIllumination"), Var(TEXT("r.DynamicGlobalIlluminationMethod")) == 1);
    Facts->SetBoolField(TEXT("lumenReflections"), Var(TEXT("r.ReflectionMethod")) == 1);
    Facts->SetBoolField(TEXT("hardwareRayTracing"), Var(TEXT("r.Lumen.HardwareRayTracing")) == 1 && Var(TEXT("r.RayTracing")) == 1);
    Facts->SetBoolField(TEXT("meshDistanceFields"), bFields);
    if (!World)
    {
        return;
    }
    Read.Facts.Add(TEXT("world"), {});
    TSet<const UStaticMesh*> Seen;
    const FBoolProperty* Own = FindFProperty<FBoolProperty>(UStaticMesh::StaticClass(), TEXT("bGenerateMeshDistanceField"));
    for (TActorIterator<AActor> It(World); It; ++It)
    {
        TInlineComponentArray<UStaticMeshComponent*> Components(*It);
        for (const UStaticMeshComponent* Component : Components)
        {
            const UStaticMesh* Mesh = Component ? Component->GetStaticMesh() : nullptr;
            if (!Mesh || Seen.Contains(Mesh) || Mesh->GetNumSourceModels() == 0)
            {
                continue;
            }
            Seen.Add(Mesh);
            const int32 M = Read.LumenMeshes.Add(Mesh->GetPathName());
            Read.Facts.Add(TEXT("lumen_mesh"), {FValue::Number(M), FValue::Bool(Own && Own->GetPropertyValue_InContainer(Mesh)),
                                                FValue::Float(Mesh->GetSourceModel(0).BuildSettings.DistanceFieldResolutionScale)});
        }
    }
}

void ReadPso(FRead& Read, const TSharedPtr<FJsonObject>& Facts)
{
    using McpDatalog::FValue;
    Read.Precaching = Var(TEXT("r.PSOPrecaching"));
    const int32 Pipeline = Var(TEXT("r.ShaderPipelineCache.Enabled"));
    TArray<FString> Caches;
    for (const TCHAR* Pattern : {TEXT("*.spc"), TEXT("*.upipelinecache"), TEXT("*.stablepc.csv")})
    {
        TArray<FString> Found;
        IFileManager::Get().FindFilesRecursive(Found, *FPaths::Combine(FPaths::ProjectDir(), TEXT("Build")), Pattern, true, false);
        Caches.Append(Found);
    }
    Read.Facts.Add(TEXT("pso_asked"), {});
    Read.Facts.Add(TEXT("cvar"), {FValue::Symbol(TEXT("r.PSOPrecaching")), FValue::Number(Read.Precaching)});
    Read.Facts.Add(TEXT("cvar"), {FValue::Symbol(TEXT("r.ShaderPipelineCache.Enabled")), FValue::Number(Pipeline)});
    // Vulkan, OpenGL and Metal skip the bundled cache while precaching is on, unless the platform lets both run.
    ReadShips(Read);
    Read.Facts.Add(TEXT("caches"), {FValue::Number(Caches.Num())});
    Facts->SetNumberField(TEXT("psoPrecaching"), Read.Precaching);
    Facts->SetNumberField(TEXT("shaderPipelineCache"), Pipeline);
    Facts->SetArrayField(TEXT("bundledPipelineCaches"), McpHandlerUtils::ToJsonStringArray(Caches));
}

bool Handle(UEngineWireSubsystem& Bridge, const FString& RequestId, const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    TSet<FString> Asked;
    for (const FString& Name : McpHandlerUtils::GetStringArrayField(Payload, TEXT("checks")))
    {
        const TCHAR* const* Known = Algo::FindByPredicate(Checks, [&Name](const TCHAR* Check) { return Name.Equals(Check, ESearchCase::IgnoreCase); });
        if (!Known)
        {
            Bridge.SendAutomationError(Socket, RequestId, FString::Printf(TEXT("checks takes lumen, nanite, pso, shader_complexity, permutations and looks; '%s' is none of them."), *Name), TEXT("INVALID_ARGUMENT"));
            return true;
        }
        Asked.Add(*Known);
    }
    if (Asked.Num() == 0)
    {
        // No checks named: every check but looks, which draws every look kept for the level and so runs only when asked.
        for (const TCHAR* Check : Checks)
        {
            if (FCString::Strcmp(Check, TEXT("looks")) != 0)
            {
                Asked.Add(Check);
            }
        }
    }
    FString Root = GetJsonStringField(Payload, TEXT("path"));
    Root = Root.IsEmpty() ? TEXT("/Game") : Root;
    UWorld* World = McpHandlerUtils::GetEditorWorld();
    FRead Read;
    TSharedPtr<FJsonObject> Facts = MakeShared<FJsonObject>();
    if (Asked.Contains(TEXT("lumen")))
    {
        ReadLumen(World, Read, Facts);
    }
    if (Asked.Contains(TEXT("pso")))
    {
        ReadPso(Read, Facts);
    }
    // A level withheld from the caller leaves its meshes unread, as ReadLumen leaves its lights.
    if (Asked.Contains(TEXT("nanite")) && World)
    {
        ReadNanite(World, int64(GetJsonNumberField(Payload, TEXT("naniteCandidateTriangles"), 50000.0)), Read, Facts);
    }
    Read.MaxInstructions = int32(GetJsonNumberField(Payload, TEXT("maxInstructions"), 512.0));
    Read.MaxPermutations = int32(GetJsonNumberField(Payload, TEXT("maxPermutations"), 64.0));
    if (Asked.Contains(TEXT("shader_complexity")) || Asked.Contains(TEXT("permutations")))
    {
        ReadShaders(Root, GetJsonIntField(Payload, TEXT("materialOffset"), 0), GetJsonIntField(Payload, TEXT("materialLimit"), DefaultMaterialLimit),
                    Asked.Contains(TEXT("shader_complexity")), Asked.Contains(TEXT("permutations")), Read, Facts);
    }
    FString Error;
    TArray<FFinding> Findings = Judge(Read, Facts, &Error);
    if (!Error.IsEmpty())
    {
        Bridge.SendAutomationError(Socket, RequestId, Error, TEXT("INTERNAL_ERROR"));
        return true;
    }
    bool bTruncated = false;
    if (Facts->TryGetBoolField(TEXT("materialsTruncated"), bTruncated) && bTruncated)
    {
        // The verdict covers only the materials measured: the note says how many more there are and where the next page starts.
        const int32 From = int32(Facts->GetNumberField(TEXT("materialsOffset")));
        const int32 Considered = int32(Facts->GetNumberField(TEXT("materialsConsidered")));
        const int32 Total = int32(Facts->GetNumberField(TEXT("materialsTotal")));
        Findings.Add({Asked.Contains(TEXT("shader_complexity")) ? TEXT("shader_complexity") : TEXT("permutations"), TEXT("materials_truncated"), Root,
                      FString::Printf(TEXT("only materials %d to %d of the %d under %s were measured: send materialOffset %d for the next %d, or a narrower path"),
                                      From + 1, From + Considered, Total, *Root, From + Considered, FMath::Min(Considered, Total - From - Considered)),
                      false});
    }
    if (Asked.Contains(TEXT("looks")))
    {
        // Visual regressions: each look kept for this level (inspect capture_look) drawn again and judged with FLIP.
        TArray<McpLook::FKeptVerdict> Changed;
        Facts->SetObjectField(TEXT("looks"), McpLook::KeptLooksBlock(World, Payload, Changed));
        for (const McpLook::FKeptVerdict& Look : Changed)
        {
            Findings.Add({TEXT("looks"), TEXT("look_changed"), Look.Name, FString::Printf(TEXT("the level no longer renders as look '%s' was kept: %s"), *Look.Name, *Look.Actual)});
        }
    }
    TArray<TSharedPtr<FJsonValue>> Rows;
    int32 Defects = 0;
    for (const FFinding& Finding : Findings)
    {
        TSharedPtr<FJsonObject> Row = MakeShared<FJsonObject>();
        Row->SetStringField(TEXT("check"), Finding.Check);
        Row->SetStringField(TEXT("kind"), Finding.Kind);
        Row->SetStringField(TEXT("subject"), Finding.Subject);
        Row->SetStringField(TEXT("detail"), Finding.Detail);
        Row->SetBoolField(TEXT("defect"), Finding.bDefect);
        Defects += Finding.bDefect ? 1 : 0;
        Rows.Add(MakeShared<FJsonValueObject>(Row));
    }
    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("verdict"), Defects > 0 ? TEXT("issues") : TEXT("sound"));
    Result->SetArrayField(TEXT("findings"), Rows);
    Result->SetNumberField(TEXT("defects"), Defects);
    Result->SetObjectField(TEXT("facts"), Facts);
    Result->SetArrayField(TEXT("checks"), McpHandlerUtils::ToJsonStringArray(Asked.Array()));
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    Bridge.SendAutomationResponse(Socket, RequestId, true, FString::Printf(TEXT("%d rendering issue(s) and %d note(s) over %d check(s)."),
        Defects, Findings.Num() - Defects, Asked.Num()), Result, FString());
    return true;
}
} // namespace McpRenderingAudit
