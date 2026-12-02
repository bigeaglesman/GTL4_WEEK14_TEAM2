#include "EnginePCH.h"
#include "GameFramework/MyPlayerController.h"
#include "Camera/CameraModifier_Photo.h"
#include "Camera/PlayerCameraManager.h"
#include "UI/ViewfinderWidget.h"
#include "GameFramework/Actor/MyCharacter.h"
#include "GameFramework/Actor/KurisuCharacter.h"
#include "GameFramework/WheeledVehicle.h"
#include "Components/WheeledVehicleMovementComponent.h"
#include "GameFramework/Actor/DecalActor.h"
#include "Components/DecalComponent.h"
#include "Components/PrimitiveComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/SpringArmComponent.h"
#include "Components/LandscapeComponent.h"
#include "UObject/UObjectIterator.h"
#include "Asset/AssetManager.h"
#include "Collision/HitResult.h"
#include "Engine/World.h"
#include "Navigation/NavigationSystem.h"

namespace
{
	constexpr float PhotoZoomSpeedMm = 40.0f; // Z/X를 누르고 있을 때 초당 렌즈 길이 변화
	constexpr float WheelNotch = 120.0f;      // WM_MOUSEWHEEL 한 칸
	constexpr float FixedViewTurnSpeed = 90.0f; // [임시] 방향키로 시점을 돌리는 속도(도/초)
	constexpr float PathAcceptanceRadius = 50.0f; // 경로 점에 이 거리(수평, cm) 안으로 오면 도착으로 본다
	constexpr float ArmLengthBlendSpeed = 6.0f; // 쿼터뷰와 원래 거리 사이를 오가는 속도(초당 비율)

	// 클릭 마커: 화살표 네 개가 바깥에서 중심으로 모인 뒤 사라진다
	constexpr float ClickMarkerLife = 0.9f;        // 마커가 남는 시간(초)
	constexpr float ClickMarkerGatherTime = 0.35f; // 안으로 모이는 데 걸리는 시간(초)
	constexpr float ClickMarkerStartHalfSize = 80.0f; // 모이기 시작할 때 한 변의 절반(cm)
	constexpr float ClickMarkerEndHalfSize = 36.0f;   // 다 모였을 때 한 변의 절반(cm)
	constexpr float ClickMarkerDepth = 150.0f;        // 표면 법선 방향으로 투영하는 깊이(cm)
}

void AMyPlayerController::Tick(float DeltaTime)
{
	Super::Tick(DeltaTime);
	// 커서 모드(클릭 이동, 피킹)는 걸어 다니는 캐릭터를 조종할 때만 쓴다. 차량 같은 다른 폰이면 항상 꺼 둔다.
	if (bShowMouseCursor && !Cast<AMyCharacter>(GetPawn()))
		bShowMouseCursor = false;
	UpdateClickMarker(DeltaTime);
	UpdatePathFollowing(DeltaTime);

	if (!IsPhotoModeActive()) return;
	const float Zoom = static_cast<float>(IsKeyDown(static_cast<int32>(EKeyCode::X))) -
		static_cast<float>(IsKeyDown(static_cast<int32>(EKeyCode::Z)));
	if (Zoom != 0.0f)
		GetPhotoModifier(false)->AdjustZoom(Zoom * PhotoZoomSpeedMm * DeltaTime);
}

