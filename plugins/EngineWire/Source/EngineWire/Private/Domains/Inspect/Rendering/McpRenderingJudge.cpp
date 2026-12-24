// Copyright (c) 2025 EngineWire Contributors
//
// audit_rendering (McpRenderingAudit.h): what the readers found, judged by rule set rendering, and the findings
// rendered.

#include "Domains/Inspect/Rendering/McpRenderingAudit.h"

#include "Foundation/Datalog/McpRuleSets.h"

namespace McpRenderingAudit
{
namespace
{
FFinding Render(const FRead& Read, const FString& Kind, int32 Index, int32 K, const TMap<int32, FIntPoint>& Permutations)
{
    if (Kind == TEXT("lumen_no_distance_fields"))
    {
        return {TEXT("lumen"), Kind, TEXT("project"),
                TEXT("Lumen traces mesh distance fields in software, and r.GenerateMeshDistanceFields is off: turn on Generate Mesh Distance Fields (or hardware ray tracing) or Lumen lights from the screen alone")};
    }
    if (Kind == TEXT("static_lighting_with_lumen"))
    {
        return {TEXT("lumen"), Kind, TEXT("project"), TEXT("static lighting is allowed beside Lumen: every material compiles lightmap permutations Lumen never uses"), false};
    }
    if (Kind == TEXT("mesh_without_distance_field"))
    {
        return {TEXT("lumen"), Kind, Read.LumenMeshes[K],
                TEXT("built without a distance field, so software Lumen cannot trace it: it neither bounces light nor shows in reflections off screen")};
    }
    if (Kind == TEXT("pso_hitches"))
    {
        return {TEXT("pso"), Kind, TEXT("project"), Read.Precaching == INDEX_NONE
            ? TEXT("this engine has no PSO precaching and the project bundles no pipeline cache under Build/: every first draw of a material compiles its pipeline and hitches")
            : TEXT("PSO precaching is off (r.PSOPrecaching) and the project bundles no pipeline cache under Build/: every first draw of a material compiles its pipeline and hitches")};
    }
    if (Kind == TEXT("pipeline_cache_off"))
    {
        return {TEXT("pso"), Kind, TEXT("project"), TEXT("a pipeline cache is bundled but r.ShaderPipelineCache.Enabled is 0, so it is never used")};
    }
    if (Kind == TEXT("pipeline_cache_ignored"))
    {
        static const TCHAR* const Rhis[] = {TEXT("Vulkan"), TEXT("OpenGL"), TEXT("Metal")};
        TArray<FString> On;
        for (const TPair<FString, int32>& Ship : Read.Ships) if (Ship.Value == K) On.AddUnique(Ship.Key);
        return {TEXT("pso"), Kind, Rhis[K],
                FString::Printf(TEXT("a pipeline cache is bundled, but %s (%s) drops it while PSO precaching is on: set %s=1 under [SystemSettings] to use both"),
                                Rhis[K], *FString::Join(On, TEXT(", ")), BothCaches[K])};
    }
    if (Kind == TEXT("nanite_candidate"))
    {
        return {TEXT("nanite"), Kind, Read.Meshes[Index],
                FString::Printf(TEXT("%lld triangles at its first LOD and not Nanite: Nanite would draw it at the detail the screen shows"), Read.Triangles[Index]), false};
    }
    if (Kind == TEXT("nanite_translucent"))
    {
        return {TEXT("nanite"), Kind, Read.Meshes[Index], FString::Printf(TEXT("slot %d uses translucent %s, which Nanite does not draw"), K, *Read.UndrawnMaterial.FindRef({Index, K}))};
    }
    if (Kind == TEXT("nanite_programmable"))
    {
        const bool bMasked = Read.MaskedSlots.Contains({Index, K});
        return {TEXT("nanite"), Kind, Read.Meshes[Index], FString::Printf(TEXT("slot %d's %s is %s: Nanite rasterizes it on its slower programmable path"), K,
                                                                          *Read.SlowMaterial.FindRef({Index, K}), bMasked ? TEXT("masked") : TEXT("moved by world position offset")), false};
    }
    if (Kind == TEXT("shader_over_budget"))
    {
        const FIntVector& Stats = Read.MaterialStats[Index];
        return {TEXT("shader_complexity"), Kind, Read.Materials[Index],
                FString::Printf(TEXT("%d pixel shader instructions (budget %d), %d samplers"), Stats.X, Read.MaxInstructions, Stats.Z)};
    }
    const FIntPoint Counts = Permutations.FindRef(Index);
    return {TEXT("permutations"), Kind, Read.Parents[Index],
            FString::Printf(TEXT("its instances hold %d static switch combinations over %d usage flag(s): about %d shader maps (budget %d)"),
                            Counts.X, Read.ParentFlags[Index], Counts.Y, Read.MaxPermutations)};
}
} // namespace

TArray<FFinding> Judge(const FRead& Read, const TSharedPtr<FJsonObject>& Facts, FString* OutError)
{
    TArray<FFinding> Out;
    McpDatalog::FEngine Rules;
    FString Error;
    if (!McpRuleSets::Run(TEXT("rendering"), Read.Facts, Rules, Error))
    {
        if (OutError)
        {
            *OutError = Error;
        }
        return Out;
    }
    TMap<int32, FIntPoint> Permutations;
    TArray<TSharedPtr<FJsonValue>> Parents;
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("permutations")))
    {
        const int32 J = int32(Row[0].Int), Statics = int32(Row[1].Int), Maps = int32(Row[2].Int);
        Permutations.Add(J, FIntPoint(Statics, Maps));
        TSharedPtr<FJsonObject> Parent = MakeShared<FJsonObject>();
        Parent->SetStringField(TEXT("material"), Read.Parents[J]);
        Parent->SetNumberField(TEXT("staticPermutations"), Statics);
        Parent->SetNumberField(TEXT("usageFlags"), Read.ParentFlags[J]);
        Parent->SetNumberField(TEXT("shaderMapsEstimate"), Maps);
        Parents.Add(MakeShared<FJsonValueObject>(Parent));
    }
    if (Facts->HasField(TEXT("parents")))
    {
        Facts->SetArrayField(TEXT("parents"), Parents);
    }
    for (const TArray<McpDatalog::FValue>& Row : McpRuleSets::Sorted(Rules, TEXT("finding")))
    {
        Out.Add(Render(Read, Row[3].Text, int32(Row[1].Int), int32(Row[2].Int), Permutations));
    }
    return Out;
}
} // namespace McpRenderingAudit
