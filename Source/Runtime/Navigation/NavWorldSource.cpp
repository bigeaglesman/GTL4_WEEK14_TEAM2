#include "EnginePCH.h"
#include "Navigation/NavWorldSource.h"

#include "Components/LandscapeComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"
#include "Navigation/NavMeshDataActor.h"
#include "Core/Misc/Paths.h"

#include <filesystem>

int32 NavWorldSource::CollectLandscape(const UWorld& World, FNavSourceMesh& OutTerrain)
{
	OutTerrain.Vertices.Empty();
	OutTerrain.Indices.Empty();
	OutTerrain.WorldTransform = FMatrix::Identity;

	int32 NumComponents = 0;
	TArray<FVector> LocalVertices;
	TArray<uint32> LocalIndices;

	for (const ULevel* Level : World.GetLevels())
	{
		if (!Level)
			continue;

		for (const AActor* Actor : Level->GetActors())
		{
			if (!Actor)
				continue;

			for (UActorComponent* Component : Actor->GetComponents())
			{
				const ULandscapeComponent* Landscape = Cast<ULandscapeComponent>(Component);
				if (!Landscape)
					continue;

				Landscape->GetLOD0Mesh(LocalVertices, LocalIndices);
				if (LocalIndices.IsEmpty())
					continue;

				// Components are placed side by side; bake each one's transform so they share one mesh.
				// Shared border vertices are duplicated, which Recast does not care about (voxelization merges them).
				const FMatrix ComponentToWorld = Landscape->GetWorldMatrix();
				const uint32 Base = static_cast<uint32>(OutTerrain.Vertices.Num());
				for (const FVector& V : LocalVertices)
				{
					OutTerrain.Vertices.Add(ComponentToWorld.TransformPosition(V));
				}

				// A mirrored component would flip winding; NavGeometry::Gather only checks the single
				// WorldTransform (Identity here), so fix the order per component instead.
				const bool bMirrored = ComponentToWorld.Determinant() < 0.0f;
				for (int32 i = 0; i + 2 < LocalIndices.Num(); i += 3)
				{
					OutTerrain.Indices.Add(Base + LocalIndices[i]);
					OutTerrain.Indices.Add(Base + LocalIndices[bMirrored ? i + 2 : i + 1]);
					OutTerrain.Indices.Add(Base + LocalIndices[bMirrored ? i + 1 : i + 2]);
				}
				++NumComponents;
			}
		}
	}

	return NumComponents;
}

int32 NavWorldSource::CollectStaticMeshes(const UWorld& World, TArray<FNavStaticMeshInstance>& OutInstances)
{
	int32 NumAdded = 0;
	int32 NumSkipped = 0; // Static mesh components left out by AffectsNavigation (for the log)

	for (const ULevel* Level : World.GetLevels())
	{
		if (!Level)
			continue;

		for (const AActor* Actor : Level->GetActors())
		{
			if (!Actor)
				continue;

			for (UActorComponent* Component : Actor->GetComponents())
			{
				const UStaticMeshComponent* MeshComponent = Cast<UStaticMeshComponent>(Component);
				if (!MeshComponent)
					continue;

				const FStaticMeshData* Mesh = MeshComponent->GetMeshData();
				if (!Mesh || Mesh->Indices.Num() < 3)
					continue;

				const bool bMovable = MeshComponent->GetMobility() == EComponentMobility::Movable;
				const bool bHasCollision = MeshComponent->GetCollisionEnabled() != ECollisionEnabled::NoCollision;
				if (!AffectsNavigation(bMovable, bHasCollision, MeshComponent->IsEditorIcon()))
				{
					++NumSkipped;
					continue;
				}

				// Zero copy: the asset's vertices are shared by every instance of the mesh.
				// NavGeometry::Gather applies this matrix (and fixes the winding of mirrored ones).
				FNavStaticMeshInstance Instance;
				Instance.MeshData = Mesh;
				Instance.WorldTransform = MeshComponent->GetWorldMatrix();
				OutInstances.Add(Instance);
				++NumAdded;
			}
		}
	}

	if (NumSkipped > 0)
	{
		KRS_LOG(Info, "[Navigation] {} static meshes left out of the NavMesh (Movable, NoCollision or editor icon). "
		              "Set Mobility to Static for level geometry.", NumSkipped);
	}
	return NumAdded;
}

