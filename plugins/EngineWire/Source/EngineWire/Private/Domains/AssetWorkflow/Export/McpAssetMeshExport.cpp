// export_mesh: writes a static or skeletal mesh asset (or an animation, on its preview mesh) to a glTF, GLB, FBX or
// OBJ file through the editor's own exporters, so it can be handed to a DCC tool, a web viewer or a mesh checker.

#include "EngineWireSubsystem.h"
#include "Foundation/BridgeHelpers/McpHelpers.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "AssetExportTask.h"
#include "Animation/AnimSequence.h"
#include "Engine/SkeletalMesh.h"
#include "Misc/App.h"
#include "CoreGlobals.h"
#include "Exporters/Exporter.h"
#include "HAL/FileManager.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "UObject/GCObjectScopeGuard.h"
#include <string_view>

// What the exporters log while they run reaches the reply's warnings through the request's own log capture; what the glTF
// exporter notes of each material and mesh section is said once instead (MaterialNotes).
namespace McpMeshExport
{
// The glTF exporter divides by a refraction its baking may give as 0 and writes "ior":inf, over which a reader refuses the whole
// file as no JSON. In its place goes the refraction glTF takes where none is written, in as many bytes. True when one was there.
bool MendRefraction(TArray<uint8>& File)
{
    static const char Broken[] = "\"ior\":inf";
    const std::string_view Text(reinterpret_cast<const char*>(File.GetData()), File.Num());
    bool bMended = false;
    for (size_t At = Text.find(Broken); At != std::string_view::npos; At = Text.find(Broken, At + 1))
    {
        FMemory::Memcpy(File.GetData() + At + 6, "1.5", 3);
        bMended = true;
    }
    return bMended;
}

// Do not even read an earlier export on failure. Replace only the exact file read for repair.
bool FinishExport(bool bExported, const FString& Format, const FString& File, FString& Error)
{
    if (!bExported || !Format.StartsWith(TEXT("gl"))) return bExported;
    TArray<uint8> Content;
    FMcpProjectFileStamp Expected, Written;
    if (!McpReadProjectFile(File, Content, Expected, Error) || !Expected.bValid || Content.IsEmpty()) return false;
    return !MendRefraction(Content) || McpReplaceProjectFile(File, Content, Expected, Written, Error);
}

namespace
{
constexpr int32 McpMaxListedFiles = 50;

// Each file in Folder with its last write time.
TMap<FString, FDateTime> McpFolderFiles(const FString& Folder)
{
    TArray<FString> Names;
    IFileManager::Get().FindFiles(Names, *(Folder / TEXT("*")), true, false);
    TMap<FString, FDateTime> Files;
    for (const FString& Name : Names)
    {
        Files.Add(Name, IFileManager::Get().GetTimeStamp(*(Folder / Name)));
    }
    return Files;
}

// The glTF exporter's options, what a material works out baked into textures of Size pixels, or not at all for 0. By name, as the
// exporter is a plugin's; null where it has no such option. A plain look baked at the exporter's own 1024 took two seconds a mesh.
UObject* McpGltfBaking(int32 Size)
{
    UClass* const Class = FindObject<UClass>(nullptr, TEXT("/Script/GLTFExporter.GLTFExportOptions"));
    UObject* const Options = Class ? NewObject<UObject>(GetTransientPackage(), Class) : nullptr;
    const auto Set = [Class, Options](const TCHAR* Name, const FString& Text)
    {
        FProperty* const Property = Class ? Class->FindPropertyByName(Name) : nullptr;
        return Property && MCP_PROPERTY_IMPORT_TEXT(Property, *Text, Property->ContainerPtrToValuePtr<void>(Options), Options, PPF_None) != nullptr;
    };
    const bool bSet = Size == 0 ? Set(TEXT("BakeMaterialInputs"), TEXT("Disabled")) :
        Set(TEXT("DefaultMaterialBakeSize"), FString::Printf(TEXT("(X=%d,Y=%d,bAutoDetect=False)"), Size, Size));
    return bSet ? Options : nullptr;
}

// The glTF exporter's lines on materials, taken out of the request's log: for the reply's message, by the materials' names.
// One or two came for each material of each mesh section, so an evening's exports filled 50 warnings a script, which is
// all a script's reply keeps, and nobody acted on one.
FString MaterialNotes(UEngineWireSubsystem& Bridge, bool bNoneBaked)
{
    TArray<FString> Rough, Left;
    Bridge.ForgetCapturedMessages([&Rough, &Left, bNoneBaked](const FString& Line)
    {
        const bool bRough = Line.Contains(TEXT("but the lightmap UV"));
        const bool bLeft = bNoneBaked && (Line.Contains(TEXT("baking is disabled")) || Line.Contains(TEXT("Failed to export")));
        FString Name; // the word after the line's first "material "
        if (!Line.StartsWith(TEXT("[LogGLTFExporter]")) || !(bRough || bLeft) || !Line.Split(TEXT("material "), nullptr, &Name))
        {
            return false;
        }
        int32 End = INDEX_NONE;
        (bRough ? Rough : Left).AddUnique(Name.FindChar(TEXT(' '), End) ? Name.Left(End) : Name);
        return true;
    });
    const auto Said = [](const TArray<FString>& Names, const TCHAR* What)
    {
        FString Text;
        for (int32 At = 0; At < Names.Num() && At < 5; ++At)
        {
            Text += (At > 0 ? TEXT(", ") : TEXT("")) + Names[At];
        }
        const FString More = Names.Num() > 5 ? FString::Printf(TEXT(" and %d more"), Names.Num() - 5) : FString();
        return Text.IsEmpty() ? Text : FString::Printf(TEXT(" %s: %s%s."), What, *Text, *More);
    };
    return Said(Rough, TEXT("Baked over UVs of the mesh that overlap or are empty, so parts may look wrong in the file")) +
        Said(Left, TEXT("Not baked, as bakeSize 0 asks, so the file lacks what these materials work out"));
}

// Runs the editor's exporter for Asset into File, inside the project already checked, and answers.
void ExportAndReply(UEngineWireSubsystem* Bridge, const FString& RequestId, TSharedPtr<FMcpBridgeWebSocket> Socket,
                    UObject* Asset, const FString& Format, const FString& File, const TOptional<int32>& BakeSize = {})
{
    const FString Folder = FPaths::GetPath(File);
    IFileManager::Get().MakeDirectory(*Folder, true);

    UAssetExportTask* Task = NewObject<UAssetExportTask>();
    FGCObjectScopeGuard TaskGuard(Task);
    Task->Object = Asset;
    Task->Filename = File;
    Task->bSelected = false;
    Task->bReplaceIdentical = true;
    Task->bPrompt = false;
    Task->bAutomated = true;
    Task->Options = BakeSize.IsSet() ? McpGltfBaking(BakeSize.GetValue()) : nullptr;
    if (BakeSize.IsSet() && !Task->Options)
    {
        Bridge->SendAutomationError(Socket, RequestId, TEXT("This engine's glTF exporter has no bakeSize: leave it out."), TEXT("FEATURE_UNAVAILABLE"));
        return;
    }

    const TMap<FString, FDateTime> Before = McpFolderFiles(Folder);
    bool bExported = false;
    {
        // The FBX and glTF exporters ask for options in a dialog, and the glTF one opens its message log after a
        // warning, unless the editor runs unattended: this call is unattended.
        TGuardValue<bool> Unattended(GIsAutomationTesting, true);
        bExported = UExporter::RunAssetExportTask(Task);
    }
    const FString Notes = MaterialNotes(*Bridge, BakeSize.IsSet() && BakeSize.GetValue() == 0);

    TSharedPtr<FJsonObject> Result = McpHandlerUtils::CreateResultObject();
    Result->SetStringField(TEXT("assetPath"), Asset->GetPathName());
    Result->SetStringField(TEXT("format"), Format);
    Result->SetStringField(TEXT("path"), File);
    FString Error;
    const bool bFinished = FinishExport(bExported, Format, File, Error);
    const int64 Bytes = bFinished ? IFileManager::Get().FileSize(*File) : 0;
    if (Bytes <= 0)
    {
        const FString Why = !Error.IsEmpty() ? TEXT(": ") + Error : Task->Errors.Num() > 0 ? TEXT(": ") + Task->Errors[0] : FString(TEXT("."));
        Bridge->SendAutomationResponse(Socket, RequestId, false,
            FString::Printf(TEXT("%s was not exported as %s%s"), *Asset->GetName(), *Format, *Why), Result, TEXT("EXPORT_FAILED"));
        return;
    }
    Result->SetNumberField(TEXT("bytes"), static_cast<double>(Bytes));

    // A .gltf keeps its buffers and textures in files beside it, and OBJ writes its UV and collision variants.
    TArray<TSharedPtr<FJsonValue>> Written;
    for (const TPair<FString, FDateTime>& Now : McpFolderFiles(Folder))
    {
        const FDateTime* Was = Before.Find(Now.Key);
        const FString Path = Folder / Now.Key;
        if (Path != File && (!Was || *Was != Now.Value) && Written.Num() < McpMaxListedFiles)
        {
            const TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
            Entry->SetStringField(TEXT("name"), Now.Key);
            Entry->SetNumberField(TEXT("bytes"), static_cast<double>(IFileManager::Get().FileSize(*Path)));
            Written.Add(MakeShared<FJsonValueObject>(Entry));
        }
    }
    if (Written.Num() > 0)
    {
        Result->SetArrayField(TEXT("otherFiles"), Written);
    }
    McpHandlerUtils::MarkNoAssetsChanged(Result);
    Bridge->SendAutomationResponse(Socket, RequestId, true,
        FString::Printf(TEXT("Exported %s to %s (%lld bytes)."), *Asset->GetName(), *File, Bytes) + Notes, Result);
}
} // namespace

bool HandleExportMesh(UEngineWireSubsystem* Bridge, const FString& RequestId,
                      const TSharedPtr<FJsonObject>& Payload, TSharedPtr<FMcpBridgeWebSocket> Socket)
{
    auto Fail = [&](const FString& Message, const TCHAR* Code, const TSharedPtr<FJsonObject>& Details = nullptr)
    {
        Bridge->SendAutomationResponse(Socket, RequestId, false, Message, Details, Code);
        return true;
    };

    FString AssetPath;
    FString Format;
    FString OutputPath;
    Payload->TryGetStringField(TEXT("assetPath"), AssetPath);
    Payload->TryGetStringField(TEXT("format"), Format);
    Payload->TryGetStringField(TEXT("outputPath"), OutputPath);
    const FString SafePath = SanitizeProjectRelativePath(AssetPath);
    if (SafePath.IsEmpty())
    {
        return Fail(McpPathRefusalMessage(TEXT("assetPath"), AssetPath), TEXT("SECURITY_VIOLATION"));
    }
    UObject* Asset = McpLoadAsset(SafePath);
    if (!Asset)
    {
        return Fail(FString::Printf(TEXT("assetPath '%s' does not load."), *AssetPath), TEXT("NOT_FOUND"));
    }

    // The file's extension picks the exporter; an outputPath without one is a folder.
    const FString PathExtension = FPaths::GetExtension(OutputPath).ToLower();
    Format = Format.ToLower();
    if (Format.IsEmpty())
    {
        Format = PathExtension.IsEmpty() ? TEXT("glb") : PathExtension;
    }
    if (Format != TEXT("glb") && Format != TEXT("gltf") && Format != TEXT("fbx") && Format != TEXT("obj"))
    {
        return Fail(FString::Printf(TEXT("format '%s' is not glb, gltf, fbx or obj."), *Format), TEXT("INVALID_ARGUMENT"));
    }
    if (!PathExtension.IsEmpty() && PathExtension != Format)
    {
        return Fail(FString::Printf(TEXT("outputPath ends in .%s but format is %s."), *PathExtension, *Format),
                    TEXT("INVALID_ARGUMENT"));
    }
    TOptional<int32> BakeSize;
    double Pixels = 0.0;
    if (Payload->TryGetNumberField(TEXT("bakeSize"), Pixels))
    {
        BakeSize = static_cast<int32>(FMath::Clamp(Pixels, 0.0, 4096.0));
        if (Format != TEXT("glb") && Format != TEXT("gltf"))
        {
            return Fail(FString::Printf(TEXT("bakeSize is for glb and gltf: no texture is baked for %s."), *Format), TEXT("INVALID_ARGUMENT"));
        }
    }
#if MCP_HAS_FBX_SKELETAL_EXPORT_RENDERS
    // The FBX exporter reads a skeletal mesh (or an animation's preview mesh) through a temporary mesh component's
    // CPU skinning, which has no render data in an editor that cannot render (-nullrhi): the engine asserted and
    // took the editor down.
    if (Format == TEXT("fbx") && (Asset->IsA<USkeletalMesh>() || Asset->IsA<UAnimSequence>()) && !FApp::CanEverRender())
    {
        return Fail(FString::Printf(TEXT("%s was not exported: this editor does not render (it was started with -nullrhi), and "
            "the FBX exporter needs rendering for a skinned mesh. Export it as glb or gltf, or from an editor that renders."),
            *Asset->GetName()), TEXT("RENDERING_UNAVAILABLE"));
    }
#endif
    const FString FileName = Asset->GetName() + TEXT(".") + Format;
    const FString Requested = OutputPath.IsEmpty() ? FString(TEXT("Saved/Exports")) / FileName
                            : PathExtension.IsEmpty() ? OutputPath / FileName
                                                      : OutputPath;
    FString File;
    FString PathError;
    if (!McpResolveProjectFilePath(Requested, File, PathError))
    {
        PathError.RemoveFromStart(TEXT("SECURITY_VIOLATION: "));
        return Fail(FString::Printf(TEXT("outputPath '%s' must stay inside the project: %s."), *Requested, *PathError),
                    TEXT("SECURITY_VIOLATION"));
    }

    // glTF bakes materials, and the baker ticks the core ticker while it waits for mips: inside this request's own
    // ticker callback that nested tick asserted and took the editor down. It runs outside the ticker instead.
    if (Format == TEXT("glb") || Format == TEXT("gltf"))
    {
        const TWeakObjectPtr<UObject> Weak(Asset);
        Bridge->RunOutsideTicker(RequestId, TEXT("manage_asset export_mesh"), [Bridge, RequestId, Socket, Weak, Format, File, BakeSize]() {
            if (UObject* Live = Weak.Get())
            {
                ExportAndReply(Bridge, RequestId, Socket, Live, Format, File, BakeSize);
                return;
            }
            Bridge->SendAutomationError(Socket, RequestId, TEXT("The asset was unloaded before its export ran."),
                                        TEXT("EXPORT_FAILED"));
        });
        return true;
    }
    ExportAndReply(Bridge, RequestId, Socket, Asset, Format, File);
    return true;
}
} // namespace McpMeshExport
