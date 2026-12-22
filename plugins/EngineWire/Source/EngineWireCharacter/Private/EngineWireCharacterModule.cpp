// Copyright (c) 2025 EngineWire Contributors
//
// The Character domain pack (v2 L3): the groom actions (verify_groom, make_groom, bind_groom), the Mutable
// customizable object actions (verify_customizable_object, make_customizable_object) and the facial animation actions
// (verify_facial_animation, clean_facial_animation, retarget_facial_animation, make_lipsync, bake_facial_layers), auto-rigging (solve_skin_weights,
// fit_skeleton, audit_skin_weights, assemble_modular_rig) ragdolls (compile_ragdoll, prove_ragdoll) and locomotion (audit_locomotion, compile_foot_lock, compile_physics_animation) and stylized rigging (compile_stylized_rig, compile_squash_stretch, verify_stylized_rom) it adds to animation_physics,
// and hard-surface modeling (compile_hard_surface, audit_hard_surface) and sculpting and baking (compile_sculpt, bake_mesh_maps) it adds to manage_geometry. EngineWire's StartupModule loads this module.
// The groom, Mutable, texture graph and RigLogic actions link their plugins, so they run in the EngineWireGroom,
// EngineWireMutable, EngineWireTextureGraph and EngineWireRigLogic bridge plugins; this pack refuses them while that
// bridge is off.

#include "Bake/McpBake.h"
#include "Facial/McpFacial.h"
#include "Facial/McpFacialActing.h"
#include "HardSurface/McpHardSurfaceActions.h"
#include "Locomotion/McpLocomotionClip.h"
#include "PhysAnim/McpPhysAnim.h"
#include "Ragdoll/McpRagdollActions.h"
#include "Rig/McpAutoRigActions.h"
#include "Sculpt/McpSculpt.h"
#include "Stylized/McpStylized.h"
#include "McpActionPack.h"
#include "McpCharWork.h"
#include "Modules/ModuleManager.h"

class FEngineWireCharacterModule final : public IModuleInterface
{
public:
	virtual void StartupModule() override
	{
		AnimationPhysics.Register();
		Geometry.Register();
	}
	virtual void ShutdownModule() override
	{
		// Compiles still running stop and answer before the code they run goes.
		McpCharWork::Drain();
		AnimationPhysics.Unregister();
		Geometry.Unregister();
	}

private:
	FMcpActionPack AnimationPhysics{TEXT("animation_physics"), {
		{TEXT("verify_groom"), nullptr, {TEXT("HairStrands")}, TEXT("EngineWireGroom")},
		{TEXT("make_groom"), nullptr, {TEXT("HairStrands")}, TEXT("EngineWireGroom")},
		{TEXT("bind_groom"), nullptr, {TEXT("HairStrands")}, TEXT("EngineWireGroom")},
		{TEXT("verify_customizable_object"), nullptr, {TEXT("Mutable")}, TEXT("EngineWireMutable")},
		{TEXT("make_customizable_object"), nullptr, {TEXT("Mutable")}, TEXT("EngineWireMutable")},
		{TEXT("verify_facial_animation"), &McpFacial::HandleVerifyFacialAnimation, {}},
		{TEXT("clean_facial_animation"), &McpFacial::HandleCleanFacialAnimation, {}},
		{TEXT("retarget_facial_animation"), &McpFacial::HandleRetargetFacialAnimation, {}},
		{TEXT("make_lipsync"), &McpFacial::HandleMakeLipSync, {}},
		{TEXT("bake_facial_layers"), &McpFacial::HandleBakeFacialLayers, {}},
		// Auto-rigging: medial-axis joints, bounded biharmonic weights and the ROM sweep that proves them.
		{TEXT("solve_skin_weights"), &McpAutoRig::HandleSolveSkinWeights, {}},
		{TEXT("fit_skeleton"), &McpAutoRig::HandleFitSkeleton, {}},
		{TEXT("audit_skin_weights"), &McpAutoRig::HandleAuditSkinWeights, {}},
		{TEXT("assemble_modular_rig"), &McpAutoRig::HandleAssembleModularRig, {TEXT("ControlRig")}},
		// Ragdolls: bodies, masses, joints and profiles compiled from the skin, proved in a headless Chaos scene.
		{TEXT("compile_ragdoll"), &McpRagdoll::HandleCompileRagdoll, {}},
		{TEXT("prove_ragdoll"), &McpRagdoll::HandleProveRagdoll, {}},
		// Locomotion: the world-space foot-skate and polar coverage oracle, and the foot lock solved through Full Body IK.
		{TEXT("audit_locomotion"), &McpLocomotion::HandleAuditLocomotion, {}},
		{TEXT("compile_foot_lock"), &McpLocomotion::HandleCompileFootLock, {TEXT("IKRig")}},
		// Physics-driven animation: the clip through the physical animation component under the Jury bound, hits baked in.
		{TEXT("compile_physics_animation"), &McpPhysAnim::HandleCompilePhysicsAnimation, {}},
		{TEXT("compile_stylized_rig"), &McpStylized::HandleCompileStylizedRig, {}},
		{TEXT("compile_squash_stretch"), &McpStylized::HandleCompileSquashStretch, {}},
		{TEXT("verify_stylized_rom"), &McpStylized::HandleVerifyStylizedRom, {}},
		// MetaHuman rig performance: DNA joint behaviour pruned per LOD under an L_inf bound and the rig's checks, in the EngineWireRigLogic bridge.
		{TEXT("compile_rig_profile"), nullptr, {TEXT("RigLogic")}, TEXT("EngineWireRigLogic")},
		{TEXT("verify_rig_performance"), nullptr, {TEXT("RigLogic")}, TEXT("EngineWireRigLogic")},
		{TEXT("process_face_performance"), nullptr, {TEXT("MetaHuman")}, TEXT("EngineWireRigLogic")},
	}};
	// Hard-surface modeling: a CSG/SubD program evaluated through Manifold and proved against its exact SDF.
	FMcpActionPack Geometry{TEXT("manage_geometry"), {
		{TEXT("compile_hard_surface"), &McpHardSurface::HandleCompileHardSurface, {TEXT("GeometryScripting")}},
		{TEXT("audit_hard_surface"), &McpHardSurface::HandleAuditHardSurface, {TEXT("GeometryScripting")}},
		// Sculpting: a mesh solidified by winding number, strokes, Kuhn-tetrahedra extraction and Taubin smoothing.
		{TEXT("compile_sculpt"), &McpSculpt::HandleCompileSculpt, {TEXT("GeometryScripting")}},
		// Baking: six maps from a high mesh onto a low one's texel-equalized UDIM tiles, in the engine's tangent frame.
		{TEXT("bake_mesh_maps"), &McpBake::HandleBakeMeshMaps, {TEXT("GeometryScripting")}},
		// PBR texture graphs: a node DAG compiled into a Texture Graph, in the EngineWireTextureGraph bridge.
		{TEXT("compile_texture_graph"), nullptr, {TEXT("TextureGraph")}, TEXT("EngineWireTextureGraph")},
	}};
};

IMPLEMENT_MODULE(FEngineWireCharacterModule, EngineWireCharacter)
