#include "Domains/Landscape/McpLandscapeShared.h"
#include "Foundation/BridgeHelpers/Security/McpProjectFileWrite.h"
#include "Foundation/BridgeHelpers/Security/McpProjectPaths.h"
#include "Foundation/HandlerUtils/McpHandlerUtils.h"

#include "Dom/JsonObject.h"
#include "Landscape.h"
#include "LandscapeEdit.h"
#include "LandscapeInfo.h"
#include "Misc/FileHelper.h"

namespace McpLandscapeHandlers {
namespace {

bool McpGetLandscapeExtentForEnvironmentAction(ALandscape *Landscape, int32 &OutMinX, int32 &OutMinY, int32 &OutMaxX, int32 &OutMaxY)
{
    ULandscapeInfo *LandscapeInfo = Landscape ? Landscape->GetLandscapeInfo() : nullptr;
    return LandscapeInfo && LandscapeInfo->GetLandscapeExtent(OutMinX, OutMinY, OutMaxX, OutMaxY);
}
} // namespace

void McpApplyHeightmapRegionFromPayload(const TSharedPtr<FJsonObject> &Payload,
                                               const int32 FullMinX, const int32 FullMinY,
                                               const int32 FullMaxX, const int32 FullMaxY,
                                               int32 &OutMinX, int32 &OutMinY,
                                               int32 &OutMaxX, int32 &OutMaxY)
{
    OutMinX = FullMinX;
    OutMinY = FullMinY;
    OutMaxX = FullMaxX;
    OutMaxY = FullMaxY;

    const TSharedPtr<FJsonObject> *RegionObj = nullptr;
    if (Payload->TryGetObjectField(TEXT("region"), RegionObj) && RegionObj && RegionObj->IsValid())
    {
        (*RegionObj)->TryGetNumberField(TEXT("minX"), OutMinX);
        (*RegionObj)->TryGetNumberField(TEXT("minY"), OutMinY);
        (*RegionObj)->TryGetNumberField(TEXT("maxX"), OutMaxX);
        (*RegionObj)->TryGetNumberField(TEXT("maxY"), OutMaxY);
    }
    else
    {
        Payload->TryGetNumberField(TEXT("minX"), OutMinX);
        Payload->TryGetNumberField(TEXT("minY"), OutMinY);
        Payload->TryGetNumberField(TEXT("maxX"), OutMaxX);
        Payload->TryGetNumberField(TEXT("maxY"), OutMaxY);
    }

    OutMinX = FMath::Clamp(OutMinX, FullMinX, FullMaxX);
    OutMinY = FMath::Clamp(OutMinY, FullMinY, FullMaxY);
    OutMaxX = FMath::Clamp(OutMaxX, FullMinX, FullMaxX);
    OutMaxY = FMath::Clamp(OutMaxY, FullMinY, FullMaxY);
}

bool McpExportLandscapeHeightmap(const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FJsonObject> Resp,
                                        FString &OutMessage, FString &OutErrorCode)
{
    FString Ambiguous;
    ALandscape *Landscape = McpFindLandscape(Payload, &Ambiguous);
    if (!Landscape)
    {
        OutMessage = Ambiguous.IsEmpty() ? FString(TEXT("Landscape not found for export_heightmap")) : Ambiguous;
        OutErrorCode = Ambiguous.IsEmpty() ? TEXT("LANDSCAPE_NOT_FOUND") : TEXT("LANDSCAPE_AMBIGUOUS");
        return false;
    }

    FString OutputPath = McpGetFirstStringField(Payload, {TEXT("outputPath"), TEXT("path")});
    if (OutputPath.IsEmpty())
    {
        OutMessage = TEXT("outputPath required for export_heightmap");
        OutErrorCode = TEXT("INVALID_ARGUMENT");
        return false;
    }

    FString AbsolutePath;
    FString SafePath;
    FString PathError;
    if (!McpResolveProjectFilePath(OutputPath, AbsolutePath, SafePath, PathError))
    {
        OutMessage = PathError;
        OutErrorCode = TEXT("SECURITY_VIOLATION");
        return false;
    }

    ULandscapeInfo *LandscapeInfo = Landscape->GetLandscapeInfo();
    int32 FullMinX = 0, FullMinY = 0, FullMaxX = 0, FullMaxY = 0;
    if (!McpGetLandscapeExtentForEnvironmentAction(Landscape, FullMinX, FullMinY, FullMaxX, FullMaxY))
    {
        OutMessage = TEXT("Failed to read landscape extent");
        OutErrorCode = TEXT("INVALID_LANDSCAPE");
        return false;
    }

    int32 MinX = FullMinX;
    int32 MinY = FullMinY;
    int32 MaxX = FullMaxX;
    int32 MaxY = FullMaxY;
    McpApplyHeightmapRegionFromPayload(Payload, FullMinX, FullMinY, FullMaxX, FullMaxY, MinX, MinY, MaxX, MaxY);

    if (MinX > MaxX || MinY > MaxY)
    {
        OutMessage = FString::Printf(TEXT("Invalid heightmap export region: min (%d, %d) must not exceed max (%d, %d)"),
                                     MinX, MinY, MaxX, MaxY);
        OutErrorCode = TEXT("INVALID_REGION");
        return false;
    }

    const int32 SizeX = MaxX - MinX + 1;
    const int32 SizeY = MaxY - MinY + 1;
    if (static_cast<int64>(SizeX) * SizeY > MAX_int32 / 2) // the file's bytes are counted in 32 bits
    {
        OutMessage = FString::Printf(TEXT("%dx%d heights are too many for one file; export the landscape a region at a time"), SizeX, SizeY);
        OutErrorCode = TEXT("INVALID_REGION");
        return false;
    }
    TArray<uint16> Heights;
    Heights.SetNumZeroed(SizeX * SizeY);
    FLandscapeEditDataInterface LandscapeEdit(LandscapeInfo, false);
    LandscapeEdit.GetHeightData(MinX, MinY, MaxX, MaxY, Heights.GetData(), 0);

    TArray<uint8> Bytes;
    Bytes.SetNumUninitialized(Heights.Num() * sizeof(uint16));
    FMemory::Memcpy(Bytes.GetData(), Heights.GetData(), Bytes.Num());
    if (!McpWriteProjectFile(AbsolutePath, Bytes, OutMessage))
    {
        OutErrorCode = TEXT("WRITE_FAILED");
        return false;
    }

    Resp->SetStringField(TEXT("landscapeName"), Landscape->GetActorLabel());
    Resp->SetStringField(TEXT("outputPath"), SafePath);
    Resp->SetNumberField(TEXT("width"), SizeX);
    Resp->SetNumberField(TEXT("height"), SizeY);
    Resp->SetNumberField(TEXT("sampleCount"), Heights.Num());
    // An export only reads the landscape: naming the actor listed it as changed. What changed is the file.
    Resp->SetArrayField(TEXT("modifiedPaths"), TArray<TSharedPtr<FJsonValue>>{MakeShared<FJsonValueString>(SafePath)});
    OutMessage = TEXT("Landscape heightmap exported");
    return true;
}
bool McpImportLandscapeHeightmap(const TSharedPtr<FJsonObject> &Payload, TSharedPtr<FJsonObject> Resp,
                                        FString &OutMessage, FString &OutErrorCode)
{
    FString Ambiguous;
    ALandscape *Landscape = McpFindLandscape(Payload, &Ambiguous);
    if (!Landscape)
    {
        OutMessage = Ambiguous.IsEmpty() ? FString(TEXT("Landscape not found for import_heightmap")) : Ambiguous;
        OutErrorCode = Ambiguous.IsEmpty() ? TEXT("LANDSCAPE_NOT_FOUND") : TEXT("LANDSCAPE_AMBIGUOUS");
        return false;
    }

    FString HeightmapPath;
    if (!Payload->TryGetStringField(TEXT("heightmapPath"), HeightmapPath) || HeightmapPath.IsEmpty())
    {
        OutMessage = TEXT("heightmapPath is required: a raw 16-bit heightmap file, project-relative (Saved/Heightmaps/terrain.raw)");
        OutErrorCode = TEXT("INVALID_ARGUMENT");
        return false;
    }

    FString AbsolutePath;
    FString SafePath;
    FString PathError;
    if (!McpResolveProjectFilePath(HeightmapPath, AbsolutePath, SafePath, PathError))
    {
        OutMessage = PathError;
        OutErrorCode = TEXT("SECURITY_VIOLATION");
        return false;
    }

    TArray<uint8> Bytes;
    if (!FFileHelper::LoadFileToArray(Bytes, *AbsolutePath) || Bytes.Num() < 2 || Bytes.Num() % 2 != 0)
    {
        OutMessage = TEXT("heightmapPath must point to a readable raw 16-bit heightmap file");
        OutErrorCode = TEXT("LOAD_FAILED");
        return false;
    }

    ULandscapeInfo *LandscapeInfo = Landscape->GetLandscapeInfo();
    int32 FullMinX = 0, FullMinY = 0, FullMaxX = 0, FullMaxY = 0;
    if (!McpGetLandscapeExtentForEnvironmentAction(Landscape, FullMinX, FullMinY, FullMaxX, FullMaxY))
    {
        OutMessage = TEXT("Failed to read landscape extent");
        OutErrorCode = TEXT("INVALID_LANDSCAPE");
        return false;
    }

    int32 MinX = FullMinX;
    int32 MinY = FullMinY;
    int32 MaxX = FullMaxX;
    int32 MaxY = FullMaxY;
    McpApplyHeightmapRegionFromPayload(Payload, FullMinX, FullMinY, FullMaxX, FullMaxY, MinX, MinY, MaxX, MaxY);

    if (MinX > MaxX || MinY > MaxY)
    {
        OutMessage = FString::Printf(TEXT("Invalid heightmap import region: min (%d, %d) must not exceed max (%d, %d)"),
                                     MinX, MinY, MaxX, MaxY);
        OutErrorCode = TEXT("INVALID_REGION");
        return false;
    }

    const int32 SizeX = MaxX - MinX + 1;
    const int32 SizeY = MaxY - MinY + 1;
    const int64 SampleCount64 = static_cast<int64>(SizeX) * static_cast<int64>(SizeY);
    if (SampleCount64 <= 0 || SampleCount64 > MAX_int32)
    {
        OutMessage = TEXT("Invalid heightmap import region size");
        OutErrorCode = TEXT("INVALID_REGION");
        return false;
    }

    const int32 SampleCount = static_cast<int32>(SampleCount64);
    // A file of another width would be laid row over row askew, too long as much as too short.
    if (Bytes.Num() / static_cast<int32>(sizeof(uint16)) != SampleCount)
    {
        OutMessage = FString::Printf(TEXT("The heightmap file has %d samples but the landscape region takes exactly %d (%d x %d, row by row); "
                                          "name the region it was made for, or make it that size"),
                                     Bytes.Num() / static_cast<int32>(sizeof(uint16)), SampleCount, SizeX, SizeY);
        OutErrorCode = TEXT("INVALID_ARGUMENT");
        return false;
    }

    TArray<uint16> Heights;
    Heights.SetNumUninitialized(SampleCount);
    FMemory::Memcpy(Heights.GetData(), Bytes.GetData(), SampleCount * sizeof(uint16));

    bool bUpdateNormals = false;
    Payload->TryGetBoolField(TEXT("updateNormals"), bUpdateNormals);
    bool bSkipFlush = false;
    Payload->TryGetBoolField(TEXT("skipFlush"), bSkipFlush);

    // Without a layer and the upload (false), the import never drew or collided and the next layer merge undid it.
    const McpLandscapeHandlers::FMcpLandscapeEditScope Edit(Landscape, TEXT("Import Landscape Heightmap"), bSkipFlush);
    FLandscapeEditDataInterface LandscapeEdit(LandscapeInfo);
    LandscapeEdit.SetHeightData(MinX, MinY, MaxX, MaxY, Heights.GetData(), SizeX, bUpdateNormals);
    if (!bSkipFlush)
    {
        LandscapeEdit.Flush();
    }
    Landscape->MarkPackageDirty();

    Resp->SetStringField(TEXT("landscapeName"), Landscape->GetActorLabel());
    Resp->SetStringField(TEXT("heightmapPath"), SafePath);
    Resp->SetNumberField(TEXT("width"), SizeX);
    Resp->SetNumberField(TEXT("height"), SizeY);
    Resp->SetNumberField(TEXT("sampleCount"), SampleCount);
    Resp->SetBoolField(TEXT("flushSkipped"), bSkipFlush);
    Edit.DescribeInto(Resp);
    McpHandlerUtils::AddVerification(Resp, Landscape);
    OutMessage = TEXT("Landscape heightmap imported");
    return true;
}

} // namespace McpLandscapeHandlers
