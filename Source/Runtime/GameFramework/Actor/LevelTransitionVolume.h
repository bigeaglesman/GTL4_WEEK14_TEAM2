#pragma once

#include "GameFramework/Actor.h"
#include "Components/BoxComponent.h"
#include "LevelTransitionVolume.generated.h"

// 플레이어가 들어오면 다른 레벨(씬)로 넘어가는 트리거 볼륨. UE에서 트리거 박스의 겹침 이벤트에
// Open Level을 연결해 쓰는 것과 같다.
UCLASS()
class ALevelTransitionVolume : public AActor
{
	GENERATED_BODY()
public:
	ALevelTransitionVolume();

	void NotifyActorBeginOverlap(AActor* OtherActor) override;

	UBoxComponent* GetTriggerBox() const { return TriggerBox; }

	// 이동할 레벨의 씬 이름 (예: "DungeonTest"). 프로젝트의 Scenes 폴더에서 찾는다.
	UPROPERTY(EditAnywhere)
	FString DestinationLevel;

private:
	UBoxComponent* TriggerBox = nullptr;
	// 전환을 요청한 뒤 월드가 교체되기 전까지 겹침 이벤트가 다시 와도 한 번만 요청하게 한다
	bool bTransitionRequested = false;
};