ANavMeshDataActor* NavWorldSource::FindNavMeshActor(const UWorld& World)
{
	ANavMeshDataActor* Found = nullptr;
	for (const ULevel* Level : World.GetLevels())
	{
		if (!Level)
			continue;

		for (AActor* Actor : Level->GetActors())
		{
			ANavMeshDataActor* NavActor = Cast<ANavMeshDataActor>(Actor);
			if (!NavActor)
				continue;
			if (!Found)
			{
				Found = NavActor;
				continue;
			}
			// One FNavigationSystem per world holds every agent, so a second actor has nothing to describe.
			KRS_LOG(Warning, "[Navigation] More than one NavMesh actor in the level; using '{}', ignoring '{}'. Delete the extra one.",
			        Found->GetName(), NavActor->GetName());
		}
	}
	return Found;
}

bool NavWorldSource::BuildForWorld(UWorld& World)
{
	FNavigationSystem* NavSys = World.GetNavigationSystem();
	if (!NavSys)
		return false;

	// Unreal builds paths in the editor only; a game world gets the saved result (LoadForWorld / PIE copy).
	if (World.IsGameWorld())
	{
		KRS_LOG(Warning, "[Navigation] Build Paths is an editor command. Stop PIE and build in the editor world.");
		return false;
	}

	ANavMeshDataActor* NavActor = FindNavMeshActor(World);
	if (!NavActor)
	{
		NavActor = World.SpawnActor<ANavMeshDataActor>("NavMeshData");
		if (!NavActor)
		{
			KRS_LOG(Error, "[Navigation] Could not place a NavMesh actor.");
			return false;
		}
		KRS_LOG(Info, "[Navigation] Placed a NavMesh actor with the default agents (Human, Giant). Edit them in its details.");
	}

	const TArray<FNavAgentConfig> Agents = NavActor->GetAgentConfigs();
	if (Agents.Num() == 0)
	{
		KRS_LOG(Error, "[Navigation] The NavMesh actor has no agents. Add at least one in its details.");
		return false;
	}

	FNavSourceMesh Terrain;
	const int32 NumComponents = CollectLandscape(World, Terrain);
	TArray<FNavStaticMeshInstance> StaticMeshes;
	const int32 NumMeshes = CollectStaticMeshes(World, StaticMeshes);
	KRS_LOG(Info, "[Navigation] Build Paths: {} landscape components, {} vertices, {} static meshes, {} agents",
	        NumComponents, Terrain.Vertices.Num(), NumMeshes, Agents.Num());

	if (!NavSys->BuildNavigation(Terrain, StaticMeshes, Agents))
	{
		KRS_LOG(Error, "[Navigation] Build Paths failed (see the errors above). The level now has no NavMesh.");
		return false;
	}

	for (int32 i = 0; i < Agents.Num(); ++i)
	{
		FNavDebugMesh Debug;
		NavSys->GetNavMeshDebugData(Debug, i);
		KRS_LOG(Info, "[Navigation] Agent {} '{}' (r={:.0f}, h={:.0f}): {} surface triangles, {} boundary edges (NAV SHOW 1 {} to view)",
		        i, Agents[i].Name.ToString(), Agents[i].AgentRadius, Agents[i].AgentHeight,
		        Debug.TriangleIndices.Num() / 3, Debug.EdgeIndices.Num() / 2, i);
	}
	KRS_LOG(Info, "[Navigation] Build Paths done. Save the scene to keep the NavMesh (<Scene>.navdata).");
	return true;
}

FString NavWorldSource::GetNavDataPathForScene(const FString& ScenePath)
{
	std::filesystem::path Path = FPaths::FromUtf8(FPaths::ResolveContentPath(ScenePath));
	Path.replace_extension(L".navdata");
	return FPaths::ToUtf8(Path);
}

