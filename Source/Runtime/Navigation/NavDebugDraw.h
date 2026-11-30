#pragma once

#include "Core/Types.h"

class UWorld;
class FLineBatcher;

// D: temporary wireframe view of GetNavMeshDebugData, toggled by the "NAV SHOW" console command.
// Lets D check the NavMesh in the editor (Step 4) before B's filled overlay exists.
// B's overlay (semi-transparent fill + depth bias) replaces this; it is not part of the B/C contract.
namespace NavDebugDraw
{
	extern bool bShow;      // NAV SHOW 0|1
	extern int32 AgentIndex; // NAV SHOW 1 <AgentIndex>

	// Boundary edges (bright) first, then detail triangle edges (dim): if the shared
	// line budget overflows, the interior is what gets dropped.
	void Draw(const UWorld* World, FLineBatcher* Lines);
}
