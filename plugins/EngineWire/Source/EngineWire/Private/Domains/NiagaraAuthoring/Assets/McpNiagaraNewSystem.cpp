#include "Domains/NiagaraAuthoring/Assets/McpNiagaraNewSystem.h"

#include "Core/Compatibility/McpVersionCompatibility.h"
#include "Factories/Factory.h"
#include "Modules/ModuleManager.h"
#include "NiagaraSystem.h"
#include "UObject/Package.h"
#if MCP_HAS_NIAGARA_SYSTEM_FACTORY_NEW
#include "NiagaraSystemFactoryNew.h"
#endif

UNiagaraSystem* McpNewNiagaraSystem(UPackage& Package, FName Name)
{
    // RF_Transactional as the asset factory gives it: without it undo skipped the system and every Niagara stack read
    // reported "Object is not transctional, undo won't work for it!".
    const EObjectFlags Flags = RF_Public | RF_Standalone | RF_Transactional;
    FModuleManager::Get().LoadModule(TEXT("NiagaraEditor"));
#if MCP_HAS_NIAGARA_SYSTEM_FACTORY_NEW
    UNiagaraSystem* System = NewObject<UNiagaraSystem>(&Package, Name, Flags);
    UNiagaraSystemFactoryNew::InitializeSystem(System, true);
    // The factory compiles a new system; built without it, it was saved with no compiled scripts.
    McpCompileNiagaraSystem(*System);
    return System;
#else
    // InitializeSystem is not exported here: the factory's virtual FactoryCreateNew runs it inside NiagaraEditor and
    // requests the compile itself, which is waited for here.
    UClass* FactoryClass = FindObject<UClass>(nullptr, TEXT("/Script/NiagaraEditor.NiagaraSystemFactoryNew"));
    UFactory* Factory = FactoryClass ? NewObject<UFactory>(GetTransientPackage(), FactoryClass) : nullptr;
    UNiagaraSystem* System = Factory ? Cast<UNiagaraSystem>(Factory->FactoryCreateNew(UNiagaraSystem::StaticClass(), &Package, Name, Flags, nullptr, GWarn))
                                     : nullptr;
    if (System)
    {
        System->WaitForCompilationComplete(false, false);
    }
    return System;
#endif
}
