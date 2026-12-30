#include "Domains/NiagaraAuthoring/McpNiagaraContext.h"

namespace McpNiagaraAuthoringHandlers
{
// A script can still load by name after an undo, but its source can be gone. Niagara's traversal cache
// uses CastChecked on GetSource for the selected version when preparing rapid iteration parameters.
// Check before inserting anything: save:false also compiles, and undo cannot recover from a fatal cast.
namespace ScriptSources
{
struct FCheck
{
    TSet<UNiagaraGraph*> Seen;
    TArray<UNiagaraGraph*> Pending;

    bool Add(UNiagaraScriptSourceBase* Base)
    {
        UNiagaraScriptSource* Source = IsValid(Base) ? Cast<UNiagaraScriptSource>(Base) : nullptr;
        UNiagaraGraph* Graph = Source ? Source->NodeGraph : nullptr;
        if (!IsValid(Graph)) return false;
        if (!Seen.Contains(Graph))
        {
            Seen.Add(Graph);
            Pending.Add(Graph);
        }
        return true;
    }

    bool Script(UNiagaraScript* Item, const FGuid& Version = FGuid())
    {
        // GetSource itself ensures on a missing version.
        return IsValid(Item) && Item->GetScriptData(Version) && Add(Item->GetSource(Version));
    }

    bool Emitter(MCP_NIAGARA_EMITTER_DATA_TYPE* Data)
    {
        if (!Data || !Add(Data->GraphSource)) return false;
        TArray<UNiagaraScript*> Scripts;
        Data->GetScripts(Scripts, false);
        for (UNiagaraScript* Item : Scripts)
        {
            if (!Script(Item)) return false;
        }
        return true;
    }

    bool Calls()
    {
        while (Pending.Num())
        {
            UNiagaraGraph* Graph = Pending.Pop();
            for (UEdGraphNode* Node : Graph->Nodes)
            {
                const UNiagaraNodeFunctionCall* Call = Cast<UNiagaraNodeFunctionCall>(Node);
                // Native signatures and Custom HLSL nodes need no separate script asset.
                if (Call && Call->FunctionScript && !Script(Call->FunctionScript, Call->SelectedScriptVersion)) return false;
            }
        }
        return true;
    }
};
}

bool HasScriptSource(UNiagaraScript* Script)
{
    ScriptSources::FCheck Check;
    return Check.Script(Script) && Check.Calls();
}

bool HasEmitterSources(MCP_NIAGARA_EMITTER_DATA_TYPE* Data)
{
    ScriptSources::FCheck Check;
    return Check.Emitter(Data) && Check.Calls();
}

bool HasSystemSources(UNiagaraSystem* System)
{
    ScriptSources::FCheck Check;
    if (!IsValid(System) || !Check.Script(System->GetSystemSpawnScript()) || !Check.Script(System->GetSystemUpdateScript())) return false;
    for (FNiagaraEmitterHandle& Handle : MCP_MUTABLE_EMITTER_HANDLES(System))
    {
        // Stateless handles do not have an emitter graph.
        if (MCP_NIAGARA_EMITTER_DATA_TYPE* Data = MCP_GET_EMITTER_DATA(Handle))
        {
            if (!Check.Emitter(Data)) return false;
        }
    }
    return Check.Calls();
}
}
