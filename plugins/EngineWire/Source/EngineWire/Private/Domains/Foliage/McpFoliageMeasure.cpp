// Copyright (c) 2025 EngineWire Contributors
//
// The level's foliage as the budget audits count it (McpFoliageMeasure.h).

#include "Domains/Foliage/McpFoliageMeasure.h"

#include "Domains/Foliage/McpFoliagePrivate.h"

namespace McpVegetation
{
void MeasureFoliage(UWorld* World, int64& OutInstances, double& OutFarthestCullCm, int32& OutNeverCulled)
{
    OutInstances = 0;
    OutFarthestCullCm = 0.0;
    OutNeverCulled = 0;
    TSet<const UFoliageType*> Seen;
    for (AInstancedFoliageActor* IFA : McpFoliageHandlers::AllFoliageActors(World))
    {
        IFA->ForEachFoliageInfo([&](UFoliageType* Type, FFoliageInfo& Info) {
            OutInstances += Info.Instances.Num();
            if (Type && Info.Instances.Num() > 0 && !Seen.Contains(Type))
            {
                Seen.Add(Type);
                // A cull distance of 0 is none: the type draws as far as the camera sees.
                OutNeverCulled += Type->CullDistance.Max <= 0 ? 1 : 0;
                OutFarthestCullCm = FMath::Max(OutFarthestCullCm, static_cast<double>(Type->CullDistance.Max));
            }
            return true;
        });
    }
}
} // namespace McpVegetation