void AMyPlayerController::ProcessPlayerInput(float DeltaTime)
{
	UCameraModifier_Photo* Photo = GetPhotoModifier(false);
	if (!Photo || !Photo->IsPhotoModeActive())
	{
		// 새로 조종하게 된 캐릭터의 쿼터뷰 설정(각도·거리·시작 모드)을 한 번 읽어 온다
		if (const AMyCharacter* Source = Cast<AMyCharacter>(GetPawn()); Source && Source != QuarterViewSource)
		{
			QuarterViewSource = Source;
			FixedViewRotation = FRotator(Source->QuarterViewPitch, Source->QuarterViewYaw, 0.0f);
			FixedViewArmLength = Source->QuarterViewArmLength;
			if (Source->bStartInQuarterView)
				bShowMouseCursor = true;
		}

		// 커서 모드(F9)에서는 시점을 쿼터뷰 각도로 고정한다. 스프링암과 이동 방향이 ControlRotation을 따르므로 이것만 맞추면 된다.
		if (bShowMouseCursor)
		{
			// [임시] 방향전환: 좌/우 방향키로 고정 시점의 요를 돌린다
			const float Turn = static_cast<float>(IsKeyDown(static_cast<int32>(EKeyCode::Right))) -
			                   static_cast<float>(IsKeyDown(static_cast<int32>(EKeyCode::Left)));
			FixedViewRotation.Yaw += Turn * FixedViewTurnSpeed * DeltaTime;
			ControlRotation = FixedViewRotation;
			MouseAxisX = MouseAxisY = 0.0f;
		}

		// 스프링암 길이를 쿼터뷰(멀리)와 원래 값 사이에서 부드럽게 옮긴다. 팔이 캐릭터 위치를 중심으로 도므로 캐릭터는 화면 중앙에 남는다.
		if (AMyCharacter* Character = Cast<AMyCharacter>(GetPawn()))
		{
			if (USpringArmComponent* Arm = Character->SpringArmComponent)
			{
				if (DefaultArmLength < 0.0f)
					DefaultArmLength = Arm->TargetArmLength;
				const float TargetLength = bShowMouseCursor ? FixedViewArmLength : DefaultArmLength;
				Arm->TargetArmLength += (TargetLength - Arm->TargetArmLength) * std::min(1.0f, DeltaTime * ArmLengthBlendSpeed);
			}
		}
		Super::ProcessPlayerInput(DeltaTime);
		return;
	}

	const auto Axis = [this](EKeyCode Positive, EKeyCode Negative)
	{
		return static_cast<float>(IsKeyDown(static_cast<int32>(Positive))) -
			static_cast<float>(IsKeyDown(static_cast<int32>(Negative)));
	};
	// 캐릭터에는 이동 입력을 주지 않으므로 그 자리에 서 있고, ControlRotation도 그대로라 나오면 원래 시점으로 돌아간다
	const FVector Move(Axis(EKeyCode::W, EKeyCode::S), Axis(EKeyCode::D, EKeyCode::A), Axis(EKeyCode::E, EKeyCode::Q));
	Photo->AddFreeCameraInput(Move, MouseAxisX * LookSensitivity, MouseAxisY * LookSensitivity,
		IsKeyDown(static_cast<int32>(EKeyCode::Shift)));
	MouseAxisX = MouseAxisY = 0.0f;
}

void AMyPlayerController::InputAxis(EGameInputAxis Axis, float Delta)
{
	Super::InputAxis(Axis, Delta);

	if (Axis == EGameInputAxis::MouseWheel && Delta != 0.0f && IsPhotoModeActive())
		GetPhotoModifier(false)->AdjustFocus(Delta / WheelNotch);
}

