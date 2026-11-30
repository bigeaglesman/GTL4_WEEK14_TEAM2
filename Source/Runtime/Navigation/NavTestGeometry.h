#pragma once

#include "Navigation/NavigationSystem.h"

// Temporary NavMesh input until A's terrain (GetLOD0Mesh) is available.
// Generated in code (engine space: Z-up, cm) so every Recast stage has something to reject:
//
//   - Ground      : 40m x 40m flat plane at Z = 0, centered on the origin
//   - Gentle ramp : 30 deg  (< 44 deg MaxSlope) -> walkable, leads to a platform
//   - Steep ramp  : 60 deg  (> 44 deg MaxSlope) -> rejected by rcMarkWalkableTriangles
//   - Box         : 2m cube -> footprint eroded away; the top becomes an isolated island
//                   (unreachable from the ground -> PartialPath test target)
//   - Stairs      : 25cm risers (< 35cm StepHeight) -> climbable
//   - Ledge       : one 60cm step (> StepHeight) -> not climbable
//
// Winding: every triangle has cross(V1 - V0, V2 - V0).Z > 0 (counter-clockwise when
// looking down from +Z). FNavigationSystem converts this to an upward (+Y) normal in Recast space.
// Only closed surfaces that matter for walking are emitted (no undersides).
struct FNavTestGeometry
{
	static FNavSourceMesh CreateTestSourceMesh();
};
