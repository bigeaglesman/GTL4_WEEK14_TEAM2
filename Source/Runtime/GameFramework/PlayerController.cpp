#include "EnginePCH.h"
#include "GameFramework/PlayerController.h"
#include "GameFramework/Pawn.h"
#include "Camera/PlayerCameraManager.h"
#include "Engine/World.h"
#include "Camera/CameraShakeBase.h"
#include <cstring>
#include "GameFramework/DefaultPawn.h"
#include "Engine/Engine.h"
#include "Engine/GameViewportClient.h"
#include "Collision/HitResult.h"
#include "Collision/Ray.h"

APlayerController::APlayerController()
    : ControlRotation(FRotator::Identitiy)
{
	PrimaryActorTick.bCanEverTick = true;
}

void APlayerController::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	ProcessPlayerInput(DeltaTime);
}

void APlayerController::ProcessPlayerInput(float DeltaTime)
{
	if (!PossessedPawn)
		return;
	const float Forward = static_cast<float>(bKeyDown[static_cast<int32>(EKeyCode::W)]) -
	                      static_cast<float>(bKeyDown[static_cast<int32>(EKeyCode::S)]);
	const float Right = static_cast<float>(bKeyDown[static_cast<int32>(EKeyCode::D)]) -
	                    static_cast<float>(bKeyDown[static_cast<int32>(EKeyCode::A)]);

	PossessedPawn->AddControllerYawInput(MouseAxisX * LookSensitivity);
	PossessedPawn->AddControllerPitchInput(MouseAxisY * LookSensitivity);

	// ControlRotation 업데이트
	ControlRotation.Yaw += MouseAxisX * LookSensitivity;
	ControlRotation.Pitch = FMath::Clamp(
	    ControlRotation.Pitch + MouseAxisY * LookSensitivity,
	    -89.9f, 89.9f);

	MouseAxisX = MouseAxisY = 0.0f;
	if (IsMoveInputIgnored())
		return;
	const FQuat Rotation = PossessedPawn->GetMovementInputRotation().Quaternion();
	// UE와 같이 축 값(-1~1)만 넘긴다. DeltaTime은 입력을 소비해 실제로 움직이는 쪽(MovementComponent / Pawn Tick)이 곱한다.
	if (Forward != 0.0f)
		PossessedPawn->AddMovementInput(Rotation.GetForwardVector(), Forward);
	if (Right != 0.0f)
		PossessedPawn->AddMovementInput(Rotation.GetRightVector(), Right);
	if (Cast<ADefaultPawn>(PossessedPawn))
	{
		const float Up = static_cast<float>(bKeyDown[static_cast<int32>(EKeyCode::E)]) -
		                 static_cast<float>(bKeyDown[static_cast<int32>(EKeyCode::Q)]);
		if (Up != 0.0f)
			PossessedPawn->AddMovementInput(FVector(0, 0, 1), Up);
	}
}

bool APlayerController::DeprojectMousePositionToWorld(FVector& WorldLocation, FVector& WorldDirection) const
{
	UWorld* World = GetWorld();
	FWorldContext* Context = (GEngine && World) ? GEngine->GetWorldContextFromWorld(World) : nullptr;
	if (!Context || !Context->GameViewport)
		return false;

	FGameViewportClient* Viewport = Context->GameViewport.get();

	// 뷰포트가 MouseMove로 받아 둔 렌더 타깃 기준 마우스 위치를 쓴다.
	// (OS 화면 좌표에서 Rect를 빼는 방식은 에디터 패널 안의 PIE에서 어긋난다.)
	FRay Ray;
	if (!Viewport->MouseToWorldRay(&Ray))
		return false;

	WorldLocation = Ray.Origin;
	WorldDirection = Ray.Direction.Normalized();
	return true;
}

bool APlayerController::GetHitResultUnderCursorByChannel(ECollisionChannel TraceChannel, FHitResult& HitResult, float TraceDistance) const
{
	HitResult = FHitResult();

	UWorld* World = GetWorld();
	FVector Origin, Direction;
	if (!World || !DeprojectMousePositionToWorld(Origin, Direction))
		return false;

	return World->LineTraceSingleByChannel(HitResult, Origin, Origin + Direction * TraceDistance, TraceChannel);
}

void APlayerController::SetIgnoreMoveInput(bool bNewMoveInput)
{
	IgnoreMoveInput = bNewMoveInput ? IgnoreMoveInput + 1 : (std::max)(IgnoreMoveInput - 1, 0);
}

void APlayerController::Possess(APawn* InPawn)
{
	if (PossessedPawn == InPawn)
		return;
	UnPossess();
	PossessedPawn = InPawn;
	if (PossessedPawn)
	{
		PossessedPawn->PossessedBy(this);
		ControlRotation = PossessedPawn->GetActorRotation();
	}
	if (PlayerCameraManager)
		PlayerCameraManager->SetViewTarget(PossessedPawn);
}

void APlayerController::UnPossess()
{
	if (PossessedPawn)
		PossessedPawn->UnPossessed();
	PossessedPawn = nullptr;
}

void APlayerController::InputKey(int32 Key, bool bDown)
{
	if (Key < 0 || Key >= 256)
		return;
	const bool bJustPressed = bDown && !bKeyDown[Key];
	bKeyDown[Key] = bDown;
	if (!bJustPressed || !PlayerCameraManager)
		return;

	if (Key == static_cast<int32>(EKeyCode::F6))
	{
		UClass* ShakeClass = UCameraShakeBase::StaticClass();
		auto* Settings = static_cast<UCameraShakeBase*>(
		    ShakeClass->GetDefaultObject());

		if (!Settings)
			return;

		// 새 Shake를 생성할 때 복사할 테스트용 기본 설정.
		Settings->Duration = 1.0f;
		Settings->BlendInTime = 0.05f;
		Settings->BlendOutTime = 0.3f;

		Settings->RotationPitch.Amplitude = 2.0f;
		Settings->RotationPitch.Frequency = 10.0f;

		Settings->RotationYaw.Amplitude = 1.0f;
		Settings->RotationYaw.Frequency = 13.0f;

		// 이전 테스트를 끊고 새로 실행한다.
		PlayerCameraManager->StopAllCameraShakes(true);
		PlayerCameraManager->StartCameraShake(ShakeClass, 1.0f);
	}
	else if (Key == static_cast<int32>(EKeyCode::F7))
	{
		PlayerCameraManager->StopAllCameraShakes(true);
	}
}

void APlayerController::InputAxis(EGameInputAxis Axis, float Delta)
{
	if (Axis == EGameInputAxis::MouseX)
		MouseAxisX += Delta;
	else if (Axis == EGameInputAxis::MouseY)
		MouseAxisY += Delta;
}

void APlayerController::ClearInputState()
{
	std::memset(bKeyDown, 0, sizeof(bKeyDown));
	MouseAxisX = MouseAxisY = 0.0f;
}
void APlayerController::SpawnPlayerCameraManager()
{
	// 중복생성방지
	if (PlayerCameraManager || !GetWorld())
		return;

	PlayerCameraManager = GetWorld()->SpawnActor<APlayerCameraManager>();
	PlayerCameraManager->InitializeFor(this);
}
void APlayerController::UpdateCameraManager(float DeltaTime)
{
	if (PlayerCameraManager)
	{
		PlayerCameraManager->UpdateCamera(DeltaTime);
	}
}