void AMyPlayerController::PickUnderCursor()
{
	// 지형 BodyInstance는 BlockAll이라 Visibility 채널도 막는다
	// 이동 목적지로 쓸 곳은 지형뿐이다. 큐브나 캐릭터 같은 물체가 맞으면 그 컴포넌트를 빼고 같은 레이를 다시 쏴서 지형까지 내려간다.
	// (물체 옆면을 맞히면 마커가 옆면 방향으로 놓여 지형 위에서 길게 늘어난다)
	UWorld* World = GetWorld();
	FVector Origin, Direction;
	if (!World || !DeprojectMousePositionToWorld(Origin, Direction))
		return;

	FHitResult Hit;
	FCollisionQueryParams QueryParams;
	constexpr int32 MaxSkippedObjects = 8;
	bool bHitGround = false;
	for (int32 Attempt = 0; Attempt <= MaxSkippedObjects; ++Attempt)
	{
		if (!World->LineTraceSingleByChannel(Hit, Origin, Origin + Direction * 100000.0f, ECC_Visibility, QueryParams))
			return;
		if (Cast<ULandscapeComponent>(Hit.HitComponent))
		{
			bHitGround = true;
			break;
		}
		QueryParams.AddIgnoredComponent(Hit.HitComponent);
	}
	if (!bHitGround)
		return;

	// 클릭한 지점(ImpactPoint)을 내비메시 위의 가장 가까운 점으로 옮긴다. 근처에 내비메시가 없으면 갈 수 없는 곳이다.
	// [테스트] 에이전트 번호는 0으로 고정한다. 캐릭터 크기에 맞는 번호를 구하는 건 나중에 한다.
	constexpr int32 TestAgentIndex = 0;
	FNavigationSystem* Nav = World->GetNavigationSystem();
	FVector NavPoint;
	const bool bOnNavMesh = Nav && Nav->IsBuilt() && Nav->ProjectPointToNavigation(Hit.ImpactPoint, NavPoint, TestAgentIndex);

	KRS_LOG(Info, "Pick: ({:.1f}, {:.1f}, {:.1f}) -> NavMesh {} ({:.1f}, {:.1f}, {:.1f}){}",
	        Hit.ImpactPoint.X, Hit.ImpactPoint.Y, Hit.ImpactPoint.Z, bOnNavMesh ? "OK" : "FAIL",
	        NavPoint.X, NavPoint.Y, NavPoint.Z, (Nav && Nav->IsBuilt()) ? "" : " (NavMesh not built)");

	ClearClickMarkers();
	// 새 클릭은 이전 경로를 취소한다. 길을 찾으면 아래에서 새로 보관한다.
	ClearPath();
	if (bOnNavMesh)
	{
		// 캐릭터 위치에서 목적지까지의 경로 점을 받아 보관한다. Success와 PartialPath만 경로 점이 채워진다.
		TArray<FVector> Waypoints;
		const FVector StartLocation = GetPawn() ? GetPawn()->GetActorLocation() : Hit.ImpactPoint;
		const ENavPathResult PathResult = Nav->FindPath(StartLocation, NavPoint, Waypoints, TestAgentIndex);
		KRS_LOG(Info, "FindPath: {} ({} waypoints)", NavPathResultToString(PathResult), Waypoints.Num());
		if (PathResult == ENavPathResult::Success || PathResult == ENavPathResult::PartialPath)
		{
			CurrentPath.PathPoints = Waypoints;
			CurrentPath.GoalLocation = NavPoint;
			CurrentPath.bIsPartial = (PathResult == ENavPathResult::PartialPath);
			PathIndex = 1; // [0]은 시작점을 내비메시에 옮긴 점이라 건너뛴다
		}

		SpawnClickMarker(0, Hit.ImpactPoint, Hit.ImpactNormal, "Engine/Icons/ClickMarker.png");    // 노랑: 클릭한 지점
		SpawnClickMarker(1, NavPoint, Hit.ImpactNormal, "Engine/Icons/ClickMarkerNav.png");        // 파랑: 내비메시 위 지점
	}
	else
	{
		SpawnClickMarker(2, Hit.ImpactPoint, Hit.ImpactNormal, "Engine/Icons/ClickMarkerFail.png"); // 빨간 X: 갈 수 없음
	}
}

void AMyPlayerController::ClearPath()
{
	CurrentPath.Reset();
	PathIndex = 0;
}

void AMyPlayerController::UpdatePathFollowing(float DeltaTime)
{
	// 경로 이동은 커서 모드(F9)에서만 한다. 모드를 끄면 진행 중인 경로를 취소한다.
	if (!bShowMouseCursor)
	{
		if (CurrentPath.IsValid())
			ClearPath();
		return;
	}
	APawn* ControlledPawn = GetPawn();
	if (!ControlledPawn || !CurrentPath.IsValid())
		return;

	// 현재 점에 충분히 가까우면 다음 점으로 넘어간다. 한 틱에 여러 점이 가까우면 연달아 넘어간다.
	// 도착 판정은 수평(XY) 거리만 쓴다. 경로 점은 내비메시 표면 위라 캡슐 중심과 높이가 다르다.
	const FVector Location = ControlledPawn->GetActorLocation();
	FVector ToTarget;
	float Distance = 0.0f;
	while (PathIndex < CurrentPath.PathPoints.Num())
	{
		ToTarget = CurrentPath.PathPoints[PathIndex] - Location;
		ToTarget.Z = 0.0f;
		Distance = ToTarget.Size();
		if (Distance > PathAcceptanceRadius)
			break;
		++PathIndex;
	}

	if (PathIndex >= CurrentPath.PathPoints.Num())
	{
		KRS_LOG(Info, "Path following: arrived{}", CurrentPath.bIsPartial ? " (partial path)" : "");
		ClearPath();
		return;
	}

	ControlledPawn->AddMovementInput(ToTarget / Distance, 1.0f);
}

