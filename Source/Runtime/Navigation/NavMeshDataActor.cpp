#include "EnginePCH.h"
#include "Navigation/NavMeshDataActor.h"

#include "Components/SceneComponent.h"

#include <format>

FNavAgentConfig FNavAgentSettings::ToConfig() const
{
	FNavAgentConfig C;
	C.Name = Name;
	C.AgentRadius = AgentRadius;
	C.AgentHeight = AgentHeight;
	C.MaxSlopeDegrees = MaxSlopeDegrees;
	C.StepHeight = StepHeight;
	C.CellSize = CellSize;
	C.CellHeight = CellHeight;
	C.QueryExtent = QueryExtent;
	return C;
}

FNavAgentSettings FNavAgentSettings::FromConfig(const FNavAgentConfig& C)
{
	FNavAgentSettings S;
	S.Name = C.Name;
	S.AgentRadius = C.AgentRadius;
	S.AgentHeight = C.AgentHeight;
	S.MaxSlopeDegrees = C.MaxSlopeDegrees;
	S.StepHeight = C.StepHeight;
	S.CellSize = C.CellSize;
	S.CellHeight = C.CellHeight;
	S.QueryExtent = C.QueryExtent;
	return S;
}

ANavMeshDataActor::ANavMeshDataActor()
{
	// No mesh or icon: the NavMesh is drawn with NAV SHOW. A root is still needed for the outliner/gizmo.
	USceneComponent* Root = CreateDefaultSubobject<USceneComponent>("Root");
	SetRootComponent(Root);

	// Defaults for a newly placed actor. A loaded actor overwrites the array from the scene file.
	FNavAgentConfig Human;
	Human.Name = "Human"; // r=34, h=144 (FNavAgentConfig defaults)
	FNavAgentConfig Giant;
	Giant.Name = "Giant";
	Giant.AgentRadius = 80.0f;
	Giant.AgentHeight = 300.0f;
	Agents.Add(FNavAgentSettings::FromConfig(Human));
	Agents.Add(FNavAgentSettings::FromConfig(Giant));
}

TArray<FNavAgentConfig> ANavMeshDataActor::GetAgentConfigs() const
{
	TArray<FNavAgentConfig> Configs;
	for (const FNavAgentSettings& S : Agents)
	{
		Configs.Add(S.ToConfig());
	}
	return Configs;
}

void ANavMeshDataActor::SetSavedNavData(const FString& InFileName, const FString& InHashHex)
{
	NavDataFile = InFileName;
	BuiltInputHash = InHashHex;
}

FString ANavMeshDataActor::HashToString(uint64 Hash)
{
	return std::format("{:016x}", Hash);
}
