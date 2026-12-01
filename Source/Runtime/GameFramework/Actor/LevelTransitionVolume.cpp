#include "EnginePCH.h"

#include "LevelTransitionVolume.h"
#include "Engine/GameplayStatics.h"
#include "Engine/World.h"
#include "GameFramework/Pawn.h"

ALevelTransitionVolume::ALevelTransitionVolume()
{
	TriggerBox = CreateDefaultSubobject<UBoxComponent>("TriggerBox");
	SetRootComponent(TriggerBox);
	// 막지 않고 겹침만 알리는 트리거 프리셋. 에디터에서 크기와 위치를 정한다.
	TriggerBox->SetCollisionProfileName(FName("Trigger"));
	TriggerBox->BoxExtent = FVector(200.0f, 200.0f, 200.0f);
}

void ALevelTransitionVolume::NotifyActorBeginOverlap(AActor* OtherActor)
{
	Super::NotifyActorBeginOverlap(OtherActor);

	UWorld* World = GetWorld();
	if (!World || bTransitionRequested || DestinationLevel.empty())
		return;
	// 플레이어가 조종하는 폰만 전환시킨다. 몬스터나 물체가 들어와도 넘어가면 안 된다.
	if (!OtherActor || OtherActor != World->GetPlayerPawn())
		return;

	bTransitionRequested = true;
	KRS_LOG(Info, "Level transition: '{}'", DestinationLevel);
	// 요청만 남긴다. 월드 교체는 이후 틱에서 일어난다.
	UGameplayStatics::OpenLevel(World, DestinationLevel);
}