void AMyPlayerController::ClearClickMarkers()
{
	for (int32 Slot = 0; Slot < ClickMarkerSlotCount; ++Slot)
	{
		if (ClickMarkers[Slot])
		{
			ClickMarkers[Slot]->Destroy();
			ClickMarkers[Slot] = nullptr;
		}
	}
}

void AMyPlayerController::SpawnClickMarker(int32 Slot, const FVector& Location, const FVector& Normal, const char* TexturePath)
{
	UWorld* World = GetWorld();
	if (!World || Slot < 0 || Slot >= ClickMarkerSlotCount)
		return;
	if (ClickMarkers[Slot])
	{
		ClickMarkers[Slot]->Destroy();
		ClickMarkers[Slot] = nullptr;
	}

	// 마커는 지형에만 그린다. 이 월드에서 지형(랜드스케이프)이 아닌 모든 컴포넌트는 데칼을 받지 않게 한다.
	// (캐릭터, 오브젝트 위로 마커가 번지지 않게 하려는 것이고, 클릭할 때마다 훑어서 나중에 생긴 것도 처리한다)
	for (TObjectIterator<UPrimitiveComponent> It; It; ++It)
	{
		UPrimitiveComponent* Primitive = *It;
		if (!Primitive || Primitive->GetWorld() != World || !Primitive->bReceivesDecals || Cast<ULandscapeComponent>(Primitive))
			continue;
		Primitive->bReceivesDecals = false;
		Primitive->MarkRenderStateDirty();
	}

	// 데칼은 자기 X축 방향으로 투영하므로, X축이 표면 안쪽(-Normal)을 향하게 돌린다
	const FVector XAxis(1.0f, 0.0f, 0.0f);
	const FVector Dir = (-Normal).Normalized();
	const FVector Axis = XAxis ^ Dir;
	FQuat Rotation = FQuat::Identity();
	if (Axis.Dot(Axis) > 1e-6f)
	{
		const float Angle = std::acos(FMath::Clamp(XAxis.Dot(Dir), -1.0f, 1.0f));
		Rotation = FQuat::MakeFromAxisAngle(Axis.Normalized(), Angle);
		// 회전 방향 규칙이 어느 쪽이든 X축이 Dir과 맞도록 맞는 쪽을 고른다
		if (Rotation.GetForwardVector().Dot(Dir) < 0.999f)
			Rotation = FQuat::MakeFromAxisAngle(Axis.Normalized(), -Angle);
	}
	else if (XAxis.Dot(Dir) < 0.0f)
	{
		Rotation = FQuat::MakeFromAxisAngle(FVector(0.0f, 0.0f, 1.0f), 3.14159265f);
	}

	const FTransform Transform(Rotation.ToFRotator(), Location, FVector(1.0f, 1.0f, 1.0f));
	ADecalActor* Actor = World->SpawnActor<ADecalActor>(NAME_None, &Transform);
	if (!Actor)
		return;

	UDecalComponent* Decal = Actor->GetDecalComponent();
	Decal->SetDecalTexture(UAssetManager::Get().LoadTexture(TexturePath));
	Decal->SetExtent(FVector(ClickMarkerDepth, ClickMarkerStartHalfSize, ClickMarkerStartHalfSize));
	Decal->SetFadeTimes(0.0f, 0.08f, ClickMarkerLife - 0.08f - 0.25f, 0.25f);
	Decal->SetPerspective(false);
	Decal->SetAdditive(false);

	ClickMarkers[Slot] = Actor;
	ClickMarkerAges[Slot] = 0.0f;
}

