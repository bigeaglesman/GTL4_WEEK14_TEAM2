#include "EnginePCH.h"
#include "Navigation/NavWorldSource.h"

#include "Components/LandscapeComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Engine/Level.h"
#include "Engine/World.h"
#include "GameFramework/Actor.h"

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
