#pragma once

#include "CoreMinimal.h"
#include "Engine/Blueprint.h"
#include "Factories/BlueprintFactory.h"
#include "Runtime/Launch/Resources/Version.h"
#include "UObject/Package.h"

// A new Blueprint of ParentClass named Name in Package, made by the editor's Blueprint factory as the Content Browser
// makes one, or null when the factory refuses. Type Interface makes a Blueprint Interface where the factory takes a type
// (5.1 on); 5.0's factory makes a normal Blueprint, so a caller that needs the type also sets it on the result. Nothing
// is registered, dirtied, compiled or saved here: each caller does what its action promises. The caller makes the
// package and refuses an asset already at the path first: a create over an existing Blueprint asserts in the engine,
// and CreatePackage hands an unloaded package back empty.
inline UBlueprint* McpNewBlueprint(UPackage* Package, const FName Name, UClass* ParentClass,
                                   const EBlueprintType Type = BPTYPE_Normal)
{
    UBlueprintFactory* Factory = NewObject<UBlueprintFactory>();
    Factory->ParentClass = ParentClass;
#if MCP_HAS_BLUEPRINT_FACTORY_TYPE
    Factory->BlueprintType = Type;
#else
    (void)Type;
#endif
    return Cast<UBlueprint>(
        Factory->FactoryCreateNew(UBlueprint::StaticClass(), Package, Name, RF_Public | RF_Standalone | RF_Transactional, nullptr, GWarn));
}

// A Blueprint made only for a check is let go here, never marked as garbage: its class can outlive it (an undo step, a
// pin or a variable of its type), and the collector, marking with several threads, then empties that class's
// ClassGeneratedBy. UE 5.8 went down reading that slot at the start of the next Play. Up to date, so Play passes it over.
inline void McpLetGoBlueprint(UBlueprint* Blueprint)
{
    if (Blueprint)
    {
        Blueprint->ClearFlags(RF_Public | RF_Standalone);
        Blueprint->Status = BS_UpToDate;
    }
}