void AMyPlayerController::UpdateClickMarker(float DeltaTime)
{
	for (int32 Slot = 0; Slot < ClickMarkerSlotCount; ++Slot)
	{
		if (!ClickMarkers[Slot])
			continue;

		ClickMarkerAges[Slot] += DeltaTime;
		if (ClickMarkerAges[Slot] >= ClickMarkerLife)
		{
			ClickMarkers[Slot]->Destroy();
			ClickMarkers[Slot] = nullptr;
			continue;
		}

		// 마커가 바깥에서 중심으로 빠르게 모였다가 멈춘다 (데칼 투영 범위를 줄여 안으로 움직인다)
		const float Gather = FMath::Clamp(ClickMarkerAges[Slot] / ClickMarkerGatherTime, 0.0f, 1.0f);
		const float Eased = 1.0f - (1.0f - Gather) * (1.0f - Gather);
		const float HalfSize = ClickMarkerStartHalfSize + (ClickMarkerEndHalfSize - ClickMarkerStartHalfSize) * Eased;
		ClickMarkers[Slot]->GetDecalComponent()->SetExtent(FVector(ClickMarkerDepth, HalfSize, HalfSize));
	}
}

UCameraModifier_Photo* AMyPlayerController::GetPhotoModifier(bool bCreate)
{
	APlayerCameraManager* PCM = GetCameraManager();
	if (!PCM) return nullptr;

	auto* Modifier = static_cast<UCameraModifier_Photo*>(
		PCM->FindCameraModifierByClass(UCameraModifier_Photo::StaticClass()));
	if (!Modifier && bCreate)
	{
		Modifier = NewObject<UCameraModifier_Photo>(PCM);
		PCM->AddCameraModifier(Modifier);

		// 뷰파인더는 모디파이어 상태를 매 프레임 직접 읽으므로 여기서 포인터를 들고 있지 않는다.
		// PIE가 끝나면 뷰포트가 위젯을 지운다
		UViewfinderWidget* Viewfinder = NewObject<UViewfinderWidget>();
		Viewfinder->SetOwningWorld(GetWorld());
		Viewfinder->AddToViewport(100);
	}
	return Modifier;
}

bool AMyPlayerController::IsPhotoModeActive()
{
	UCameraModifier_Photo* Photo = GetPhotoModifier(false);
	return Photo && Photo->IsPhotoModeActive();
}

bool AMyPlayerController::HandlePhotoKey(int32 Key)
{
	if (Key == static_cast<int32>(EKeyCode::C))
	{
		if (UCameraModifier_Photo* Photo = GetPhotoModifier(true))
			Photo->TogglePhotoMode();
		return true;
	}

	if (!IsPhotoModeActive()) return false;
	UCameraModifier_Photo* Photo = GetPhotoModifier(false);

	// 위/아래: 조리개를 열고 조인다. 오른쪽/왼쪽: 셔터를 빠르게/느리게
	if (Key == static_cast<int32>(EKeyCode::Up))    { Photo->StepAperture(-1); return true; }
	if (Key == static_cast<int32>(EKeyCode::Down))  { Photo->StepAperture(+1); return true; }
	if (Key == static_cast<int32>(EKeyCode::Right)) { Photo->StepShutter(+1);  return true; }
	if (Key == static_cast<int32>(EKeyCode::Left))  { Photo->StepShutter(-1);  return true; }
	// F: AF를 다시 켜거나 끈다 (휠을 돌리면 MF로 넘어간다)
	if (Key == static_cast<int32>(EKeyCode::F))     { Photo->ToggleAutoFocus(); return true; }
	// G: 자동 노출(AE)과 수동 노출을 바꾼다
	if (Key == static_cast<int32>(EKeyCode::G))     { Photo->ToggleAutoExposure(); return true; }
	// H: 35mm 한 컷(3:2)과 하프 프레임(3:4 세로)을 바꾼다
	if (Key == static_cast<int32>(EKeyCode::H))     { Photo->ToggleHalfFrame(); return true; }

	if (Key == static_cast<int32>(EKeyCode::LButton))
	{
		Photo->TriggerShutter();
		return true;
	}
	// 카메라를 들고 있는 동안 우클릭 공격, 점프, E 슬라이드·R 구르기는 막는다 (Q/E는 카메라 위아래로 쓴다)
	if (Key == static_cast<int32>(EKeyCode::RButton) || Key == static_cast<int32>(EKeyCode::Space) ||
		Key == static_cast<int32>(EKeyCode::E) || Key == static_cast<int32>(EKeyCode::R))
		return true;
	return false;
}

