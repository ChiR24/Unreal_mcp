#include "Domains/AnimationAuthoring/McpAnimSupport.h"

#include "AnimGraphNode_AssetPlayerBase.h"
#include "AnimGraphNode_Base.h"
#include "Core/Compatibility/McpAnimGraphNodeCompat.h"

// What set_anim_graph_node_value needs to find a node and to write one of its settings, beside the other
// Anim Blueprint graph authors.
namespace McpAnimationAuthoring
{
namespace
{
// The prefix NameAnimGraphNode puts before a caller's name, the one the engine's own node names carry
// (AnimGraphNode_TwoWayBlend_0). The Anim Blueprint compiler names the generated class member for each node after the
// node's object name, so a bare caller name (Speed) could clash with a variable of the Blueprint; under the prefix it
// cannot, as the engine's names never do.
const TCHAR* const AnimNodeNamePrefix = TEXT("AnimGraphNode_");

// The AnimGraph and every graph under it: its state machines and their states, where most Sequence Players live.
TArray<UEdGraph*> AnimGraphsOf(UAnimBlueprint* AnimBP)
{
    TArray<UEdGraph*> Graphs;
    if (UEdGraph* AnimGraph = GetAnimGraphFromBlueprint(AnimBP))
    {
        Graphs.Add(AnimGraph);
        AnimGraph->GetAllChildrenGraphs(Graphs);
    }
    return Graphs;
}

// The object name NameAnimGraphNode gives a requested name, and the one lookup compares that name as: trimmed, the
// characters an object name cannot hold made '_', under the prefix. Empty past the engine's FName length (NAME_SIZE
// counts the terminator), which an FName of the name would assert on.
FString AnimNodeObjectName(const FString& Wanted)
{
    FString Safe = Wanted.TrimStartAndEnd();
    for (const TCHAR* Bad = INVALID_OBJECTNAME_CHARACTERS; *Bad; ++Bad)
    {
        Safe.ReplaceCharInline(*Bad, TEXT('_'));
    }
    if (!Safe.IsEmpty() && !Safe.StartsWith(AnimNodeNamePrefix))
    {
        Safe = AnimNodeNamePrefix + Safe;
    }
    return Safe.Len() < NAME_SIZE ? Safe : FString();
}
} // namespace

TSharedPtr<FJsonValue> DescribeAnimGraphNode(const UEdGraphNode* Node)
{
    TSharedPtr<FJsonObject> Entry = MakeShared<FJsonObject>();
    Entry->SetStringField(TEXT("name"), Node->GetName());
    Entry->SetStringField(TEXT("nodeId"), Node->NodeGuid.ToString());
    Entry->SetStringField(TEXT("title"), Node->GetNodeTitle(ENodeTitleType::ListView).ToString());
    Entry->SetStringField(TEXT("class"), Node->GetClass()->GetName());
    if (const UEdGraph* Graph = Node->GetGraph())
    {
        Entry->SetStringField(TEXT("graph"), Graph->GetName());
    }
    return MakeShared<FJsonValueObject>(Entry);
}

TArray<TSharedPtr<FJsonValue>> ListAnimGraphNodes(UAnimBlueprint* AnimBP, const int32 Max)
{
    TArray<TSharedPtr<FJsonValue>> Nodes;
    for (UEdGraph* Graph : AnimGraphsOf(AnimBP))
    {
        for (const UEdGraphNode* Node : Graph->Nodes)
        {
            if (Node && Nodes.Num() < Max)
            {
                Nodes.Add(DescribeAnimGraphNode(Node));
            }
        }
    }
    return Nodes;
}

UEdGraphNode* FindAnimGraphNode(UAnimBlueprint* AnimBP, const FString& Requested, TArray<UEdGraphNode*>& OutAmbiguous)
{
    FGuid Guid;
    const bool bIsGuid = FGuid::Parse(Requested, Guid);
    const FString AsObjectName = AnimNodeObjectName(Requested);
    // What the caller was handed comes before any alias: the nodeId, then the object name. A name is unique in its own
    // graph only (each state can hold an AnimGraphNode_SequencePlayer_0), so one that several nodes have names none.
    TArray<UEdGraphNode*> ByName;
    TArray<UEdGraphNode*> ByGivenName;
    TArray<UEdGraphNode*> ByComment;
    TArray<UEdGraphNode*> ByTitle;
    for (UEdGraph* Graph : AnimGraphsOf(AnimBP))
    {
        for (UEdGraphNode* Node : Graph->Nodes)
        {
            if (!Node)
            {
                continue;
            }
            if (bIsGuid && Node->NodeGuid == Guid)
            {
                return Node;
            }
            if (Node->GetName().Equals(Requested, ESearchCase::IgnoreCase))
            {
                ByName.Add(Node);
            }
            // The name add_blend_node was given, which NameAnimGraphNode keeps under the prefix.
            else if (!AsObjectName.IsEmpty() && Node->GetName().Equals(AsObjectName, ESearchCase::IgnoreCase))
            {
                ByGivenName.Add(Node);
            }
            // A custom name in NodeComment outranks the title, which many nodes share. add_blend_node now names the node
            // object itself (NameAnimGraphNode), so this is for nodes it made before that and for comments set by hand.
            else if (Node->NodeComment.Contains(Requested))
            {
                ByComment.Add(Node);
            }
            else if (Node->GetNodeTitle(ENodeTitleType::ListView).ToString().Contains(Requested))
            {
                ByTitle.Add(Node);
            }
        }
    }
    for (const TArray<UEdGraphNode*>* Candidates : {&ByName, &ByGivenName, &ByComment, &ByTitle})
    {
        if (Candidates->Num() == 1)
        {
            return (*Candidates)[0];
        }
        if (Candidates->Num() > 1)
        {
            OutAmbiguous = *Candidates;
            return nullptr;
        }
    }
    return nullptr;
}

FString NameAnimGraphNode(UEdGraphNode& Node, const FString& Wanted)
{
    const FString Safe = AnimNodeObjectName(Wanted);
    // A name another object in the graph holds stays with it: MakeUniqueObjectName would number it (Blend_0 -> Blend_1)
    // into a name the caller may ask for next, so the node keeps the engine's name, which the reply reports. So does a
    // name too long for an FName.
    UObject* Graph = Node.GetOuter();
    if (!Safe.IsEmpty() && Graph && !FindObject<UObject>(Graph, *Safe))
    {
        Node.Rename(*Safe, nullptr, REN_DontCreateRedirectors | REN_NonTransactional);
    }
    return Node.GetName();
}

FStructProperty* AnimNodeStructProperty(const UEdGraphNode* Node)
{
    const UAnimGraphNode_Base* AnimNode = Cast<UAnimGraphNode_Base>(Node);
    return McpAnimNodeProperty(AnimNode);
}

FProperty* ResolveAnimNodeProperty(UEdGraphNode* Node, const FString& Path, void*& OutContainer, FString& OutMissing)
{
    TArray<FString> Parts;
    Path.ParseIntoArray(Parts, TEXT("."));
    OutContainer = Node;
    const UStruct* Scope = Node->GetClass();
    FProperty* Property = nullptr;
    for (int32 Index = 0; Index < Parts.Num(); ++Index)
    {
        Property = Scope->FindPropertyByName(FName(*Parts[Index]));
        if (!Property && Index == 0)
        {
            // AnimGraph nodes keep their runtime settings (Alpha, BlendTime, Sequence ...) in an embedded FAnimNode_Base
            // struct. Its member name is the node class's choice (`Node` on most, `BlendNode` on a Two Way Blend), so the
            // engine's own finder names it rather than a guess at one.
            if (FStructProperty* NodeStruct = AnimNodeStructProperty(Node))
            {
                OutContainer = NodeStruct->ContainerPtrToValuePtr<void>(Node);
                Scope = NodeStruct->Struct;
                Property = Scope->FindPropertyByName(FName(*Parts[Index]));
            }
        }
        if (!Property)
        {
            OutMissing = Parts[Index];
            return nullptr;
        }
        if (Index + 1 < Parts.Num())
        {
            FStructProperty* Inner = CastField<FStructProperty>(Property);
            if (!Inner)
            {
                OutMissing = Parts[Index + 1];
                return nullptr;
            }
            OutContainer = Inner->ContainerPtrToValuePtr<void>(OutContainer);
            Scope = Inner->Struct;
        }
    }
    return Property;
}

bool IsAnimPlayerAssetProperty(UEdGraphNode* Node, const FProperty* Property)
{
    const FObjectProperty* ObjectProperty = CastField<FObjectProperty>(Property);
    return Cast<UAnimGraphNode_AssetPlayerBase>(Node) && ObjectProperty && ObjectProperty->PropertyClass &&
           ObjectProperty->PropertyClass->IsChildOf(UAnimationAsset::StaticClass());
}

bool SetAnimPlayerAsset(UEdGraphNode* Node, const TSharedPtr<FJsonValue>& Value, FString& OutAssetPath, FString& OutError, FString& OutErrorCode)
{
    UAnimGraphNode_AssetPlayerBase* Player = Cast<UAnimGraphNode_AssetPlayerBase>(Node);
    FString Requested;
    if (!Player || !Value.IsValid() || !Value->TryGetString(Requested) || Requested.IsEmpty())
    {
        OutError = TEXT("value must be the animation asset path (a /Game path) for the asset this node plays.");
        OutErrorCode = TEXT("INVALID_VALUE");
        return false;
    }
    const FString Normalized = NormalizeAnimPath(Requested);
    UAnimationAsset* Asset = Normalized.IsEmpty() ? nullptr : Cast<UAnimationAsset>(StaticLoadObject(UAnimationAsset::StaticClass(), nullptr, *Normalized));
    if (!Asset)
    {
        OutError = FString::Printf(TEXT("Could not load animation asset: %s"), *Requested);
        OutErrorCode = TEXT("ASSET_NOT_FOUND");
        return false;
    }
    // The engine's own rule for dropping an asset on a node: a node that plays no such class has no setter for it.
    if (Player->SupportsAssetClass(Asset->GetClass()) == EAnimAssetHandlerType::NotSupported)
    {
        OutError = FString::Printf(TEXT("'%s' does not play a %s."), *Player->GetName(), *Asset->GetClass()->GetName());
        OutErrorCode = TEXT("ASSET_TYPE_MISMATCH");
        return false;
    }
    // The node struct holds the asset as an editor-only, constant-folded property: its own setter writes it, and the
    // node reads it back, so a value that did not take is an error and not a success.
    Player->Modify();
    Player->SetAnimationAsset(Asset);
    if (Player->GetAnimationAsset() != Asset)
    {
        const UAnimationAsset* Now = Player->GetAnimationAsset();
        OutError = FString::Printf(TEXT("The node did not take %s (it plays %s)."), *Asset->GetPathName(), Now ? *Now->GetPathName() : TEXT("nothing"));
        OutErrorCode = TEXT("PROPERTY_SET_FAILED");
        return false;
    }
    OutAssetPath = Asset->GetPathName();
    return true;
}

} // namespace McpAnimationAuthoring
