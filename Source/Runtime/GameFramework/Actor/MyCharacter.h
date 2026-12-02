#pragma once

#include "GameFramework/Character.h"
#include "MyCharacter.generated.h"

class USpringArmComponent;
class UCameraComponent;
struct FHitResult;

UCLASS()
class AMyCharacter : public ACharacter
{
	GENERATED_BODY()

public:
	AMyCharacter();

	// ACharacter는 루트를 직접 돌리지만, 여기서는 PlayerController가 갱신한 ControlRotation을
	// SpringArm/Camera가 읽으므로 몸은 돌리지 않는다
	virtual void AddControllerYawInput(float Value) override {}
	virtual void AddControllerPitchInput(float Value) override {}
	virtual void BeginPlay() override;

	virtual FRotator GetMovementInputRotation() const override;

	// Lua AnimGraph를 쓸 때 Attack/SetIsHit가 켜는 Bool 변수 이름
	static constexpr const char* AttackingVariable = "IsAttacking";
	static constexpr const char* JumpingVariable = "IsJumping";
	static constexpr const char* HitVariable = "IsHit";

	void Attack();
	// 바닥에 있을 때만 뛰고 AnimGraph의 IsJumping을 켠다. 착지(Landed)에서 끈다
	virtual void Jump() override;
	virtual void Landed(const FHitResult& Hit) override;
	// 공격 Sweep 결과를 받는다. 맞은 액터가 AMyCharacter면 피격 처리한다
	void DetectedHit(const FHitResult& Hit);
	// 피격 반응. 파생 캐릭터가 맞았을 때 연출(이펙트, 도망 등)을 덧붙일 수 있게 virtual
	// Attacker는 때린 액터 (모르면 nullptr). 호출 안에서만 쓰고 포인터를 들고 있지 않는다
	virtual void SetIsHit(AActor* Attacker = nullptr);

	USpringArmComponent* SpringArmComponent = nullptr;
	UCameraComponent* CameraComponent = nullptr;

	// 커서 모드(F9, 쿼터뷰) 시점 설정. 빙의할 때 AMyPlayerController가 읽는다. 씬마다 다르게 줄 수 있다
	// 시작부터 커서 모드로 둘지
	UPROPERTY(EditAnywhere)
	bool bStartInQuarterView = false;
	// 피치(+는 아래를 봄)와 요(도). 요는 화면 위쪽이 향하는 월드 방향이다
	UPROPERTY(EditAnywhere)
	float QuarterViewPitch = 60.0f;
	UPROPERTY(EditAnywhere)
	float QuarterViewYaw = 45.0f;
	// 카메라가 캐릭터에서 떨어질 거리(cm)
	UPROPERTY(EditAnywhere)
	float QuarterViewArmLength = 1800.0f;
};
