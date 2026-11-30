#pragma once

#include "Navigation/NavigationSystem.h"

class UWorld;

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
}
