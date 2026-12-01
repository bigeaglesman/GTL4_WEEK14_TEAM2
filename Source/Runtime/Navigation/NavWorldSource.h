#pragma once

#include "Navigation/NavigationSystem.h"

class UWorld;
class ANavMeshDataActor;

// Collects NavMesh input from what is placed in a world, so callers (level load, editor
// command) do not have to know about landscape or static mesh components.
namespace NavWorldSource
{
	// Merges every ULandscapeComponent in every level of World into one terrain mesh in world
	// space (OutTerrain.WorldTransform = Identity). Returns the number of components used.
	int32 CollectLandscape(const UWorld& World, FNavSourceMesh& OutTerrain);

	// Nav relevance rule for one static mesh component. CollectStaticMeshes maps the component to:
	//  - bMovable = Mobility == Movable. The NavMesh is baked once, so anything that may move
	//    (simulated or kinematic) is left out; Static/Stationary are in. Same split the physics
	//    side uses to make a PxRigidStatic (FBodyInstance::ResolveBodyType).
	//  - bHasCollision = CollisionEnabled != NoCollision. A NoCollision mesh is walked through.
	//  - bEditorIcon: editor-only meshes (light arrows) are never level geometry.
	// Plain bools, inline: the rule is testable without the component headers (including them
	// emits UObject code that drags the physics libraries into the test harness link).
	inline bool AffectsNavigation(bool bMovable, bool bHasCollision, bool bEditorIcon)
	{
		return !bMovable && bHasCollision && !bEditorIcon;
	}

	// Appends a zero-copy FNavStaticMeshInstance (asset FStaticMeshData + component world matrix)
	// for every UStaticMeshComponent that passes AffectsNavigation and has at least one triangle.
	// The instances point into UStaticMesh assets: build before the assets are unloaded.
	// Returns the number of instances added.
	int32 CollectStaticMeshes(const UWorld& World, TArray<FNavStaticMeshInstance>& OutInstances);

	// ---- Step 9-1: editor build + .navdata save/load (Unreal: Build Paths + ARecastNavMesh serialization) ----

	// The level's ANavMeshDataActor (first one; a second one is reported and ignored). nullptr if none.
	ANavMeshDataActor* FindNavMeshActor(const UWorld& World);

	// Editor only (Build > Build Paths, NAV BUILD): collects the terrain + static meshes and builds one
	// NavMesh per agent of the level's ANavMeshDataActor, placing one with the default agents if the
	// level has none. Refuses game worlds (PIE/standalone restore the saved NavMesh, they never build).
	bool BuildForWorld(UWorld& World);

	// <Scene>.navdata next to ScenePath (same folder, same stem).
	FString GetNavDataPathForScene(const FString& ScenePath);

	// Scene save (FJsonArchive::SaveWorld, before the JSON is written): writes the world's NavMesh to
	// <Scene>.navdata and records the file name + input hash on the actor, so the JSON points at it.
	// No actor -> nothing to do. Not built -> the actor is saved with no file (load warns).
	void SaveForWorld(UWorld& World, const FString& ScenePath);

	// Scene load (FJsonArchive::LoadWorld, after the JSON is read; editor open, LoadMap, standalone):
	// reads the actor's .navdata into the world's FNavigationSystem without running Recast.
	// Missing/corrupt/old file -> no NavMesh + warning. Hash mismatch -> loaded + "needs rebuild" warning
	// (the file vs the actor always; vs the loaded geometry in editor worlds only, like Unreal).
	void LoadForWorld(UWorld& World, const FString& ScenePath);
}