void NavWorldSource::SaveForWorld(UWorld& World, const FString& ScenePath)
{
	ANavMeshDataActor* NavActor = FindNavMeshActor(World);
	FNavigationSystem* NavSys = World.GetNavigationSystem();
	if (!NavActor || !NavSys)
		return; // Level without navigation

	if (!NavSys->IsBuilt())
	{
		// Clear the reference: an old .navdata from an earlier save must not come back on the next load.
		NavActor->SetSavedNavData("", "");
		KRS_LOG(Warning, "[Navigation] Saving without a NavMesh (not built). Use Build > Build Paths, then save again.");
		return;
	}

	const FString NavDataPath = GetNavDataPathForScene(ScenePath);
	if (!NavSys->SaveNavDataFile(NavDataPath))
	{
		NavActor->SetSavedNavData("", "");
		KRS_LOG(Error, "[Navigation] Could not write {}. The scene is saved without a NavMesh.", NavDataPath);
		return;
	}

	const FString FileName = FPaths::ToUtf8(FPaths::FromUtf8(NavDataPath).filename());
	NavActor->SetSavedNavData(FileName, ANavMeshDataActor::HashToString(NavSys->GetInputHash()));
	std::error_code Ec;
	const uintmax_t Size = std::filesystem::file_size(FPaths::FromUtf8(NavDataPath), Ec);
	KRS_LOG(Info, "[Navigation] Saved {} ({} agents, {} KB)", FileName, NavSys->GetNumAgents(), Ec ? 0 : (Size + 1023) / 1024);
}

void NavWorldSource::LoadForWorld(UWorld& World, const FString& ScenePath)
{
	FNavigationSystem* NavSys = World.GetNavigationSystem();
	if (!NavSys)
		return;
	NavSys->Unload(); // LoadWorldFromBytes already cleared the world; make it explicit for other callers

	const ANavMeshDataActor* NavActor = FindNavMeshActor(World);
	if (!NavActor)
		return; // Level without navigation: FindPath returns NotInitialized, as before Step 9-1

	if (NavActor->GetNavDataFile().empty())
	{
		KRS_LOG(Warning, "[Navigation] The level has a NavMesh actor but was saved without a NavMesh. Build > Build Paths, then save.");
		return;
	}

	const std::filesystem::path SceneFile = FPaths::FromUtf8(FPaths::ResolveContentPath(ScenePath));
	const FString NavDataPath = FPaths::ToUtf8(SceneFile.parent_path() / FPaths::FromUtf8(NavActor->GetNavDataFile()));
	const ENavDataLoadResult Result = NavSys->LoadNavDataFile(NavDataPath);
	if (Result != ENavDataLoadResult::Success)
	{
		// No automatic rebuild: Recast does not run in a game world, and the editor rebuild is the user's call.
		KRS_LOG(Warning, "[Navigation] No NavMesh: {} could not be loaded ({}). Build > Build Paths, then save.",
		        NavDataPath, NavDataLoadResultToString(Result));
		return;
	}
	KRS_LOG(Info, "[Navigation] Loaded {} ({} agents, no Recast build)", NavActor->GetNavDataFile(), NavSys->GetNumAgents());

	// 1) The file vs the scene that points at it: they were saved together, so a difference means one of
	//    them was replaced on its own (copied from another save, or the .navdata write failed last time).
	if (ANavMeshDataActor::HashToString(NavSys->GetInputHash()) != NavActor->GetBuiltInputHash())
	{
		KRS_LOG(Warning, "[Navigation] {} does not belong to this scene save (hash {} vs {}). NavMesh needs rebuild.",
		        NavActor->GetNavDataFile(), ANavMeshDataActor::HashToString(NavSys->GetInputHash()), NavActor->GetBuiltInputHash());
		return;
	}

	// 2) Editor only: the loaded level geometry + agent settings vs what was baked (Unreal shows
	//    "NAVMESH NEEDS TO BE REBUILT" in the viewport). Game worlds skip it: hashing a large terrain costs
	//    time at every level load, and a game cannot rebuild anyway.
	if (!World.IsGameWorld())
	{
		FNavSourceMesh Terrain;
		CollectLandscape(World, Terrain);
		TArray<FNavStaticMeshInstance> StaticMeshes;
		CollectStaticMeshes(World, StaticMeshes);
		const uint64 Current = FNavigationSystem::ComputeInputHash(Terrain, StaticMeshes, NavActor->GetAgentConfigs());
		if (Current != NavSys->GetInputHash())
		{
			KRS_LOG(Warning, "[Navigation] NavMesh needs rebuild: the level geometry or agent settings changed since it was built "
			                 "({} landscape vertices, {} static meshes now). Build > Build Paths, then save.",
			        Terrain.Vertices.Num(), StaticMeshes.Num());
		}
	}
}
