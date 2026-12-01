#pragma once

#include "GameFramework/Actor.h"
#include "Navigation/NavigationSystem.h"
#include "UObject/Class.h"

#include "NavMeshDataActor.generated.h"

// Step 9-1: editable copy of FNavAgentConfig for the details panel and the scene file.
// FNavAgentConfig itself stays a plain struct: NavigationSystem.h is included by B/C and the test
// harness, and making it a USTRUCT would pull the reflection code into every one of them.
// (Unreal does the same split: FNavDataConfig in the project settings, Recast params on ARecastNavMesh.)
USTRUCT()
struct FNavAgentSettings
{
	GENERATED_BODY()

	UPROPERTY(EditAnywhere)
	FName Name = "Default";
	UPROPERTY(EditAnywhere)
	float AgentRadius = 34.0f;
	UPROPERTY(EditAnywhere)
	float AgentHeight = 144.0f;
	UPROPERTY(EditAnywhere)
	float MaxSlopeDegrees = 44.0f; // Keep <= the movement walkable floor angle (FNavAgentConfig comment)
	UPROPERTY(EditAnywhere)
	float StepHeight = 35.0f;      // Keep <= the movement MaxStepHeight
	UPROPERTY(EditAnywhere)
	float CellSize = 19.0f;
	UPROPERTY(EditAnywhere)
	float CellHeight = 10.0f;
	UPROPERTY(EditAnywhere)
	FVector QueryExtent = FVector(50.0f, 50.0f, 250.0f);

	FNavAgentConfig ToConfig() const;
	static FNavAgentSettings FromConfig(const FNavAgentConfig& Config);
};

// The level's NavMesh (Unreal: ARecastNavMesh). One per level; Build > Build Paths places it if missing.
//  - Agents: what to bake, edited in the details panel. Registered small -> large (FindBestAgentIndex).
//  - NavDataFile / BuiltInputHash: written on scene save, read on load. The baked tiles themselves live
//    in the binary <Scene>.navdata next to the scene, not in the scene JSON (see Worklist Step 9-1).
// The NavMesh in memory belongs to UWorld::GetNavigationSystem(); this actor only describes and finds it.
UCLASS()
class ANavMeshDataActor : public AActor
{
	GENERATED_BODY()

public:
	ANavMeshDataActor();

	TArray<FNavAgentConfig> GetAgentConfigs() const;

	const FString& GetNavDataFile() const { return NavDataFile; }
	const FString& GetBuiltInputHash() const { return BuiltInputHash; }
	void SetSavedNavData(const FString& InFileName, const FString& InHashHex);

	// 16 lowercase hex digits (uint64 is not a reflected property type, so the hash is stored as text).
	static FString HashToString(uint64 Hash);

private:
	// Human (r=34, h=144) and Giant (r=80, h=300): the two body types NAV BUILD has used since Step 8.
	UPROPERTY(EditAnywhere)
	TArray<FNavAgentSettings> Agents;

	// File name only ("Main.navdata"), resolved next to the scene, so moving the folder keeps it working.
	// Empty = saved without a NavMesh.
	UPROPERTY(VisibleAnywhere)
	FString NavDataFile;

	// ComputeInputHash of the build that was saved. Compared with the file header on load.
	UPROPERTY(VisibleAnywhere)
	FString BuiltInputHash;
};