void AMyPlayerController::InputKey(int32 Key, bool bDown)
{
	// Super가 bKeyDown을 갱신하므로, 눌림 순간 판정은 호출 전에 이전 상태를 잡아 둔다
	const bool bJustPressed = bDown && !IsKeyDown(Key);
	const bool bJustReleased = !bDown && IsKeyDown(Key);
	Super::InputKey(Key, bDown);

	// 차량: Space 핸드브레이크 (누르는 동안). WASD는 AddMovementInput으로 이동 컴포넌트가 받는다.
	if (Key == static_cast<int32>(EKeyCode::Space) && (bJustPressed || bJustReleased) &&
		(!IsPhotoModeActive() || bJustReleased))
	{
		if (AWheeledVehicle* Vehicle = Cast<AWheeledVehicle>(GetPawn()))
		{
			if (UWheeledVehicleMovementComponent* VehicleMovement = Vehicle->GetVehicleMovementComponent())
				VehicleMovement->SetHandbrakeInput(bDown);
		}
	}


	if (!bJustPressed)
		return;

	// F9: 마우스 커서 표시를 토글한다 (UE에서는 입력 이벤트가 SetShowMouseCursor를 부르는 것과 같다)
	if (Key == static_cast<int32>(EKeyCode::F9))
	{
		// 캐릭터가 아닌 폰(차량 등)은 커서 모드를 켜지 않는다
		if (Cast<AMyCharacter>(GetPawn()))
			bShowMouseCursor = !bShowMouseCursor;
		return;
	}
	// 커서 모드에서 우클릭: 커서 아래 지형을 찾아 클릭 마커(테스트용 데칼)를 띄운다. 공격 대신 피킹이 된다.
	if (bShowMouseCursor && Key == static_cast<int32>(EKeyCode::RButton))
	{
		PickUnderCursor();
		return;
	}

	if (HandlePhotoKey(Key)) return;

	if (Key == static_cast<int32>(EKeyCode::LButton))
	{
		if (auto* Kurisu = Cast<AKurisuCharacter>(GetPawn())) { Kurisu->Jab(); }
		else if (AMyCharacter* MyCharacter = Cast<AMyCharacter>(GetPawn()))
		{
			MyCharacter->Attack();
		}
	}

	if (auto* Kurisu = Cast<AKurisuCharacter>(GetPawn())) {
		if (Key == static_cast<int32>(EKeyCode::RButton)) Kurisu->Punch();
		if (Key == static_cast<int32>(EKeyCode::R)) Kurisu->Roll();
		if (Key == static_cast<int32>(EKeyCode::E)) Kurisu->Slide();
	}

	if (Key == static_cast<int32>(EKeyCode::Space))
	{
		// UE 템플릿처럼 모든 ACharacter가 점프한다. Jump는 virtual이라 AMyCharacter의 override(애님 IsJumping)도 그대로 탄다.
		if (ACharacter* Character = Cast<ACharacter>(GetPawn()))
		{
			Character->Jump();
		}
	}

	// 차량: R 차 되돌리기 (뒤집혔을 때)
	if (Key == static_cast<int32>(EKeyCode::R))
	{
		if (AWheeledVehicle* Vehicle = Cast<AWheeledVehicle>(GetPawn()))
		{
			if (UWheeledVehicleMovementComponent* VehicleMovement = Vehicle->GetVehicleMovementComponent())
				VehicleMovement->ResetVehicle();
		}
	}
}
