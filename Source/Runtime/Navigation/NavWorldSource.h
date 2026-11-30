#pragma once

#include "Navigation/NavigationSystem.h"

class UWorld;

// Collects NavMesh input from what is placed in a world, so callers (level load, editor
// command) do not have to know about landscape components.
namespace NavWorldSource
{
	// Merges every ULandscapeComponent in every level of World into one terrain mesh in world
	// space (OutTerrain.WorldTransform = Identity). Returns the number of components used.
	int32 CollectLandscape(const UWorld& World, FNavSourceMesh& OutTerrain);
}
