#pragma once

#include "GameFramework/PlayerController.h"
#include "Navigation/NavigationPath.h"
#include "MyPlayerController.generated.h"

UCLASS()
class AMyPlayerController : public APlayerController
{
	GENERATED_BODY()

public:
	void Tick(float DeltaTime) override;
	void ProcessPlayerInput(float DeltaTime) override;
	void InputAxis(EGameInputAxis Axis, float Delta) override;
	class UCameraModifier_Photo* GetPhotoModifier(bool bCreate);
	bool IsPhotoModeActive();
	bool HandlePhotoKey(int32 Key);
	virtual void InputKey(int32 Key, bool bDown) override;

	// 커서 모드(bShowMouseCursor)에서 고정할 시점 각도. 피치(+는 아래를 봄), 요, 롤 순서
	FRotator FixedViewRotation = FRotator(60.0f, 45.0f, 0.0f);
	// 커서 모드에서 카메라가 캐릭터에서 떨어질 거리(cm). 원래 거리는 처음 쓸 때 스프링암에서 읽어 둔다
	float FixedViewArmLength = 1800.0f;

private:
	// 커서 아래 지형을 PhysX 라인트레이스로 찾아 그 자리에 클릭 마커를 띄운다
	void PickUnderCursor();
	// Slot 하나당 마커 하나. 같은 슬롯에 다시 띄우면 이전 마커를 지운다
	void SpawnClickMarker(int32 Slot, const FVector& Location, const FVector& Normal, const char* TexturePath);
	void ClearClickMarkers();
	void UpdateClickMarker(float DeltaTime);

	// 클릭 이동 경로. FindPath가 준 경로를 이동이 끝날 때까지 들고 있는다
	FNavigationPath CurrentPath;
	int32 PathIndex = 0; // 지금 향하는 경로 점의 번호. 0번은 시작점이라 이동은 1번부터 한다
	void ClearPath();
	// 매 틱 경로의 다음 점 쪽으로 이동 입력을 넣고, 가까워지면 다음 점으로 넘어간다. 커서 모드(F9)에서만 한다.
	void UpdatePathFollowing(float DeltaTime);

	float DefaultArmLength = -1.0f; // 커서 모드 밖의 스프링암 길이. 음수면 아직 못 읽음
	// 쿼터뷰 설정을 마지막으로 읽어 온 캐릭터. 폰이 바뀌면 그 캐릭터의 설정을 다시 읽는다
	const class AMyCharacter* QuarterViewSource = nullptr;
	static constexpr int32 ClickMarkerSlotCount = 3;
	class ADecalActor* ClickMarkers[ClickMarkerSlotCount] = {};
	float ClickMarkerAges[ClickMarkerSlotCount] = {};
};
