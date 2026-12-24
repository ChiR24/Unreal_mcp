<p align="center">
  <picture>
    <source media="(prefers-color-scheme: dark)" type="image/avif" srcset="../Public/docs/engine-api-dark.avif">
    <img src="../Public/docs/engine-api.webp" alt="Four long rows of books, each with the name of an Unreal header on its spine: SaveGame, CurveFloat, AutomationTest, EditorUtilityWidget, IAssetRegistry, GeometryCollection and many more. A red wire comes along the shelf and ends as a bookmark in the last book, FieldSystemComponent, which leans on the others." width="100%">
  </picture>
</p>

# Unreal Engine 5.x API Reference for MCP Implementation

These are implementation notes originally based on UE 5.6, not a list of supported EngineWire actions. The snippets are fragments, not compiled examples. Bare pointer declarations stand for objects you must obtain and validate before use. Header paths, signatures and module names can differ across engine versions; some sections refer to optional third-party plugins or project-defined types.

For shipped contracts, use the [action reference](action-reference.generated.md) and `describe` in the target editor. For a new handler, start with the [plugin extension guide](editor-plugin-extension.md). Paths below use `<UE_ROOT>` for the engine installation root.

## Find the shelf

Use the shelves below to find the notes for each subject.

| Shelf | On it |
| --- | --- |
| **Shapes and surfaces** | [Geometry & Mesh Creation](#geometry--mesh-creation) · [Skeletal Mesh & Rigging](#skeletal-mesh--rigging) · [Material Authoring](#material-authoring) · [Texture Generation & Processing](#texture-generation--processing) · [Spline System](#spline-system) |
| **Motion, sound and effects** | [Animation System](#complete-animation-system) · [Audio System](#complete-audio-system) · [Niagara VFX System](#complete-niagara-vfx-system) · [Sequencer & Cinematics](#sequencer--cinematics) · [Chaos Physics](#chaos-physics-destruction-vehicles-cloth) |
| **Gameplay** | [Gameplay Ability System (GAS)](#gameplay-ability-system-gas) · [Character & Movement System](#character--movement-system) · [Combat & Weapons System](#combat--weapons-system) · [AI System](#ai-system) · [AI & NPC Plugins](#ai--npc-plugins) · [Inventory & Items System](#inventory--items-system) · [Interaction System](#interaction-system) · [Additional Gameplay Systems](#additional-gameplay-systems) |
| **Screens and players** | [UMG Widget System](#umg-widget-system) · [Accessibility System](#accessibility-system) · [Networking & Replication](#networking--replication) · [Game Framework](#game-framework) · [Sessions & Local Multiplayer](#sessions--local-multiplayer) · [Online Services](#online-services) |
| **Worlds** | [World Structure & Volumes](#world-structure--volumes) · [Navigation System](#navigation-system) · [PCG Framework](#pcg-framework) · [Landscape & Foliage](#landscape--foliage) · [Advanced Lighting & Rendering](#advanced-lighting--rendering) |
| **Data, builds and tools** | [Data & Persistence](#data--persistence) · [Build & Deployment](#build--deployment) · [Testing & Quality](#testing--quality) · [Editor Utilities](#editor-utilities) · [Utility Plugins](#utility-plugins) · [Modding & UGC System](#modding--ugc-system) |
| **Stages, headsets and other people's plugins** | [Virtual Production](#virtual-production) · [XR (VR/AR/MR)](#xr-vrarmr) · [Streaming & Distribution](#streaming--distribution) · [Third-Party Plugin Integration](#third-party-plugin-integration) |
| **Before you write** | [Implementation Notes](#implementation-notes) · [Module Dependencies](#quick-reference-module-dependencies) |

## Geometry & Mesh Creation

### Plugin Location
`<UE_ROOT>/Engine/Plugins/Runtime/GeometryScripting/` (`Plugins/Experimental/GeometryScripting/` on UE 5.0)

### Key Headers
| File | Purpose |
|------|---------|
| `GeometryScript/MeshPrimitiveFunctions.h` | Primitives (Box, Sphere, Cylinder, etc.) |
| `GeometryScript/MeshBooleanFunctions.h` | Boolean operations (Union, Difference, Intersection) |
| `GeometryScript/MeshModelingFunctions.h` | Modeling ops (Extrude, Bevel, etc.) |
| `GeometryScript/MeshDeformFunctions.h` | Deformers (Bend, Twist, etc.) |
| `GeometryScript/MeshRemeshFunctions.h` | Remeshing (not in UE 5.0) |
| `GeometryScript/MeshSimplifyFunctions.h` | Simplification |
| `GeometryScript/MeshUVFunctions.h` | UV operations |
| `GeometryScript/CollisionFunctions.h` | Collision generation |
| `GeometryScript/MeshSubdivideFunctions.h` | Subdivision |
| `GeometryScript/MeshNormalsFunctions.h` | Normal operations |

### Core Types
```cpp
// Dynamic mesh container
UDynamicMesh* TargetMesh;

// Primitive options
FGeometryScriptPrimitiveOptions Options;
Options.PolygroupMode = EGeometryScriptPrimitivePolygroupMode::PerFace;
Options.UVMode = EGeometryScriptPrimitiveUVMode::Uniform;
```

### Usage Pattern
The functions are static methods of `UGeometryScriptLibrary_*` classes, BlueprintCallable (a few BlueprintPure):
```cpp
UGeometryScriptLibrary_MeshPrimitiveFunctions::AppendBox(
    TargetMesh,
    Options,
    FTransform::Identity,
    Width, Height, Depth,
    WidthSegments, HeightSegments, DepthSegments
);
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Skeletal Mesh & Rigging

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Engine/Classes/Engine/SkeletalMesh.h` | Skeletal mesh asset |
| `Runtime/Engine/Classes/Animation/Skeleton.h` | USkeleton definition |
| `Runtime/Engine/Classes/PhysicsEngine/PhysicsAsset.h` | Physics asset |
| `Runtime/Engine/Classes/Animation/MorphTarget.h` | Morph targets |
| `Runtime/Engine/Classes/Engine/SkeletalMeshSocket.h` | Sockets |

### Skeleton & Bone Operations
```cpp
USkeleton* Skeleton;

// Add virtual bone (runtime reference bone)
Skeleton->AddNewVirtualBone(SourceBoneName, TargetBoneName, VirtualBoneName);

// Get bone info
int32 BoneIndex = Skeleton->GetReferenceSkeleton().FindBoneIndex(BoneName);
FTransform BoneTransform = Skeleton->GetReferenceSkeleton().GetRefBonePose()[BoneIndex];
```

### Physics Asset
```cpp
UPhysicsAsset* PhysAsset;

// Add body (capsule, sphere, box, convex)
int32 BodyIndex = PhysAsset->FindBodyIndex(BoneName);
FKAggregateGeom& AggGeom = PhysAsset->SkeletalBodySetups[BodyIndex]->AggGeom;
AggGeom.SphereElems.Add(FKSphereElem(Radius));
AggGeom.BoxElems.Add(FKBoxElem(X, Y, Z));
AggGeom.SphylElems.Add(FKSphylElem(Radius, Length));  // Capsule

// Add constraint
int32 ConstraintIndex = PhysAsset->FindConstraintIndex(BoneName);
FConstraintInstance& Constraint = PhysAsset->ConstraintSetup[ConstraintIndex]->DefaultInstance;
Constraint.SetAngularSwing1Limit(EAngularConstraintMotion::ACM_Limited, Angle);
```

### Morph Targets
```cpp
UMorphTarget* MorphTarget;
FMorphTargetDelta Delta;
Delta.PositionDelta = FVector3f(X, Y, Z);
Delta.TangentZDelta = FVector3f(0, 0, 1);
Delta.SourceIdx = VertexIndex;
// Editor builds only; the third argument is the LOD model's sections
MorphTarget->PopulateDeltas(Deltas, LODIndex, BaseMesh->GetImportedModel()->LODModels[LODIndex].Sections);
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Material Authoring

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Engine/Public/Materials/Material.h` | UMaterial class (on UE 5.0 the three `Materials/` headers are under `Runtime/Engine/Classes/Materials/`) |
| `Runtime/Engine/Public/Materials/MaterialExpression.h` | Base expression class |
| `Runtime/Engine/Public/Materials/MaterialInstance.h` | Material instances |
| `Editor/MaterialEditor/Public/MaterialEditingLibrary.h` | High-level editor API |

### Core API (UMaterialEditingLibrary)
```cpp
// Create expression node
UMaterialExpression* Expr = UMaterialEditingLibrary::CreateMaterialExpression(
    Material,
    UMaterialExpressionTextureSample::StaticClass(),
    NodePosX, NodePosY
);

// Connect nodes
UMaterialEditingLibrary::ConnectMaterialExpressions(
    FromExpr, "RGB",
    ToExpr, "A"
);

// Connect to material property
UMaterialEditingLibrary::ConnectMaterialProperty(
    Expr, "RGB",
    EMaterialProperty::MP_BaseColor
);

// Recompile
UMaterialEditingLibrary::RecompileMaterial(Material);
```

### Expression Types
- `UMaterialExpressionTextureSample`
- `UMaterialExpressionScalarParameter`
- `UMaterialExpressionVectorParameter`
- `UMaterialExpressionAdd`, `UMaterialExpressionMultiply`, `UMaterialExpressionLinearInterpolate` (Lerp), etc.
- `UMaterialExpressionStaticSwitchParameter`

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Texture Generation & Processing

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Engine/Classes/Engine/Texture2D.h` | 2D textures |
| `Runtime/Engine/Classes/Engine/TextureRenderTarget2D.h` | Render targets |
| `Runtime/Engine/Classes/Engine/CanvasRenderTarget2D.h` | Canvas rendering |
| `Runtime/Engine/Public/ImageUtils.h` | Image utilities |

### Texture Creation

`UTexture2D::CreateTransient` creates an in-memory texture, not a persistent editor asset. For a raw BGRA8 upload, validate positive dimensions and the exact byte count using overflow-checked arithmetic. Check the texture, platform data, mip and destination size before copying. Pair each successful lock with an unlock before `UpdateResource()`. Persistent assets need a separate editor creation and [safe save](editor-plugin-extension.md#assets-undo-and-blueprints) path.

### Render Target Operations
```cpp
UTextureRenderTarget2D* RenderTarget = NewObject<UTextureRenderTarget2D>();
RenderTarget->InitAutoFormat(Width, Height);
RenderTarget->UpdateResourceImmediate();

// Read pixels
TArray<FColor> Pixels;
FRenderTarget* RT = RenderTarget->GameThread_GetRenderTargetResource();
RT->ReadPixels(Pixels);
```

### Texture Settings
```cpp
Texture->CompressionSettings = TC_Default;  // TC_Normalmap, TC_Masks, etc.
Texture->LODGroup = TEXTUREGROUP_World;
Texture->SRGB = true;
Texture->Filter = TF_Bilinear;
Texture->AddressX = TA_Wrap;
Texture->AddressY = TA_Wrap;
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Complete Animation System

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Engine/Classes/Animation/AnimSequence.h` | Animation sequences |
| `Runtime/Engine/Classes/Animation/AnimMontage.h` | Montages |
| `Runtime/Engine/Classes/Animation/BlendSpace.h` | Blend spaces |
| `Runtime/Engine/Classes/Animation/AnimBlueprint.h` | Anim blueprints |
| `Plugins/Animation/ControlRig/Source/ControlRig/Public/ControlRig.h` | Control Rig |
| `Plugins/Animation/IKRig/Source/IKRig/Public/IKRig.h` | IK Rig |
| `Plugins/Animation/IKRig/Source/IKRig/Public/Retargeter/IKRetargeter.h` | Retargeting |

### Animation Sequence Keyframes
```cpp
UAnimSequence* AnimSeq;
IAnimationDataController& Controller = AnimSeq->GetController();

// Add bone track
Controller.AddBoneCurve(BoneName);  // from UE 5.2; before it: Controller.AddBoneTrack(BoneName)

// Set keyframe
FTransform Transform(Rotation, Location, Scale);
Controller.SetBoneTrackKeys(BoneName, {Location}, {Rotation}, {Scale});

// Add notify
FAnimNotifyEvent& Notify = AnimSeq->Notifies.AddDefaulted_GetRef();
Notify.NotifyName = NotifyName;
Notify.SetTime(TimeInSeconds);
```

### Blend Space
```cpp
UBlendSpace* BlendSpace;

// Add sample
BlendSpace->AddSample(AnimSequence, FVector(X, Y, 0));

// Read an axis: GetBlendParameter returns a const reference (DisplayName, Min, Max, GridNum).
// The axes themselves are protected (BlendParameters[3]): set them in the Blend Space editor or by reflection
const FBlendParameter& SpeedAxis = BlendSpace->GetBlendParameter(0);
```

### Control Rig
```cpp
UControlRig* ControlRig;

// Add control
FRigControlElement* Control = ControlRig->FindControl(ControlName);
Control->Settings.ControlType = ERigControlType::Transform;

// Set control value
ControlRig->SetControlValue(ControlName, FRigControlValue::Make<FTransform>(Transform));
```

### IK Retargeting
```cpp
UIKRetargeter* Retargeter;
// The asset is edited through its controller (IKRigEditor module, RetargetEditor/IKRetargeterController.h)
UIKRetargeterController* RetargetController = UIKRetargeterController::GetController(Retargeter);

// Set source/target IK rigs (UE 5.2 and later)
RetargetController->SetIKRig(ERetargetSourceOrTarget::Source, SourceIKRig);
RetargetController->SetIKRig(ERetargetSourceOrTarget::Target, TargetIKRig);
// UE 5.0 and 5.1 have no SetIKRig: SetSourceIKRig(SourceIKRig) sets the source, and nothing public sets the
// target (5.0's SetTargetIKRig only remaps the chains, 5.1 has none), so the plugin writes the retargeter's
// TargetIKRigAsset through its UPROPERTY (McpSetRetargetTargetRig, used by MCP_IKRETARGETER_SET_TARGET_IKRIG).

// Map chains (UE 5.0: SetSourceChainForTargetChain)
RetargetController->SetSourceChain(SourceChainName, TargetChainName);
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Complete Audio System

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Engine/Classes/Sound/SoundCue.h` | Sound cue graph |
| `Runtime/Engine/Classes/Sound/SoundNode*.h` | Sound nodes (Mixer, Random, etc.) |
| `Runtime/Engine/Classes/Sound/SoundAttenuation.h` | Attenuation settings |
| `Runtime/Engine/Classes/Sound/SoundConcurrency.h` | Concurrency settings |
| `Runtime/Engine/Classes/Sound/SoundMix.h` | Sound mix presets |
| `Runtime/Engine/Classes/Sound/SoundSubmix.h` | Submix routing |
| `Runtime/Engine/Classes/Sound/ReverbEffect.h` | Reverb effects |
| `Runtime/Engine/Classes/Sound/AudioVolume.h` | Audio volumes |
| `Plugins/Runtime/Metasound/Source/MetasoundEngine/Public/*.h` | MetaSounds |

### Sound Cue Creation
```cpp
USoundCue* SoundCue = NewObject<USoundCue>();

// Add nodes
USoundNodeWavePlayer* WavePlayer = SoundCue->ConstructSoundNode<USoundNodeWavePlayer>();
WavePlayer->SetSoundWave(SoundWave);

USoundNodeRandom* RandomNode = SoundCue->ConstructSoundNode<USoundNodeRandom>();
RandomNode->ChildNodes.Add(WavePlayer);

USoundNodeMixer* MixerNode = SoundCue->ConstructSoundNode<USoundNodeMixer>();
MixerNode->InputVolume.Add(1.0f);

// Set first node (output)
SoundCue->FirstNode = MixerNode;
SoundCue->CompileSoundNodesFromGraphNodes();
```

### Sound Node Types
- `USoundNodeWavePlayer` - Play sound wave
- `USoundNodeRandom` - Random selection
- `USoundNodeMixer` - Mix multiple sources
- `USoundNodeAttenuation` - Distance attenuation
- `USoundNodeLooping` - Loop control
- `USoundNodeDelay` - Time delay
- `USoundNodeModulator` - Pitch/volume modulation
- `USoundNodeConcatenator` - Sequential playback

### Attenuation & Concurrency
```cpp
USoundAttenuation* Attenuation = NewObject<USoundAttenuation>();
Attenuation->Attenuation.DistanceAlgorithm = EAttenuationDistanceModel::Linear;
Attenuation->Attenuation.AttenuationShapeExtents = FVector(400.f);
Attenuation->Attenuation.FalloffDistance = 3600.f;

USoundConcurrency* Concurrency = NewObject<USoundConcurrency>();
Concurrency->Concurrency.MaxCount = 8;
Concurrency->Concurrency.ResolutionRule = EMaxConcurrentResolutionRule::StopLowestPriority;
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Complete Niagara VFX System

### Plugin Location
`<UE_ROOT>/Engine/Plugins/FX/Niagara/`

### Key Headers
| File | Purpose |
|------|---------|
| `Niagara/Classes/NiagaraSystem.h` | System asset |
| `Niagara/Classes/NiagaraEmitter.h` | Emitter definition |
| `Niagara/Classes/NiagaraScript.h` | Module scripts |
| `Niagara/Classes/NiagaraDataInterface*.h` | Data interfaces |
| `Niagara/Public/NiagaraComponent.h` | Component |
| `Niagara/Public/NiagaraParameterStore.h` | Parameters |

### System & Emitter Creation
```cpp
UNiagaraSystem* System = NewObject<UNiagaraSystem>();

// Add emitter
UNiagaraEmitter* Emitter = NewObject<UNiagaraEmitter>();
System->AddEmitterHandle(*Emitter, EmitterName, Emitter->GetExposedVersion().VersionGuid);  // UE 5.0 takes no version

// Configure emitter: the settings live in its versioned data (on UE 5.0 they are members of the emitter itself)
FVersionedNiagaraEmitterData* EmitterData = Emitter->GetLatestEmitterData();
EmitterData->SimTarget = ENiagaraSimTarget::CPUSim;  // or GPUComputeSim
EmitterData->bLocalSpace = false;
```

### Parameter Access
```cpp
UNiagaraComponent* NiagaraComp;

// Set parameters
NiagaraComp->SetVariableFloat(FName("SpawnRate"), 100.f);
NiagaraComp->SetVariableVec3(FName("Velocity"), FVector(0, 0, 100));
NiagaraComp->SetVariableLinearColor(FName("Color"), FLinearColor::Red);
NiagaraComp->SetVariableObject(FName("Mesh"), StaticMesh);
```

### Data Interfaces
- `UNiagaraDataInterfaceStaticMesh` - Static mesh sampling
- `UNiagaraDataInterfaceSkeletalMesh` - Skeletal mesh sampling
- `UNiagaraDataInterfaceTexture` - Texture sampling
- `UNiagaraDataInterfaceAudioSpectrum` - Audio reactive
- `UNiagaraDataInterfaceVolumeTexture` - 3D volumes
- `UNiagaraDataInterfaceRenderTarget2D` - Render target output

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Gameplay Ability System (GAS)

### Plugin Location
`<UE_ROOT>/Engine/Plugins/Runtime/GameplayAbilities/`

### Key Headers
| File | Purpose |
|------|---------|
| `AbilitySystemComponent.h` | Main interface for GAS |
| `Abilities/GameplayAbility.h` | Ability logic definition |
| `GameplayEffect.h` | Effect spec and modifiers |
| `AttributeSet.h` | Attribute management |
| `GameplayAbilitySpec.h` | Ability granting structs |

### Core API Patterns

**Granting Abilities:**
```cpp
FGameplayAbilitySpec Spec(AbilityClass, Level, InputID, SourceObject);
FGameplayAbilitySpecHandle Handle = ASC->GiveAbility(Spec);
```

**Applying Effects:**
```cpp
if (!IsValid(ASC) || !IsValid(TargetASC)) { return; }
FGameplayEffectSpecHandle SpecHandle = ASC->MakeOutgoingSpec(EffectClass, Level, Context);
if (!SpecHandle.IsValid()) { return; }
FActiveGameplayEffectHandle ActiveHandle = ASC->ApplyGameplayEffectSpecToTarget(*SpecHandle.Data.Get(), TargetASC);
```

**Attribute Access:**
```cpp
float Value = ASC->GetNumericAttribute(Attribute);
ASC->SetNumericAttributeBase(Attribute, NewValue);
```

### Replication Modes
- `Minimal` - Tags/attributes only (AI)
- `Mixed` - Full for owners, minimal for others (players)
- `Full` - Full for all

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Character & Movement System

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Engine/Classes/GameFramework/Character.h` | Base character |
| `Runtime/Engine/Classes/GameFramework/CharacterMovementComponent.h` | Movement component |
| `Runtime/Engine/Classes/GameFramework/CharacterMovementReplication.h` | Network movement |
| `Runtime/Engine/Classes/GameFramework/RootMotionSource.h` | Root motion |

### Character Movement Configuration
```cpp
UCharacterMovementComponent* CMC = Character->GetCharacterMovement();

// Basic movement settings
CMC->MaxWalkSpeed = 600.f;
CMC->MaxWalkSpeedCrouched = 300.f;
CMC->JumpZVelocity = 420.f;
CMC->AirControl = 0.2f;
CMC->GravityScale = 1.0f;
CMC->BrakingDecelerationWalking = 2048.f;

// Ground settings
CMC->GroundFriction = 8.f;
CMC->MaxStepHeight = 45.f;
CMC->SetWalkableFloorAngle(45.f);

// Flying/Swimming
CMC->MaxFlySpeed = 600.f;
CMC->MaxSwimSpeed = 300.f;
CMC->Buoyancy = 1.f;  // 1.0 = neutral
```

### Custom Movement Modes
```cpp
// Add custom mode
CMC->SetMovementMode(MOVE_Custom, CustomModeIndex);

// In tick
void UMyMovementComponent::PhysCustom(float DeltaTime, int32 Iterations)
{
    // Custom physics logic
}
```

### Root Motion
```cpp
// Apply root motion source
TSharedPtr<FRootMotionSource_ConstantForce> RMS = MakeShared<FRootMotionSource_ConstantForce>();
RMS->InstanceName = "Jump";
RMS->AccumulateMode = ERootMotionAccumulateMode::Override;
RMS->Priority = 5;
RMS->Force = FVector(0, 0, 1000);
RMS->Duration = 0.5f;
CMC->ApplyRootMotionSource(RMS);
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Combat & Weapons System

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Engine/Classes/GameFramework/DamageType.h` | Damage type |
| `Runtime/Engine/Classes/GameFramework/ProjectileMovementComponent.h` | Projectiles |
| `Runtime/Engine/Classes/Engine/HitResult.h` | Hit detection (UE 5.0 has no such header: `FHitResult` is in `Engine/EngineTypes.h` there) |
| `Runtime/Engine/Classes/Kismet/KismetSystemLibrary.h` | Trace functions |

### Damage System
```cpp
// Apply damage
UGameplayStatics::ApplyDamage(
    TargetActor,
    DamageAmount,
    InstigatorController,
    DamageCauser,
    UDamageType::StaticClass()
);

// Point damage (with hit info)
UGameplayStatics::ApplyPointDamage(
    TargetActor,
    DamageAmount,
    ShotDirection,
    HitResult,
    InstigatorController,
    DamageCauser,
    UDamageType::StaticClass()
);

// Radial damage
UGameplayStatics::ApplyRadialDamage(
    World,
    BaseDamage,
    Origin,
    DamageRadius,
    UDamageType::StaticClass(),
    IgnoreActors,
    DamageCauser,
    InstigatorController,
    bDoFullDamage
);
```

### Projectile Movement
```cpp
UProjectileMovementComponent* Projectile;

Projectile->InitialSpeed = 3000.f;
Projectile->MaxSpeed = 3000.f;
Projectile->bRotationFollowsVelocity = true;
Projectile->bShouldBounce = false;
Projectile->ProjectileGravityScale = 0.f;
Projectile->HomingTargetComponent = Target;
Projectile->HomingAccelerationMagnitude = 10000.f;
```

### Hit Detection (Traces)
```cpp
// Line trace
FHitResult Hit;
bool bHit = UKismetSystemLibrary::LineTraceSingle(
    World,
    Start,
    End,
    ETraceTypeQuery::TraceTypeQuery1,
    false,  // bTraceComplex
    IgnoreActors,
    EDrawDebugTrace::ForDuration,
    Hit,
    true   // bIgnoreSelf
);

// Sphere trace
UKismetSystemLibrary::SphereTraceSingle(...);

// Capsule trace
UKismetSystemLibrary::CapsuleTraceSingle(...);
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## AI System

### Key Headers
| File | Purpose |
|------|---------|
| `BehaviorTree/BehaviorTree.h` | BT asset definition |
| `BehaviorTree/BTTaskNode.h` | Task base class |
| `BehaviorTree/BTDecorator.h` | Decorator base class |
| `BehaviorTree/BTService.h` | Service base class |
| `BehaviorTree/BlackboardComponent.h` | Blackboard runtime |
| `EnvironmentQuery/EnvQuery.h` | EQS query asset |
| `Perception/AIPerceptionComponent.h` | Perception component |

### BT Node Implementation Pattern
```cpp
// Task execution
virtual EBTNodeResult::Type ExecuteTask(
    UBehaviorTreeComponent& OwnerComp,
    uint8* NodeMemory
) override;

// Decorator condition
virtual bool CalculateRawConditionValue(
    UBehaviorTreeComponent& OwnerComp,
    uint8* NodeMemory
) const override;
```

### Perception Config
```cpp
UAISenseConfig_Sight* SightConfig = NewObject<UAISenseConfig_Sight>();
SightConfig->SightRadius = 3000.f;
SightConfig->LoseSightRadius = 3500.f;
SightConfig->PeripheralVisionAngleDegrees = 90.f;
PerceptionComponent->ConfigureSense(*SightConfig);
```

### State Tree (a beta plugin on UE 5.0)
Located at: `Plugins/Runtime/StateTree/`
- Uses struct-based tasks (`FStateTreeTaskBase`) for performance
- `FStateTreeExecutionContext` handles runtime

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Inventory & Items System

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Engine/Classes/Engine/DataTable.h` | Item data tables |
| `Runtime/Engine/Classes/Engine/DataAsset.h` | Item data assets |
| `Runtime/Engine/Classes/GameFramework/Actor.h` | Pickup actors |
| `Runtime/Engine/Classes/Components/ActorComponent.h` | Inventory component base |

### Item Definition Pattern (Data Asset)
```cpp
UCLASS()
class UItemDataAsset : public UPrimaryDataAsset
{
    UPROPERTY(EditDefaultsOnly)
    FName ItemID;

    UPROPERTY(EditDefaultsOnly)
    FText DisplayName;

    UPROPERTY(EditDefaultsOnly)
    UTexture2D* Icon;

    UPROPERTY(EditDefaultsOnly)
    int32 MaxStackSize = 1;

    // For Asset Manager
    virtual FPrimaryAssetId GetPrimaryAssetId() const override
    {
        return FPrimaryAssetId("Item", GetFName());
    }
};
```

### Inventory Component Pattern
```cpp
UCLASS()
class UInventoryComponent : public UActorComponent
{
    UPROPERTY(Replicated)
    TArray<FInventorySlot> Slots;

    UFUNCTION(BlueprintCallable)
    bool AddItem(UItemDataAsset* Item, int32 Count);

    UFUNCTION(BlueprintCallable)
    bool RemoveItem(UItemDataAsset* Item, int32 Count);

    UFUNCTION(BlueprintCallable)
    int32 GetItemCount(UItemDataAsset* Item) const;
};
```

### Asset Manager (Loading Items)
```cpp
UAssetManager& AM = UAssetManager::Get();

// Get all items
TArray<FPrimaryAssetId> ItemIds;
AM.GetPrimaryAssetIdList(FPrimaryAssetType("Item"), ItemIds);

// Async load
AM.LoadPrimaryAssets(ItemIds, TArray<FName>(),
    FStreamableDelegate::CreateLambda([](){ /* Loaded */ }));
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Interaction System

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Engine/Classes/Components/PrimitiveComponent.h` | Collision for interaction |
| `Runtime/Engine/Classes/GameFramework/Actor.h` | Interactable actors |
| `Runtime/Engine/Classes/Kismet/KismetSystemLibrary.h` | Trace utilities (`UWorld`'s own traces are in `Engine/World.h`) |

### Interactable Interface Pattern
```cpp
UINTERFACE(MinimalAPI, BlueprintType)
class UInteractableInterface : public UInterface
{
    GENERATED_BODY()
};

class IInteractableInterface
{
    GENERATED_BODY()
public:
    UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
    bool CanInteract(AActor* Interactor) const;

    UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
    void OnInteract(AActor* Interactor);

    UFUNCTION(BlueprintNativeEvent, BlueprintCallable)
    FText GetInteractionPrompt() const;
};
```

### Interaction Component Pattern
```cpp
UCLASS()
class UInteractionComponent : public UActorComponent
{
    UPROPERTY(EditDefaultsOnly)
    float InteractionRange = 300.f;

    UPROPERTY(EditDefaultsOnly)
    TEnumAsByte<ECollisionChannel> TraceChannel;

    UFUNCTION(BlueprintCallable)
    AActor* GetFocusedInteractable();

    UFUNCTION(BlueprintCallable)
    bool TryInteract();

private:
    void PerformInteractionTrace();
};
```

### Trace-Based Detection
```cpp
FHitResult Hit;
FVector Start = Camera->GetComponentLocation();
FVector End = Start + Camera->GetForwardVector() * InteractionRange;

bool bHit = GetWorld()->LineTraceSingleByChannel(
    Hit, Start, End, ECC_Visibility
);

if (bHit && Hit.GetActor()->Implements<UInteractableInterface>())
{
    IInteractableInterface::Execute_OnInteract(Hit.GetActor(), GetOwner());  // the interactor is an actor: this component's owner
}
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## UMG Widget System

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/UMG/Public/Blueprint/UserWidget.h` | Base widget class |
| `Runtime/UMG/Public/Blueprint/WidgetTree.h` | Widget hierarchy |
| `Runtime/UMG/Public/Components/CanvasPanel.h` | Absolute layout |
| `Runtime/UMG/Public/Components/Button.h` | Button widget |
| `Runtime/UMG/Public/Components/TextBlock.h` | Text display |
| `Editor/UMGEditor/Public/WidgetBlueprint.h` | Widget BP asset |

### Widget Creation Pattern
```cpp
// Create widget from class
UUserWidget* Widget = CreateWidget<UUserWidget>(GetWorld(), WidgetClass);
Widget->AddToViewport();

// Create primitive widget programmatically
UButton* Button = WidgetTree->ConstructWidget<UButton>(UButton::StaticClass());
UCanvasPanelSlot* Slot = MyCanvas->AddChildToCanvas(Button);
Slot->SetPosition(FVector2D(100.f, 100.f));
Slot->SetAnchors(FAnchors(0.5f, 0.5f));
```

### Animation API
```cpp
Widget->PlayAnimation(Animation);
Widget->PlayAnimationForward(Animation);
Widget->StopAnimation(Animation);
Widget->IsAnimationPlaying(Animation);
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Networking & Replication

### Key Headers
| File | Purpose |
|------|---------|
| `GameFramework/Actor.h` | Actor replication |
| `Engine/ActorChannel.h` | Actor channel |
| `Net/UnrealNetwork.h` | Replication macros |
| `Plugins/Runtime/ReplicationGraph/Source/Public/ReplicationGraph.h` | Scalable replication (the ReplicationGraph plugin) |

### Property Replication
```cpp
// Header
UPROPERTY(ReplicatedUsing = OnRep_Health)
float Health;

UFUNCTION()
void OnRep_Health();

// Implementation
void AMyActor::GetLifetimeReplicatedProps(TArray<FLifetimeProperty>& OutLifetimeProps) const
{
    Super::GetLifetimeReplicatedProps(OutLifetimeProps);
    DOREPLIFETIME(AMyActor, Health);
    DOREPLIFETIME_CONDITION(AMyActor, PrivateData, COND_OwnerOnly);
}
```

### RPC Declaration
```cpp
UFUNCTION(Server, Reliable, WithValidation)
void ServerDoAction();

UFUNCTION(Client, Unreliable)
void ClientNotify();

UFUNCTION(NetMulticast, Reliable)
void MulticastEffect();
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Game Framework

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Engine/Classes/GameFramework/GameModeBase.h` | Game mode |
| `Runtime/Engine/Classes/GameFramework/GameStateBase.h` | Game state |
| `Runtime/Engine/Classes/GameFramework/PlayerController.h` | Player controller |
| `Runtime/Engine/Classes/GameFramework/PlayerState.h` | Player state |
| `Runtime/Engine/Classes/Engine/GameInstance.h` | Game instance |
| `Runtime/Engine/Classes/GameFramework/GameSession.h` | Session management |

### Game Mode Configuration
```cpp
AGameModeBase* GameMode;

// Class defaults
GameMode->DefaultPawnClass = AMyCharacter::StaticClass();
GameMode->PlayerControllerClass = AMyPlayerController::StaticClass();
GameMode->PlayerStateClass = AMyPlayerState::StaticClass();
GameMode->GameStateClass = AMyGameState::StaticClass();
GameMode->HUDClass = AMyHUD::StaticClass();

// Spawn control: both members are protected, so a game mode sets them in its own constructor
// AMyGameMode::AMyGameMode() { bStartPlayersAsSpectators = false; bPauseable = true; }
```

### Game Instance Subsystems
```cpp
UGameInstance* GI = GetGameInstance();

// Get subsystem
UMySubsystem* Subsystem = GI->GetSubsystem<UMySubsystem>();

// Travel to level
GI->GetWorld()->ServerTravel("/Game/Maps/NewLevel");
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Sessions & Local Multiplayer

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Engine/Classes/GameFramework/GameSession.h` | Session base |
| `Runtime/Engine/Classes/Engine/LocalPlayer.h` | Local player |
| `Runtime/Engine/Classes/GameFramework/PlayerController.h` | Player input |
| `Runtime/Engine/Classes/Engine/GameViewportClient.h` | Split screen |

### Local Multiplayer (Split Screen)
```cpp
UGameViewportClient* Viewport = GetWorld()->GetGameViewport();

// Enable split screen
Viewport->SetForceDisableSplitscreen(false);
Viewport->MaxSplitscreenPlayers = 4;

// Create local player
ULocalPlayer* NewPlayer = GetGameInstance()->CreateLocalPlayer(
    ControllerId,
    ErrorMessage,
    true  // bSpawnPlayerController
);

// Remove local player
GetGameInstance()->RemoveLocalPlayer(LocalPlayer);
```

### Input Mode Per Player
```cpp
APlayerController* PC = UGameplayStatics::GetPlayerController(GetWorld(), 0);

// Game only
FInputModeGameOnly InputMode;
PC->SetInputMode(InputMode);

// UI only
FInputModeUIOnly UIMode;
UIMode.SetWidgetToFocus(Widget->TakeWidget());
PC->SetInputMode(UIMode);

// Game and UI
FInputModeGameAndUI MixedMode;
MixedMode.SetHideCursorDuringCapture(false);
PC->SetInputMode(MixedMode);
```

### Session Handling (LAN)
```cpp
AGameSession* Session = GetWorld()->GetAuthGameMode()->GameSession;

// Register player
Session->RegisterPlayer(NewPlayer, UniqueId, bWasFromInvite);

// Unregister player
Session->UnregisterPlayer(ExitingPlayer);

// Kick player
Session->KickPlayer(PlayerToKick, KickReason);
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## World Structure & Volumes

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Engine/Public/WorldPartition/*.h` | World Partition |
| `Runtime/Engine/Classes/Engine/LevelStreaming.h` | Level streaming |
| `Runtime/Engine/Classes/Engine/BlockingVolume.h` | Blocking volume |
| `Runtime/Engine/Classes/Engine/TriggerVolume.h` | Trigger volume |
| `Runtime/Engine/Classes/Engine/PostProcessVolume.h` | Post process |
| `Runtime/Engine/Classes/Sound/AudioVolume.h` | Audio volume |
| `Runtime/Engine/Classes/GameFramework/PhysicsVolume.h` | Physics volume |

### World Partition
```cpp
UWorldPartition* WP = World->GetWorldPartition();

// Data layers: the data layer manager, from UE 5.3 (UDataLayerSubsystem set the state before it)
UDataLayerAsset* DataLayer;
WP->GetDataLayerManager()->SetDataLayerRuntimeState(DataLayer, EDataLayerRuntimeState::Activated);

// Streaming sources: a provider (IWorldPartitionStreamingSourceProvider) registered with the subsystem;
// on UE 5.0 the same function is on UWorldPartition
World->GetSubsystem<UWorldPartitionSubsystem>()->RegisterStreamingSourceProvider(StreamingSource);
```

### Level Streaming
```cpp
// Load level
ULevelStreamingDynamic* StreamingLevel = ULevelStreamingDynamic::LoadLevelInstance(
    World,
    LevelName,
    Location,
    Rotation,
    bSucceeded
);

// Unload
StreamingLevel->SetShouldBeLoaded(false);
StreamingLevel->SetShouldBeVisible(false);
```

### Volume Types
```cpp
// Post Process Volume
APostProcessVolume* PPV;
PPV->Settings.bOverride_BloomIntensity = true;
PPV->Settings.BloomIntensity = 0.5f;
PPV->bUnbound = true;  // Affects entire world
PPV->BlendWeight = 1.0f;

// Audio Volume
AAudioVolume* AudioVol;
FReverbSettings Reverb = AudioVol->GetReverbSettings();  // the settings are private: copy, change, set
Reverb.bApplyReverb = true;
Reverb.ReverbEffect = ReverbAsset;
AudioVol->SetReverbSettings(Reverb);
FInteriorSettings Interior = AudioVol->GetInteriorSettings();
Interior.bIsWorldSettings = true;
AudioVol->SetInteriorSettings(Interior);

// Physics Volume
APhysicsVolume* PhysVol;
PhysVol->FluidFriction = 0.3f;
PhysVol->bWaterVolume = true;
PhysVol->TerminalVelocity = 4000.f;
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Navigation System

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/NavigationSystem/Public/NavigationSystem.h` | Nav system |
| `Runtime/NavigationSystem/Public/NavigationData.h` | Nav data base |
| `Runtime/NavigationSystem/Public/NavMesh/RecastNavMesh.h` | Recast nav mesh |
| `Runtime/NavigationSystem/Public/NavAreas/NavArea.h` | Nav areas |
| `Runtime/AIModule/Classes/Navigation/NavLinkProxy.h` | Nav links |

### Navigation Mesh
```cpp
UNavigationSystemV1* NavSys = FNavigationSystem::GetCurrent<UNavigationSystemV1>(World);

// Rebuild navigation
NavSys->Build();

// Query path
FPathFindingQuery Query;
Query.StartLocation = Start;
Query.EndLocation = End;
FPathFindingResult Result = NavSys->FindPathSync(Query);
```

### Nav Modifiers
```cpp
// Nav area costs: an area class carries its own (UNavArea::DefaultCost), and a query filter can override it
// with FNavigationQueryFilter::SetAreaCost(uint8 AreaType, float Cost); ARecastNavMesh has no SetAreaCost
ARecastNavMesh* NavMesh = Cast<ARecastNavMesh>(NavSys->GetDefaultNavDataInstance());

// Nav link
ANavLinkProxy* Link;
Link->GetSmartLinkComp()->SetLinkData(Start, End, ENavLinkDirection::BothWays);
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Spline System

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Engine/Classes/Components/SplineComponent.h` | Spline component |
| `Runtime/Engine/Classes/Components/SplineMeshComponent.h` | Spline mesh |
| `Runtime/Landscape/Classes/LandscapeSplineActor.h` | Landscape splines |

### Spline Component
```cpp
USplineComponent* Spline;

// Add/modify points
Spline->AddSplinePoint(Location, ESplineCoordinateSpace::World);
Spline->SetSplinePointType(Index, ESplinePointType::Curve);
Spline->SetTangentAtSplinePoint(Index, Tangent, ESplineCoordinateSpace::World);

// Query spline
FVector Location = Spline->GetLocationAtDistanceAlongSpline(Distance, ESplineCoordinateSpace::World);
FRotator Rotation = Spline->GetRotationAtDistanceAlongSpline(Distance, ESplineCoordinateSpace::World);
float Length = Spline->GetSplineLength();

// Spline settings
Spline->SetClosedLoop(true);
Spline->Duration = 1.0f;  // For timeline-based movement
```

### Spline Mesh Component
```cpp
USplineMeshComponent* SplineMesh;

// Set mesh and spline segment
SplineMesh->SetStaticMesh(Mesh);
SplineMesh->SetStartAndEnd(StartPos, StartTangent, EndPos, EndTangent);
SplineMesh->SetForwardAxis(ESplineMeshAxis::X);

// Deformation
SplineMesh->SetStartScale(FVector2D(1.0f, 1.0f));
SplineMesh->SetEndScale(FVector2D(1.5f, 1.5f));
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## PCG Framework

### Plugin Location
`<UE_ROOT>/Engine/Plugins/PCG/`

### Key Headers
| File | Purpose |
|------|---------|
| `PCGGraph.h` | Graph definition |
| `PCGNode.h` | Node instance |
| `PCGSettings.h` | Node configuration |
| `PCGPoint.h` | FPCGPoint struct |
| `PCGSubsystem.h` | Execution scheduling |
| `Helpers/PCGPointHelpers.h` | Point operations |

### Core Data Flow
```
UPCGGraph → UPCGNode → UPCGSettings
                ↓
         FPCGPoint data
                ↓
    UPCGStaticMeshSpawnerSettings (output)
```

### Built-in Node Types
- **Samplers**: `UPCGSurfaceSamplerSettings`, `UPCGVolumeSamplerSettings`
- **Filters**: `UPCGDensityFilterSettings`, `UPCGFilterByAttributeSettings`
- **Spawners**: `UPCGStaticMeshSpawnerSettings`, `UPCGSpawnActorSettings`

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Landscape & Foliage

### Key Headers
| File | Purpose |
|------|---------|
| `Landscape/Classes/Landscape.h` | Main landscape actor |
| `Landscape/Classes/LandscapeProxy.h` | Base/streaming proxy |
| `Landscape/Classes/LandscapeComponent.h` | Grid component |
| `Landscape/Public/LandscapeEdit.h` | Editing APIs |
| `Foliage/Public/InstancedFoliageActor.h` | Foliage manager |
| `Foliage/Public/FoliageType.h` | Foliage configuration |

### Heightmap Import/Export
```cpp
ALandscapeProxy::Import(...);
ALandscapeProxy::LandscapeExportHeightmapToRenderTarget(...);
ALandscapeProxy::LandscapeImportHeightmapFromRenderTarget(...);
```

### Sculpting/Painting
```cpp
// Via FLandscapeEditDataInterface
FLandscapeEditDataInterface Interface(...);
Interface.SetHeightData(...);  // Sculpting
Interface.SetAlphaData(...);   // Layer painting
```

### Foliage Spawning
```cpp
// Static: a world context object, the foliage type and the transforms
TArray<FTransform> Transforms;
AInstancedFoliageActor::AddInstances(World, FoliageType, Transforms);
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Advanced Lighting & Rendering

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Engine/Classes/Components/LightComponent.h` | Light base |
| `Runtime/Engine/Classes/Components/SkyLightComponent.h` | Sky light |
| `Runtime/Engine/Classes/Components/SkyAtmosphereComponent.h` | Sky atmosphere |
| `Runtime/Engine/Classes/Components/VolumetricCloudComponent.h` | Volumetric clouds |
| `Runtime/Engine/Classes/Components/ReflectionCaptureComponent.h` | Reflections |
| `Runtime/Engine/Classes/Engine/ExponentialHeightFog.h` | Height fog |
| `Runtime/Renderer/Public/PostProcess/*.h` | Post processing |

### Lumen Configuration
```cpp
// Project settings for Lumen GI
URendererSettings* Settings = GetMutableDefault<URendererSettings>();
Settings->DynamicGlobalIllumination = EDynamicGlobalIlluminationMethod::Lumen;
Settings->Reflections = EReflectionMethod::Lumen;

// Per-component settings
UPrimitiveComponent* Comp;
Comp->bVisibleInRayTracing = true;
Comp->bAffectDynamicIndirectLighting = true;
```

### Sky Atmosphere
```cpp
USkyAtmosphereComponent* SkyAtmo;
SkyAtmo->SetRayleighScattering(FLinearColor(0.175287f, 0.409607f, 1.0f));
SkyAtmo->SetMieScattering(FLinearColor(0.003996f, 0.003996f, 0.003996f));
SkyAtmo->SetAtmosphereHeight(60.f);  // km

// The sun disk's colour is set on the directional light, not on the atmosphere
// (UE 5.0 has the AtmosphereSunDiskColorScale property but no setter)
UDirectionalLightComponent* Sun;
Sun->SetAtmosphereSunDiskColorScale(FLinearColor::White);
```

### Volumetric Clouds
```cpp
UVolumetricCloudComponent* Clouds;
Clouds->SetLayerBottomAltitude(5.f);  // km
Clouds->SetLayerHeight(10.f);
Clouds->SetTracingStartMaxDistance(350.f);
Clouds->SetPlanetRadius(6360.f);
```

### Reflection Capture
```cpp
// Sphere reflection
USphereReflectionCaptureComponent* Sphere;
Sphere->InfluenceRadius = 3000.f;  // a property; there is no setter
Sphere->Brightness = 1.0f;

// Box reflection (for interiors)
UBoxReflectionCaptureComponent* Box;
Box->BoxTransitionDistance = 100.f;  // a property; there is no setter
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Sequencer & Cinematics

### Key Headers
| File | Purpose |
|------|---------|
| `LevelSequence/Public/LevelSequence.h` | Sequence asset |
| `MovieScene/Public/MovieScene.h` | Data container |
| `MovieScene/Public/MovieSceneTrack.h` | Track base |
| `MovieScene/Public/MovieSceneSection.h` | Section base |
| `MovieScene/Public/Channels/MovieSceneFloatChannel.h` | Keyframes |
| `MovieRenderPipelineCore/Public/MoviePipeline.h` | MRQ |
| `TakeRecorder/Public/Recorder/TakeRecorderSubsystem.h` | Recording |

### Track/Section Creation
```cpp
// Add track
UMovieSceneTrack* Track = MovieScene->AddTrack(UMovieSceneAudioTrack::StaticClass());

// Add section
UMovieSceneSection* Section = Track->CreateNewSection();
Track->AddSection(*Section);
Section->SetRange(TRange<FFrameNumber>::Inclusive(Start, End));
```

### Keyframe Manipulation
```cpp
FMovieSceneChannelProxy& Proxy = Section->GetChannelProxy();
FMovieSceneFloatChannel* Channel = Proxy.GetChannel<FMovieSceneFloatChannel>(0);
Channel->AddCubicKey(FrameNumber, Value, RCTM_Auto);
```

### Movie Render Queue

EngineWire uses the editor's `UMoviePipelineQueueSubsystem`. [Job creation](../plugins/EngineWire/Source/EngineWire/Private/Domains/Sequence/MovieRender/McpSeqMRQJobCreation.cpp) obtains `GetQueue()`, validates inputs, calls `UMoviePipelineEditorBlueprintLibrary::CreateJobFromSequence` and applies default settings. Creating or enabling a job does not render it. [Execution](../plugins/EngineWire/Source/EngineWire/Private/Domains/Sequence/MovieRender/McpSeqMRQExecution.cpp) starts the queue with `RenderQueueWithExecutorInstance` and monitors the result.

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Data & Persistence

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Engine/Classes/GameFramework/SaveGame.h` | Save game base |
| `Runtime/Engine/Classes/Engine/DataTable.h` | Data tables |
| `Runtime/Engine/Classes/Engine/CompositeDataTable.h` | Composite tables |
| `Runtime/Engine/Classes/Curves/CurveFloat.h` | Float curves |
| `Runtime/Engine/Classes/Curves/CurveVector.h` | Vector curves |
| `Runtime/Engine/Classes/Engine/DataAsset.h` | Data assets |

### Save Game System
```cpp
// UMySaveGame and HealthComponent are project-defined. Save only to the intended slot.
UMySaveGame* SaveGame = Cast<UMySaveGame>(
    UGameplayStatics::CreateSaveGameObject(UMySaveGame::StaticClass())
);
if (!IsValid(SaveGame) || !IsValid(Player) || !IsValid(HealthComponent)) { return; }
SaveGame->PlayerLocation = Player->GetActorLocation();
SaveGame->Health = HealthComponent->GetHealth();
if (!UGameplayStatics::SaveGameToSlot(SaveGame, TEXT("Slot1"), 0)) { return; }

UMySaveGame* LoadedGame = Cast<UMySaveGame>(
    UGameplayStatics::LoadGameFromSlot(TEXT("Slot1"), 0)
);
if (!IsValid(LoadedGame)) { return; }
```

### Data Tables
```cpp
// Table is a loaded UDataTable with the matching row type.
if (!IsValid(Table)) { return; }
FMyRowStruct* Row = Table->FindRow<FMyRowStruct>(RowName, ContextString);
// Row may be null. Copy any data you need before changing the table.
TArray<FMyRowStruct*> AllRows;
Table->GetAllRows(ContextString, AllRows);

// Add row at runtime
FMyRowStruct NewRow;
NewRow.Value = 100;
Table->AddRow(RowName, NewRow);
```

### Curves
```cpp
UCurveFloat* Curve;

// Add key
FKeyHandle Handle = Curve->FloatCurve.AddKey(Time, Value);

// Set interpolation
Curve->FloatCurve.SetKeyInterpMode(Handle, RCIM_Cubic);
Curve->FloatCurve.SetKeyTangentMode(Handle, RCTM_Auto);

// Evaluate
float Result = Curve->GetFloatValue(Time);
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Build & Deployment

### Key Headers
| File | Purpose |
|------|---------|
| `Programs/UnrealBuildTool/` | UBT source |
| `Programs/AutomationTool/` | UAT source |
| `Developer/DesktopPlatform/Public/DesktopPlatformModule.h` | Platform utilities |

### Cooking and packaging

`UnrealEditor-Cmd` runs editor commandlets such as `Cook`. `BuildCookRun` is an Automation Tool command, not a C++ call or an editor commandlet. Use the target engine's help for the required build, platform and archive options. Cooking and packaging are not prerequisites for the [non-editor checks](testing-guide.md#unit-tests).

### Project Settings Access
```cpp
// Platform settings
UAndroidRuntimeSettings* AndroidSettings = GetMutableDefault<UAndroidRuntimeSettings>();
UWindowsTargetSettings* WindowsSettings = GetMutableDefault<UWindowsTargetSettings>();

// Packaging settings
UProjectPackagingSettings* PackSettings = GetMutableDefault<UProjectPackagingSettings>();
PackSettings->BuildConfiguration = EProjectPackagingBuildConfigurations::PPBC_Shipping;
PackSettings->bCompressed = true;
```

### Build Configuration

Example `DefaultGame.ini` fragment:

```ini
[/Script/UnrealEd.ProjectPackagingSettings]
BuildConfiguration=PPBC_Shipping
bCompressed=true
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Testing & Quality

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Core/Public/Misc/AutomationTest.h` | Test framework base |
| `Developer/AutomationController/Public/IAutomationControllerManager.h` | Test controller |
| `Developer/FunctionalTesting/Classes/FunctionalTest.h` | Functional tests |

### Automation Test Definition
```cpp
IMPLEMENT_SIMPLE_AUTOMATION_TEST(FMyTest, "Project.Category.TestName",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

bool FMyTest::RunTest(const FString& Parameters)
{
    // Arrange
    int32 A = 5;
    int32 B = 3;

    // Act
    int32 Result = A + B;

    // Assert
    TestEqual(TEXT("Addition works"), Result, 8);

    return true;
}
```

### Parameterized Automation Tests
```cpp
IMPLEMENT_COMPLEX_AUTOMATION_TEST(FMyComplexTest, "Project.Complex.Test",
    EAutomationTestFlags::EditorContext | EAutomationTestFlags::ProductFilter)

void FMyComplexTest::GetTests(TArray<FString>& OutBeautifiedNames,
    TArray<FString>& OutTestCommands) const
{
    OutBeautifiedNames.Add("TestCase1");
    OutTestCommands.Add("Param1");
    OutBeautifiedNames.Add("TestCase2");
    OutTestCommands.Add("Param2");
}

bool FMyComplexTest::RunTest(const FString& Parameters)
{
    // Parameters contains the test command
    return true;
}
```

### Functional Tests (In-World)
```cpp
UCLASS()
class AFunctionalTest_MyFeature : public AFunctionalTest
{
    virtual void PrepareTest() override;
    virtual void StartTest() override;

    // Call when done
    void OnTestComplete()
    {
        FinishTest(EFunctionalTestResult::Succeeded, "Test passed");
    }
};
```

### Running Tests
```bash
# Command line
UnrealEditor-Cmd.exe MyProject.uproject -ExecCmds="Automation RunTests Project"

# Gauntlet (CI)
RunUAT.bat RunUnreal -project=MyProject -test=UE.EditorAutomation -RunTest=Project.Category -platform=Win64
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Editor Utilities

### Key Headers
| File | Purpose |
|------|---------|
| `Editor/Blutility/Classes/EditorUtilityWidget.h` | Editor utility widget |
| `Editor/Blutility/Classes/EditorUtilityBlueprint.h` | Editor utility BP |
| `Editor/Blutility/Classes/AssetActionUtility.h` | Asset actions |
| `Editor/Blutility/Classes/ActorActionUtility.h` | Actor actions |
| `Editor/Blutility/Classes/EditorUtilityTask.h` | Background tasks |

### Editor Utility Widget
```cpp
UEditorUtilityWidget* Widget;

// Run from C++
UEditorUtilitySubsystem* Subsystem = GEditor->GetEditorSubsystem<UEditorUtilitySubsystem>();
Subsystem->SpawnAndRegisterTab(WidgetBlueprint);
```

### Asset/Actor Actions
```cpp
// Asset action (right-click menu)
UCLASS()
class UMyAssetAction : public UAssetActionUtility
{
    UFUNCTION(CallInEditor, Category = "MyTools")
    void ProcessSelectedAssets();
};

// Actor action (right-click on actors)
UCLASS()
class UMyActorAction : public UActorActionUtility
{
    UFUNCTION(CallInEditor, Category = "MyTools")
    void ProcessSelectedActors();
};
```

### Editor Utility Task (Background)
```cpp
UCLASS()
class UMyEditorTask : public UEditorUtilityTask
{
    virtual void BeginExecution() override;
    virtual void CancelRequested() override;

    // Call FinishExecutingTask() when done
};
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Additional Gameplay Systems

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Engine/Classes/Components/TimelineComponent.h` | Timeline component |
| `Runtime/Engine/Classes/Components/DirectionalLightComponent.h` | Sun for time of day |
| `Runtime/Engine/Public/SubtitleManager.h` | Subtitle display |
| `Runtime/Engine/Classes/Kismet/GameplayStatics.h` | General gameplay |

### Quest System Pattern (Custom)
```cpp
USTRUCT(BlueprintType)
struct FQuestObjective
{
    UPROPERTY(EditDefaultsOnly)
    FName ObjectiveID;

    UPROPERTY(EditDefaultsOnly)
    FText Description;

    UPROPERTY(BlueprintReadWrite)
    int32 CurrentProgress = 0;

    UPROPERTY(EditDefaultsOnly)
    int32 RequiredProgress = 1;

    bool IsComplete() const { return CurrentProgress >= RequiredProgress; }
};

UCLASS()
class UQuestDataAsset : public UPrimaryDataAsset
{
    UPROPERTY(EditDefaultsOnly)
    FName QuestID;

    UPROPERTY(EditDefaultsOnly)
    TArray<FQuestObjective> Objectives;

    UPROPERTY(EditDefaultsOnly)
    TArray<UQuestDataAsset*> Prerequisites;
};
```

### Time of Day System
```cpp
// Rotate directional light for sun
ADirectionalLight* Sun;
FRotator SunRotation = FRotator(-45.f + (TimeOfDay * 180.f / 24.f), 0.f, 0.f);
Sun->SetActorRotation(SunRotation);

// Update sky atmosphere: the directional light says it is the atmosphere's sun
USkyAtmosphereComponent* SkyAtmo;
Cast<UDirectionalLightComponent>(Sun->GetLightComponent())->SetAtmosphereSunLight(true);
SkyAtmo->MarkRenderStateDirty();

// Update sky light (recapture)
USkyLightComponent* SkyLight;
SkyLight->RecaptureSky();
```

### Dialogue System Pattern
```cpp
USTRUCT(BlueprintType)
struct FDialogueNode
{
    UPROPERTY(EditDefaultsOnly)
    FText SpeakerName;

    UPROPERTY(EditDefaultsOnly)
    FText DialogueText;

    UPROPERTY(EditDefaultsOnly)
    USoundWave* VoiceOver;

    UPROPERTY(EditDefaultsOnly)
    TArray<FDialogueChoice> Choices;

    UPROPERTY(EditDefaultsOnly)
    FName NextNodeID;  // If no choices
};
```

### Subtitle Manager
```cpp
FSubtitleManager* SubMgr = FSubtitleManager::GetSubtitleManager();

// Queue a subtitle: a cue carries its text and the time it starts
FSubtitleCue Cue;
Cue.Text = LOCTEXT("Subtitle", "Hello, world!");
Cue.Time = 0.f;
TArray<FSubtitleCue> Cues;
Cues.Add(Cue);
// SubtitleID, Priority (0 is not shown), bManualWordWrap, bSingleLine, SoundDuration, cues, InStartTime, InCurrentTime
// (InCurrentTime is the audio clock now: cue times are counted from it)
SubMgr->QueueSubtitles(1, 1.f, false, false, 3.f, Cues, 0.f, GetWorld()->GetAudioTimeSeconds());
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Third-Party Plugin Integration

### Quixel Bridge (Megascans)
**Location**: `Plugins/Bridge/`
```cpp
// Assets imported via Bridge app automatically
// The source-file data of an imported mesh (editor builds; the Bridge plugin adds no import data class of its own):
UAssetImportData* ImportData = StaticMesh->GetAssetImportData();
```

### MetaHuman
**Location**: `Plugins/MetaHuman/` from 5.7 to 5.9 (`Plugins/Experimental/MetaHuman/` on 5.5; no MetaHuman plugin ships with 5.0)
```cpp
// The MetaHuman component (MetaHumanSDK): UMetaHumanComponentUE, from UMetaHumanComponentBase
UMetaHumanComponentUE* MetaHuman;

// A MetaHuman's meshes are skeletal meshes: force a LOD on each
USkeletalMeshComponent* Face;
Face->SetForcedLOD(1);  // 1 = LOD 0, the highest quality; 0 = automatic

// DNA integration for procedural heads
// Requires RigLogic plugin
```

### Audio Middleware (Wwise/FMOD Integration Pattern)
```cpp
// Wwise (separate plugin)
#include "AkGameplayStatics.h"
UAkGameplayStatics::PostEvent(SoundEvent, Actor);
UAkGameplayStatics::SetRTPCValue(RTPCName, Value, Actor);
UAkGameplayStatics::SetState(StateGroup, State);
UAkGameplayStatics::SetSwitch(SwitchGroup, SwitchState, Actor);

// FMOD (separate plugin)
#include "FMODBlueprintStatics.h"
UFMODBlueprintStatics::PlayEvent2D(Event, bAutoPlay);
UFMODBlueprintStatics::SetGlobalParameterByName(Name, Value);
```

### Live Link (MoCap/Animation)
**Location**: `Plugins/Animation/LiveLink/`
```cpp
ILiveLinkClient* Client = &IModularFeatures::Get().GetModularFeature<ILiveLinkClient>(
    ILiveLinkClient::ModularFeatureName
);

// Available sources
TArray<FGuid> SourceGuids = Client->GetSources();

// Evaluate frame
FLiveLinkSubjectFrameData FrameData;
Client->EvaluateFrame_AnyThread(SubjectName, ULiveLinkAnimationRole::StaticClass(), FrameData);

// Get skeleton data
const FLiveLinkSkeletonStaticData* StaticData = FrameData.StaticData.Cast<FLiveLinkSkeletonStaticData>();
const FLiveLinkAnimationFrameData* FrameAnimData = FrameData.FrameData.Cast<FLiveLinkAnimationFrameData>();
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Virtual Production

### Key Locations
- nDisplay: `Plugins/Runtime/nDisplay/`
- Live Link: `Plugins/Animation/LiveLink/`
- DMX: `Plugins/VirtualProduction/DMX/`
- Stage Monitoring: `Plugins/VirtualProduction/StageMonitoring/`

### Key Headers
| File | Purpose |
|------|---------|
| `nDisplay/Source/DisplayCluster/Public/DisplayClusterRootActor.h` | nDisplay root |
| `nDisplay/Source/DisplayClusterConfiguration/Public/DisplayClusterConfigurationTypes_ICVFX.h` | ICVFX config |
| `LiveLink/Source/LiveLink/Public/LiveLinkClient.h` | Live Link client |
| `DMXRuntime/Public/Library/DMXLibrary.h` | DMX library |
| `StageMonitor/Public/IStageMonitor.h` | Stage monitoring |

### nDisplay
```cpp
ADisplayClusterRootActor* RootActor;

// Get managers via module
IDisplayCluster& Cluster = IDisplayCluster::Get();
IDisplayClusterRenderManager* RenderMgr = Cluster.GetRenderMgr();
IDisplayClusterClusterManager* ClusterMgr = Cluster.GetClusterMgr();

// Configuration data
UDisplayClusterConfigurationData* Config = RootActor->GetConfigData();
```

### ICVFX (In-Camera VFX)
```cpp
// Access ICVFX camera settings: they are on the ICVFX camera component, not in the stage settings
UDisplayClusterICVFXCameraComponent* ICVFXCamera;
FDisplayClusterConfigurationICVFX_CameraSettings& CamSettings = ICVFXCamera->CameraSettings;

CamSettings.bEnable = true;
CamSettings.RenderSettings.GenerateMips.bAutoGenerateMips = true;

// Light cards
Config->StageSettings.Lightcard.bEnable = true;
```

### Live Link
```cpp
ILiveLinkClient* Client = &IModularFeatures::Get().GetModularFeature<ILiveLinkClient>(
    ILiveLinkClient::ModularFeatureName
);

// Get subject data
FLiveLinkSubjectFrameData FrameData;
Client->EvaluateFrame_AnyThread(SubjectName, Role, FrameData);

// Push data from custom source
Client->PushSubjectFrameData_AnyThread(SubjectKey, MoveTemp(FrameData.FrameData));  // takes the FLiveLinkFrameDataStruct
```

### DMX
```cpp
UDMXLibrary* Library;

// Get fixture patches
TArray<UDMXEntityFixturePatch*> Patches = Library->GetEntitiesTypeCast<UDMXEntityFixturePatch>();

// Send DMX
for (UDMXEntityFixturePatch* Patch : Patches)
{
    TMap<FDMXAttributeName, int32> AttributeValues;  // by attribute name, not by raw channel
    AttributeValues.Add(FDMXAttributeName(FName(TEXT("Dimmer"))), 255);
    Patch->SendDMX(AttributeValues);
}
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## XR (VR/AR/MR)

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/HeadMountedDisplay/Public/IXRTrackingSystem.h` | XR tracking |
| `Runtime/HeadMountedDisplay/Public/MotionControllerComponent.h` | Motion controllers |
| `Plugins/Runtime/OpenXR/Source/OpenXRHMD/Public/*.h` | OpenXR |
| `Plugins/Runtime/XRBase/Source/XRBase/Public/XRMotionControllerBase.h` | Controller base (in `Runtime/HeadMountedDisplay/Public/` on 5.0) |

### XR Tracking
```cpp
IXRTrackingSystem* XRSystem = GEngine->XRSystem.Get();

// Get HMD position/rotation
FQuat Orientation;
FVector Position;
XRSystem->GetCurrentPose(IXRTrackingSystem::HMDDeviceId, Orientation, Position);

// Check XR enabled
bool bIsXR = XRSystem && XRSystem->IsHeadTrackingAllowed();
```

### Motion Controllers
```cpp
UMotionControllerComponent* LeftHand;
LeftHand->MotionSource = FXRMotionControllerBase::LeftHandSourceId;
// The device model: UE 5.0 has LeftHand->bDisplayDeviceModel; later engines show it with a child
// UXRDeviceVisualizationComponent (XRBase plugin): Visual->bIsVisualizationActive = true;

// Get grip/aim pose
FVector GripLocation = LeftHand->GetComponentLocation();
FRotator GripRotation = LeftHand->GetComponentRotation();
```

### OpenXR Actions
```cpp
// Via Enhanced Input (recommended)
UInputAction* GrabAction;
// Bind to XR controller input in Input Mapping Context
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Online Services

### Plugin Location
`Plugins/Online/OnlineSubsystem*/`

### Key Headers
| File | Purpose |
|------|---------|
| `Plugins/Online/OnlineSubsystem/Source/Public/OnlineSubsystem.h` | OSS base |
| `Plugins/Online/OnlineSubsystem/Source/Public/Interfaces/*.h` | All interfaces |
| `Plugins/Online/OnlineSubsystemEOS/Source/OnlineSubsystemEOS/Public/*.h` | Epic Online Services |

### Online Subsystem Access
```cpp
IOnlineSubsystem* OSS = IOnlineSubsystem::Get();

// Session interface
IOnlineSessionPtr Sessions = OSS->GetSessionInterface();

// Friends interface
IOnlineFriendsPtr Friends = OSS->GetFriendsInterface();

// Leaderboards
IOnlineLeaderboardsPtr Leaderboards = OSS->GetLeaderboardsInterface();

// Achievements
IOnlineAchievementsPtr Achievements = OSS->GetAchievementsInterface();
```

### Session Management
```cpp
IOnlineSessionPtr Sessions = OSS->GetSessionInterface();

// Create session
FOnlineSessionSettings Settings;
Settings.bIsLANMatch = false;
Settings.NumPublicConnections = 4;
Settings.bShouldAdvertise = true;
Sessions->CreateSession(LocalPlayerNum, SessionName, Settings);

// Find sessions
TSharedRef<FOnlineSessionSearch> Search = MakeShared<FOnlineSessionSearch>();
Search->MaxSearchResults = 20;
Sessions->FindSessions(LocalPlayerNum, Search);

// Join session
Sessions->JoinSession(LocalPlayerNum, SessionName, SearchResult);
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## AI & NPC Plugins

### Mass Entity/AI (Crowd Simulation)
**Location**: `Plugins/Runtime/MassGameplay/`

### Key Concepts
| Concept | Description |
|---------|-------------|
| `FMassFragment` | Data component (struct) |
| `UMassProcessor` | System that operates on fragments |
| `FMassEntityHandle` | Lightweight entity reference |
| `UMassEntityConfigAsset` | Entity template |

### Mass Entity Creation
```cpp
// The entity manager does the work (on UE 5.0 these functions were on UMassEntitySubsystem itself)
FMassEntityManager& EntityManager = World->GetSubsystem<UMassEntitySubsystem>()->GetMutableEntityManager();

// Create archetype
FMassArchetypeHandle Archetype = EntityManager.CreateArchetype(
    {FTransformFragment::StaticStruct(), FAgentRadiusFragment::StaticStruct()}
);

// Spawn entities
TArray<FMassEntityHandle> Entities;
EntityManager.BatchCreateEntities(Archetype, 1000, Entities);

// Set fragment data
for (FMassEntityHandle& Entity : Entities)
{
    FTransformFragment& Transform = EntityManager.GetFragmentDataChecked<FTransformFragment>(Entity);
    Transform.SetTransform(FTransform::Identity);
}
```

### Mass Processor Pattern
```cpp
UCLASS()
class UMyMassProcessor : public UMassProcessor
{
protected:
    // UE 5.6 and later; before it the override is ConfigureQueries() with no argument
    virtual void ConfigureQueries(const TSharedRef<FMassEntityManager>& EntityManager) override
    {
        EntityQuery.AddRequirement<FTransformFragment>(EMassFragmentAccess::ReadWrite);
        EntityQuery.AddRequirement<FMassVelocityFragment>(EMassFragmentAccess::ReadOnly);
    }

    virtual void Execute(FMassEntityManager& EntityManager, FMassExecutionContext& Context) override
    {
        EntityQuery.ForEachEntityChunk(EntityManager, Context,
            [](FMassExecutionContext& Context)
        {
            // Process entities in chunk
        });
    }
};
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Streaming & Distribution

### Pixel Streaming
**Location**: `Plugins/Media/PixelStreaming/`
```cpp
// Enable via project settings or command line
// -PixelStreamingIP=0.0.0.0 -PixelStreamingPort=8888

// Input component: the class is UPixelStreamingInput (PixelStreamingInputComponent.h). It receives the
// browser's messages (OnInputEvent) and answers them; mouse and touch input come from the player page
UPixelStreamingInput* PSInput;
PSInput->SendPixelStreamingResponse(Response);
```

### Remote Control API
**Location**: `Plugins/VirtualProduction/RemoteControl/`
```cpp
// Expose property
URemoteControlPreset* Preset;
Preset->ExposeProperty(Object, FRCFieldPathInfo(PropertyName), FRemoteControlPresetExposeArgs(DisplayName, FGuid()));

// Expose function
Preset->ExposeFunction(Object, Object->FindFunction(FunctionName), FRemoteControlPresetExposeArgs(DisplayName, FGuid()));

// Web server runs on port 30010 by default
// REST API: PUT /remote/object/property, with ObjectPath and PropertyName in the JSON body
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Utility Plugins

### Editor scripting

Unreal's Python Editor Script Plugin is separate from the native MCP gateway. For EngineWire operations, use `inspect.get_selected_actors`, `control_actor.spawn` or `asset.duplicate` and check the specific contract with `describe`. A new handler must use the plugin's authorization, path and save checks; see [Security and receipts](security-and-receipts.md).

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Accessibility System

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Engine/Public/SubtitleManager.h` | Subtitle display |
| `Runtime/Slate/Public/Widgets/Accessibility/*.h` | Accessible widgets |
| `Runtime/ApplicationCore/Public/GenericPlatform/Accessibility/GenericAccessibleInterfaces.h` | Accessible widget interfaces (the screen reader itself is the SlateScreenReader plugin) |

### Colorblind Filters
```cpp
// Slate's colour vision filter. EColorVisionDeficiency: NormalVision, Deuteranope, Protanope, Tritanope
// (Type, Severity 0.0 to 1.0, CorrectDeficiency, ShowCorrectionWithDeficiency): CorrectDeficiency true shifts colours
// for a player who has the deficiency; false shows everyone what the deficiency looks like
UWidgetBlueprintLibrary::SetColorVisionDeficiencyType(EColorVisionDeficiency::Deuteranope, 1.0f, true, false);
```

### Subtitle System
```cpp
FSubtitleManager* SubMgr = FSubtitleManager::GetSubtitleManager();

// Queue subtitles: each cue carries its text and the time it starts (the manager has no brush or text-size setters)
TArray<FSubtitleCue> Subtitles;
FSubtitleCue Sub;
Sub.Text = LOCTEXT("Line1", "Hello, player!");
Sub.Time = 0.f;
Subtitles.Add(Sub);

// SubtitleID, Priority (0 is not shown), bManualWordWrap, bSingleLine, SoundDuration, cues, InStartTime, InCurrentTime
// (InCurrentTime is the audio clock now: cue times are counted from it)
SubMgr->QueueSubtitles(SubtitleID, 1.f, false, false, Duration, Subtitles, 0.f, GetWorld()->GetAudioTimeSeconds());
```

### Accessibility Settings Pattern
```cpp
UCLASS(Config=Game)
class UAccessibilitySettings : public UDeveloperSettings
{
    UPROPERTY(Config, EditAnywhere)
    bool bEnableSubtitles = true;

    UPROPERTY(Config, EditAnywhere)
    float SubtitleScale = 1.0f;

    UPROPERTY(Config, EditAnywhere)
    bool bHighContrastMode = false;

    UPROPERTY(Config, EditAnywhere)
    EColorVisionDeficiency ColorBlindMode = EColorVisionDeficiency::NormalVision;

    UPROPERTY(Config, EditAnywhere)
    bool bReducedMotion = false;
};
```

### Input Remapping
```cpp
// Enhanced Input supports runtime rebinding
UEnhancedInputLocalPlayerSubsystem* Subsystem = ULocalPlayer::GetSubsystem<UEnhancedInputLocalPlayerSubsystem>(PC->GetLocalPlayer());

// Get all mappings (not in UE 5.0)
TArray<FEnhancedActionKeyMapping> Mappings = Subsystem->GetAllPlayerMappableActionKeyMappings();

// Remap action through the user settings (UE 5.0 had Subsystem->AddPlayerMappedKey(ActionName, NewKey) instead).
// GetUserSettings() is null unless Enable User Settings is on in the Enhanced Input project settings
if (UEnhancedInputUserSettings* UserSettings = Subsystem->GetUserSettings())
{
    FMapPlayerKeyArgs Args;
    Args.MappingName = ActionName;
    Args.NewKey = NewKey;
    FGameplayTagContainer FailureReason;
    UserSettings->MapPlayerKey(Args, FailureReason);
}
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Modding & UGC System

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/PakFile/Public/IPlatformFilePak.h` | Pak file interface |
| `Runtime/Core/Public/Misc/Paths.h` | Content paths |
| `Runtime/AssetRegistry/Public/AssetRegistry/IAssetRegistry.h` | Asset discovery |

### Pak File Loading

Do not cast the active platform file to `FPakPlatformFile`: it can be a different file layer. A mounted archive does not automatically create a `/Game/Mods/` package root. The content needs the correct mount point, compatible cooked data and a way for the asset registry to discover the packages. EngineWire's project-file and content-path checks still apply.

### Dynamic Asset Loading
```cpp
// Example only: assumes /Game/Mods is already an accessible content path.
IAssetRegistry& AssetRegistry = FModuleManager::LoadModuleChecked<FAssetRegistryModule>(TEXT("AssetRegistry")).Get();
TArray<FAssetData> ModAssets;
AssetRegistry.GetAssetsByPath(FName(TEXT("/Game/Mods")), ModAssets, true);
// Empty results and failed loads both need handling.
UObject* Asset = ModAssets.Num() > 0 ? ModAssets[0].GetAsset() : nullptr;
```

### Mod Manifest Pattern
```cpp
USTRUCT(BlueprintType)
struct FModManifest
{
    UPROPERTY()
    FString ModName;

    UPROPERTY()
    FString Version;

    UPROPERTY()
    FString Author;

    UPROPERTY()
    TArray<FString> Dependencies;

    UPROPERTY()
    FString EntryPointClass;  // Blueprint class to spawn
};

// Load manifest from JSON in pak
FString ManifestPath = FPaths::Combine(ModMountPoint, TEXT("manifest.json"));
FString JsonString;
FFileHelper::LoadFileToString(JsonString, *ManifestPath);
FJsonObjectConverter::JsonObjectStringToUStruct(JsonString, &Manifest);
```

### Steam Workshop Integration Pattern
```cpp
// Via Online Subsystem Steam
IOnlineSubsystem* OSS = IOnlineSubsystem::Get(STEAM_SUBSYSTEM);
if (OSS)
{
    // Workshop item operations via SteamAPI
    // Requires Steamworks SDK integration
}
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Chaos Physics (Destruction, Vehicles, Cloth)

### Key Headers
| File | Purpose |
|------|---------|
| `Runtime/Experimental/Chaos/Public/GeometryCollection/GeometryCollection.h` | `FGeometryCollection`: the destruction data (transforms, geometry, hierarchy) |
| `Runtime/Experimental/GeometryCollectionEngine/Public/GeometryCollection/GeometryCollectionObject.h` | `UGeometryCollection`: the asset |
| `Runtime/Experimental/GeometryCollectionEngine/Public/GeometryCollection/GeometryCollectionActor.h` | Actor wrapper for destruction |
| `Runtime/Experimental/GeometryCollectionEngine/Public/GeometryCollection/GeometryCollectionComponent.h` | Simulation and damage handling |
| `Plugins/Experimental/Fracture/Source/FractureEngine/Public/FractureEngineFracturing.h` | Fracturing operations API |
| `Plugins/Experimental/ChaosVehiclesPlugin/Source/ChaosVehicles/Public/ChaosWheeledVehicleMovementComponent.h` | Vehicle movement |
| `Runtime/ClothingSystemRuntimeCommon/Public/ClothingAsset.h` | Cloth asset definition |
| `Runtime/Experimental/FieldSystem/Source/FieldSystemEngine/Public/Field/FieldSystemComponent.h` | Physics fields/forces |

### Geometry Collection & Destruction
```cpp
// Core components
UGeometryCollection* Collection;      // Rest state and hierarchy
UGeometryCollectionComponent* Comp;   // Manages simulation

// Triggering destruction via Strain
Comp->ApplyExternalStrain(ItemIndex, Location, Radius, PropagationDepth, PropagationFactor, Strain);

// Triggering via Physics Fields
Comp->ApplyPhysicsField(bEnabled, TargetType, MetaData, FieldNode);

// Anchoring pieces (static foundation)
Comp->SetAnchoredByIndex(Index, bAnchored);
Comp->SetAnchoredByBox(Box, bAnchored);
```

### Fracturing API (FFractureEngineFracturing)
```cpp
// Fracturing methods - all static functions
FFractureEngineFracturing::VoronoiFracture(...);  // Point-based fracturing
FFractureEngineFracturing::PlaneCutter(...);      // Slicing by planes
FFractureEngineFracturing::SliceCutter(...);      // Uniform slicing
FFractureEngineFracturing::BrickCutter(...);      // Brick-like patterns
FFractureEngineFracturing::MeshCutter(...);       // Custom mesh "cookie cutter"
```

### Chaos Vehicles
```cpp
UChaosWheeledVehicleMovementComponent* VehicleComp;

// Wheel setup
TArray<FChaosWheelSetup> WheelSetups;

// Mechanical configuration structs
FVehicleEngineConfig Engine;        // Torque curves, max RPM, MOI
FVehicleDifferentialConfig Diff;    // AWD/FWD/RWD splits
FVehicleTransmissionConfig Trans;   // Automatic/Manual, gear ratios
FVehicleSteeringConfig Steering;    // Ackermann, Angle Ratio modes

// Initialize physics vehicle
VehicleComp->CreatePhysicsVehicle();  // Creates UChaosWheeledVehicleSimulation
```

### Chaos Cloth
```cpp
// Cloth asset binding
UClothingAssetCommon* ClothAsset;
ClothAsset->BindToSkeletalMesh(SkeletalMesh, LODIndex, SectionIndex, 0);  // last: the cloth asset's LOD (editor builds)

// Configuration via ClothConfigs map
TMap<FName, TObjectPtr<UClothConfigBase>> ClothConfigs;

// Chaos-specific config (from ChaosCloth plugin)
UChaosClothConfig* Config;
Config->DampingCoefficient;
Config->EdgeStiffnessWeighted;  // weighted {Low, High}; BendingStiffnessWeighted beside it
Config->CollisionThickness;
Config->GravityScale;
```

### Field System (Forces & Impulses)
```cpp
UFieldSystemComponent* FieldComp;

// Persistent fields (long-running forces like gravity wells)
FieldComp->AddPersistentField(bEnabled, TargetType, MetaData, FieldNode);

// Transient fields (one-shot impulses like explosions)
FieldComp->ApplyPhysicsField(bEnabled, TargetType, MetaData, FieldNode);

// Specific helpers
FieldComp->ApplyRadialForce(bEnabled, Location, Strength);
FieldComp->ApplyRadialVectorFalloffForce(bEnabled, Location, Radius, Strength);
FieldComp->ApplyLinearForce(bEnabled, Direction, Strength);
FieldComp->ApplyStayDynamicField(bEnabled, Location, Radius);  // Force kinematic → dynamic
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Implementation Notes

### Editor vs Runtime
- EngineWire's asset-authoring handlers are editor code. A `WITH_EDITOR` guard does not add module dependencies or make an editor API available in a game build.
- See [EngineWire Runtime](../plugins/EngineWireRuntime/README.md) for the separate game plugin's limited interface.

### Thread Safety
- Use the [subsystem request queue](../plugins/EngineWire/Source/EngineWire/Private/Core/AGENTS.md) for editor work. Do not access editor objects from a socket thread.
- Scheduling a game-thread callback does not by itself preserve object lifetime or the caller's authorization. Use the plugin's [latent work and transaction rules](editor-plugin-extension.md#threads).

### Garbage Collection
- Use a reflected strong reference for objects the owner must keep alive. Use `TWeakObjectPtr` for non-owning references and check validity again before use.
- If a code path calls `AddToRoot()`, it also needs a matching `RemoveFromRoot()` on every exit, including cancellation.

### Error Handling Pattern
```cpp
if (!IsValid(Object))
{
    UE_LOG(LogEngineWireSubsystem, Error, TEXT("Invalid object"));
    SendStandardErrorResponse(this, Socket, RequestId, TEXT("INVALID_ARGUMENT"), TEXT("Invalid object"));
    return true;  // the request was answered
}
```

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

## Quick Reference: Module Dependencies

These are module names to investigate, not a list to paste into a build file. Check the owning module's `Build.cs`, optional-plugin gates and [module boundaries](../plugins/EngineWire/AGENTS.md) before adding a dependency.

| Feature Area | Related Modules |
|--------------|------------------|
| Geometry | GeometryScriptingCore |
| Skeletal Mesh | Engine, SkeletalMeshUtilitiesCommon |
| Material Authoring | Engine, MaterialEditor (Editor) |
| Texture Authoring | Engine, ImageCore |
| Animation Authoring | Engine, ControlRig, IKRig |
| Audio Authoring | Engine, AudioMixer, MetasoundEngine |
| Niagara Authoring | Niagara, NiagaraCore |
| GAS | GameplayAbilities, GameplayTags |
| Character | Engine |
| Combat | Engine |
| AI | AIModule, StateTreeModule |
| Inventory | Engine, AssetRegistry |
| Interaction | Engine |
| UMG | UMG, UMGEditor (Editor) |
| Networking | Engine (NetDriver) |
| Game Framework | Engine |
| Sessions | Engine |
| World and Volumes | Engine, WorldPartitionEditor (Editor) |
| Navigation | NavigationSystem, AIModule |
| Splines | Engine |
| PCG | PCG |
| Landscape and Foliage | Landscape, Foliage |
| Lighting and Rendering | Engine, Renderer |
| Sequencer | LevelSequence, MovieScene, MovieRenderPipelineCore |
| Data | Engine |
| Build | DesktopPlatform, TargetPlatform |
| Testing | AutomationController, FunctionalTesting |
| Editor Utilities | Blutility (Editor) |
| Gameplay | Engine |
| Plugins | Bridge, LiveLink, (External: Wwise, FMOD) |
| Virtual Production | DisplayCluster, LiveLink, DMXRuntime |
| XR | HeadMountedDisplay, OpenXRHMD |
| Mass AI | MassEntity, MassCommon, MassSpawner, MassRepresentation (modules of the MassGameplay plugin) |
| Online | OnlineSubsystem, OnlineSubsystemUtils |
| Streaming | PixelStreaming, RemoteControl |
| Utility | PythonScriptPlugin |
| Chaos Physics | Chaos, GeometryCollectionEngine, ChaosVehicles, ChaosCloth, FieldSystemEngine |
| Accessibility | Engine, Slate |
| Modding | PakFile, AssetRegistry |

<p align="right"><sub><a href="#find-the-shelf">Back to the shelves</a></sub></p>

*Original baseline: UE 5.6. Consult the target engine's API and the owning EngineWire module for current signatures.*
