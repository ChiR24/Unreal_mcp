// McpFinishMaterial.cpp: the finish's shared material and what an instance of it takes over from a plain material (McpFinish.h).
#include "Domains/Finish/McpFinish.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Domains/McpBuiltMaterial.h"
#include "Domains/Perception/McpPerception.h"
#include "Safety/McpSafeOperationsAssetClassification.h"

#include "Engine/Texture.h"
#include "Interfaces/IPluginManager.h"
#include "Materials/Material.h"
#include MCP_MATERIAL_DOMAIN_HEADER
#include "Materials/MaterialExpressionConstant.h"
#include "Materials/MaterialExpressionCustom.h"
#include "Materials/MaterialExpressionScalarParameter.h"
#include "Materials/MaterialExpressionTransformPosition.h"
#include "Materials/MaterialExpressionVectorParameter.h"
#include "Materials/MaterialInstanceConstant.h"
#include "Misc/Crc.h"
#include "Misc/FileHelper.h"
#include "Misc/Paths.h"

namespace McpFinish
{
namespace
{
// Bumped whenever the graph below changes; the shader's own changes show in its text.
constexpr int32 GraphVersion = 1;

// The surface is a file of its own, to be read, checked and tuned as one.
bool ReadShader(FString& OutCode, FString& OutWhy)
{
    const TSharedPtr<IPlugin> Plugin = IPluginManager::Get().FindPlugin(TEXT("EngineWire"));
    const FString File = Plugin.IsValid() ? FPaths::Combine(Plugin->GetBaseDir(), TEXT("Resources"), TEXT("Materials"), TEXT("Finish.hlsl")) : FString();
    if (File.IsEmpty() || !FFileHelper::LoadFileToString(OutCode, *File))
    {
        OutWhy = TEXT("The finish's shader is missing (Resources/Materials/Finish.hlsl of the plugin): install EngineWire again.");
        return false;
    }
    OutCode.ReplaceInline(TEXT("\r"), TEXT(""));
    return true;
}

UMaterialExpression* Add(UMaterial& Material, const TCHAR* Kind, int32 X, int32 Y)
{
    // By its path: not every class of expression is exported from the engine module.
    UClass* Class = StaticLoadClass(UMaterialExpression::StaticClass(), nullptr, *(FString(TEXT("/Script/Engine.MaterialExpression")) + Kind));
    UMaterialExpression* Made = Class ? NewObject<UMaterialExpression>(&Material, Class, NAME_None, RF_Transactional) : nullptr;
    if (Made)
    {
        Made->MaterialExpressionEditorX = X;
        Made->MaterialExpressionEditorY = Y;
        MCP_GET_MATERIAL_EXPRESSIONS(&Material).Add(Made);
    }
    return Made;
}

void BuildGraph(UMaterial& Material, const FString& Code, float Version)
{
    Material.MaterialDomain = MD_Surface;
    Material.BlendMode = BLEND_Opaque;
    Material.SetShadingModel(MSM_DefaultLit);
    Material.bTangentSpaceNormal = false; // the shader bends the world normal
#if MCP_HAS_MATERIAL_INSTANCE_USAGE_FLAGS
    Material.SetUsageByFlag(MATUSAGE_Nanite, true);
    Material.SetUsageByFlag(MATUSAGE_InstancedStaticMeshes, true);
#else
    Material.bUsedWithNanite = true; // the engine's setter is private here
    Material.bUsedWithInstancedStaticMeshes = true;
#endif
    UMaterialExpressionCustom* Custom = CastChecked<UMaterialExpressionCustom>(Add(Material, TEXT("Custom"), -300, 0));
    Custom->OutputType = CMOT_Float3;
    Custom->Description = TEXT("EngineWire finish: worn rims, dirt in the cracks, grain, a studio's light");
    Custom->Code = Code;
    Custom->Inputs.Empty();
    int32 Y = -500;
    const auto Input = [Custom, &Y](const TCHAR* Name, UMaterialExpression* From, int32 Pin = 0)
    {
        FCustomInput In;
        In.InputName = FName(Name);
        In.Input.Connect(Pin, From);
        Custom->Inputs.Add(In);
        Y += 90;
    };
    UMaterialExpression* Baked = Add(Material, TEXT("VertexColor"), -700, Y);
    Input(TEXT("Mask"), Baked);
    Input(TEXT("Height"), Baked, 4); // its pins: RGB, R, G, B, A
    // The place in the model's own space, so the grain stays on it when it moves.
    UMaterialExpressionTransformPosition* Place = CastChecked<UMaterialExpressionTransformPosition>(Add(Material, TEXT("TransformPosition"), -700, Y));
    Place->TransformSourceType = TRANSFORMPOSSOURCE_World;
    Place->TransformType = TRANSFORMPOSSOURCE_Local;
    Place->Input.Connect(0, Add(Material, TEXT("WorldPosition"), -950, Y));
    Input(TEXT("Place"), Place);
    Input(TEXT("Normal"), Add(Material, TEXT("VertexNormalWS"), -700, Y));
    Input(TEXT("Eye"), Add(Material, TEXT("CameraVectorWS"), -700, Y));
    UMaterialExpression* Exposure = Add(Material, TEXT("EyeAdaptationInverse"), -700, Y); // the studio's light looks alike by day and by night
    if (!Exposure) // an engine without that node
    {
        Exposure = Add(Material, TEXT("Constant"), -700, Y);
        CastChecked<UMaterialExpressionConstant>(Exposure)->R = 1.0f;
    }
    Input(TEXT("Exposure"), Exposure);
    for (const TCHAR* Name : {TEXT("Color"), TEXT("WearColor"), TEXT("DirtColor"), TEXT("GlowColor")})
    {
        UMaterialExpressionVectorParameter* Vector = CastChecked<UMaterialExpressionVectorParameter>(Add(Material, TEXT("VectorParameter"), -700, Y));
        Vector->ParameterName = Name;
        Input(Name, Vector);
    }
    for (const TCHAR* Name : {TEXT("Metal"), TEXT("Rough"), TEXT("WearMetal"), TEXT("Wear"), TEXT("Dirt"), TEXT("Grain"), TEXT("GrainScale"), TEXT("Vary"), TEXT("Light")})
    {
        UMaterialExpressionScalarParameter* Scalar = CastChecked<UMaterialExpressionScalarParameter>(Add(Material, TEXT("ScalarParameter"), -700, Y));
        Scalar->ParameterName = Name;
        Input(Name, Scalar);
    }
    UMaterialExpressionScalarParameter* Stamp = CastChecked<UMaterialExpressionScalarParameter>(Add(Material, TEXT("ScalarParameter"), -700, Y));
    Stamp->ParameterName = TEXT("GraphVersion"); // read back by McpBuiltMaterial, drawn into nothing
    Stamp->DefaultValue = Version;

    // The output pins are Outputs, which the engine makes from AdditionalOutputs only in the details panel or on load.
    Custom->Outputs.Reset();
    Custom->bShowOutputNameOnPin = true;
    Custom->Outputs.Add(FExpressionOutput(TEXT("return")));
    for (const TPair<const TCHAR*, ECustomMaterialOutputType>& Each : {TPair<const TCHAR*, ECustomMaterialOutputType>(TEXT("OutMetal"), CMOT_Float1),
             TPair<const TCHAR*, ECustomMaterialOutputType>(TEXT("OutRough"), CMOT_Float1), TPair<const TCHAR*, ECustomMaterialOutputType>(TEXT("OutNormal"), CMOT_Float3),
             TPair<const TCHAR*, ECustomMaterialOutputType>(TEXT("OutOpen"), CMOT_Float1), TPair<const TCHAR*, ECustomMaterialOutputType>(TEXT("OutGlow"), CMOT_Float3)})
    {
        FCustomOutput Out;
        Out.OutputName = Each.Key;
        Out.OutputType = Each.Value;
        Custom->AdditionalOutputs.Add(Out);
        Custom->Outputs.Add(FExpressionOutput(Out.OutputName));
    }
    MCP_GET_MATERIAL_INPUT(&Material, BaseColor).Connect(0, Custom);
    MCP_GET_MATERIAL_INPUT(&Material, Metallic).Connect(1, Custom);
    MCP_GET_MATERIAL_INPUT(&Material, Roughness).Connect(2, Custom);
    MCP_GET_MATERIAL_INPUT(&Material, Normal).Connect(3, Custom);
    MCP_GET_MATERIAL_INPUT(&Material, AmbientOcclusion).Connect(4, Custom);
    MCP_GET_MATERIAL_INPUT(&Material, EmissiveColor).Connect(5, Custom);
}

// Whether a parameter called Name is Word, or opens with it where that says enough (BaseColorFactor, not ColorOfTheSky) and is no setting of
// its texture (BaseColorTexture_OffsetScale).
bool Named(const FString& Name, const TCHAR* Word)
{
    const FString Plain = Name.Replace(TEXT(" "), TEXT(""));
    return Plain.Equals(Word, ESearchCase::IgnoreCase) ||
        (FCString::Strlen(Word) > 5 && Plain.StartsWith(Word) && !Plain.Contains(TEXT("Texture")) && !Plain.Contains(TEXT("Map")));
}

bool NamedColor(const UMaterialInterface& Material, std::initializer_list<const TCHAR*> Words, FLinearColor& Out)
{
    TArray<FMaterialParameterInfo> Infos;
    TArray<FGuid> Ids;
    Material.GetAllVectorParameterInfo(Infos, Ids);
    for (const TCHAR* Word : Words)
    {
        for (const FMaterialParameterInfo& Info : Infos)
        {
            if (Named(Info.Name.ToString(), Word))
            {
                return Material.GetVectorParameterValue(Info, Out);
            }
        }
    }
    return false;
}

bool NamedNumber(const UMaterialInterface& Material, const TCHAR* Word, float& Out)
{
    TArray<FMaterialParameterInfo> Infos;
    TArray<FGuid> Ids;
    Material.GetAllScalarParameterInfo(Infos, Ids);
    const FMaterialParameterInfo* Found = Infos.FindByPredicate([Word](const FMaterialParameterInfo& Info) { return Named(Info.Name.ToString(), Word); });
    return Found && Material.GetScalarParameterValue(*Found, Out);
}

// What paint of Color is worn to and metal rubbed to: its own hue, bright and pale. Fitted, as the dirt is, to 416 surfaces of a game that
// were tuned by eye.
FLinearColor Worn(const FLinearColor& Color, bool bMetal)
{
    const float Most = FMath::Max3(Color.R, Color.G, Color.B);
    const FLinearColor Hue = Most > 0.001f ? Color * (1.0f / Most) : FLinearColor::White;
    return FMath::Lerp(Hue, FLinearColor::White, 0.45f) * (0.35f + 0.65f * FMath::Min(1.0f, Most / (bMetal ? 0.35f : 0.7f)));
}
} // namespace

UMaterial* SharedMaterial(FString& OutWhy)
{
    FString Code;
    if (!ReadShader(Code, OutWhy))
    {
        return nullptr;
    }
    const float Version = float(FCrc::StrCrc32(*Code, GraphVersion) & 0xFFFFFF); // as many bits as a float keeps
    return McpBuiltMaterial::Get(TEXT("/Game/EngineWire/Finish"), TEXT("M_Finish"), Version, [&Code, Version](UMaterial& Material) { BuildGraph(Material, Code, Version); }, OutWhy);
}

FString ReadLook(UMaterialInterface& Material, FLook& Out)
{
    UMaterial* Base = Material.GetMaterial();
    if (!Base || Base->MaterialDomain != MD_Surface || Material.GetBlendMode() != BLEND_Opaque || Base->GetShadingModels().HasOnlyShadingModel(MSM_Unlit))
    {
        return TEXT("it is no opaque, lit surface");
    }
    if (MCP_GET_MATERIAL_INPUT(Base, WorldPositionOffset).IsConnected())
    {
        return TEXT("it moves its vertices, as in the wind, and would stand still");
    }
    // What the compiled shader samples. Right after an import there is none yet: then what the material and its parents name.
    TArray<UTexture*> Textures = McpPerception::UsedTexturesOf(&Material);
    if (Textures.Num() == 0)
    {
        for (UObject* Each : Base->GetReferencedTextures())
        {
            Textures.Add(Cast<UTexture>(Each));
        }
        for (const UMaterialInstance* Each = Cast<UMaterialInstance>(&Material); Each; Each = Cast<UMaterialInstance>(Each->Parent))
        {
            for (const FTextureParameterValue& Value : Each->TextureParameterValues)
            {
                Textures.Add(Value.ParameterValue);
            }
        }
    }
    for (const UTexture* Texture : Textures)
    {
        // An importer's material samples white textures of the engine's where the file has none.
        if (Texture && !McpSafeOperations::IsEngineContentPackage(Texture->GetOutermost()->GetName()))
        {
            return FString::Printf(TEXT("its look comes from textures (%s)"), *Texture->GetName());
        }
    }
    // The graph says it plainly, or, where an importer's material works in a function of its own, the parameters do by their names.
    if (!McpPerception::PlainInput(Material, MCP_GET_MATERIAL_INPUT(Base, BaseColor), Out.Color) &&
        !NamedColor(Material, {TEXT("BaseColor"), TEXT("DiffuseColor"), TEXT("Albedo"), TEXT("Color"), TEXT("Tint")}, Out.Color))
    {
        return TEXT("its graph works its colour out");
    }
    FLinearColor Read;
    if (McpPerception::PlainInput(Material, MCP_GET_MATERIAL_INPUT(Base, Metallic), Read))
    {
        Out.Metal = Read.R;
    }
    else
    {
        NamedNumber(Material, TEXT("Metallic"), Out.Metal);
    }
    if (McpPerception::PlainInput(Material, MCP_GET_MATERIAL_INPUT(Base, Roughness), Read))
    {
        Out.Rough = Read.R;
    }
    else
    {
        NamedNumber(Material, TEXT("Roughness"), Out.Rough);
    }
    const FExpressionInput& Glow = MCP_GET_MATERIAL_INPUT(Base, EmissiveColor);
    if (McpPerception::PlainInput(Material, Glow, Read))
    {
        Out.Glow = Read;
    }
    else if (NamedColor(Material, {TEXT("Emissive"), TEXT("EmissionColor"), TEXT("GlowColor")}, Read))
    {
        // By whatever name it is multiplied: a colour that is white and turned off would shine.
        float Strength = 1.0f;
        for (const TCHAR* Name : {TEXT("EmissiveStrength"), TEXT("Emissive"), TEXT("Emission"), TEXT("GlowStrength"), TEXT("GlowIntensity"), TEXT("Glow")})
        {
            if (NamedNumber(Material, Name, Strength))
            {
                break;
            }
        }
        Out.Glow = Read * Strength;
    }
    else if (Glow.IsConnected())
    {
        return TEXT("its graph works its glow out");
    }
    return FString();
}

void WriteLook(UMaterialInstanceConstant& Instance, const FLook& Look)
{
    const auto Vector = [&Instance](const TCHAR* Name, const FLinearColor& Value) { Instance.SetVectorParameterValueEditorOnly(FMaterialParameterInfo(Name), Value); };
    const auto Scalar = [&Instance](const TCHAR* Name, float Value) { Instance.SetScalarParameterValueEditorOnly(FMaterialParameterInfo(Name), Value); };
    Vector(TEXT("Color"), Look.Color);
    Vector(TEXT("WearColor"), Worn(Look.Color, Look.Metal > 0.5f));
    Vector(TEXT("DirtColor"), Look.Color * 0.27f + FLinearColor(0.01f, 0.008f, 0.007f));
    Vector(TEXT("GlowColor"), Look.Glow);
    Scalar(TEXT("Metal"), Look.Metal);
    Scalar(TEXT("WearMetal"), Look.Metal);
    Scalar(TEXT("Rough"), Look.Rough);
    Scalar(TEXT("Light"), FMath::Pow(1.0f - FMath::Clamp(Look.Rough, 0.0f, 1.0f), 1.6f)); // as strongly as those 416 reflect it: polish much, chalk hardly
}
} // namespace McpFinish
