#include "EnginePCH.h"
#include "CharacterMovementComponent.h"
#include "GameFramework/Pawn.h"
#include "GameFramework/Character.h"
#include "Components/SkeletalMeshComponent.h"
#include "Components/CapsuleComponent.h"
#include "Collision/HitResult.h"
#include "Engine/World.h"
#include "UObject/Casts.h"
#include <algorithm>
#include <cmath>

UCharacterMovementComponent::UCharacterMovementComponent()
{
	PrimaryComponentTick.bCanEverTick = true;
	Velocity = FVector::ZeroVector;
}

void UCharacterMovementComponent::InitializeComponent()
{
	Super::InitializeComponent();
}

bool UCharacterMovementComponent::MoveUpdatedComponent(const FVector& Delta, const FRotator& NewRotation, bool bSweep, FHitResult* Hit)
{
	if (!UpdatedComponent)
		return false;
	if (!bSweep || !CanUseFloor() || Delta.SizeSquared() <= SMALL_NUMBER)
		return Super::MoveUpdatedComponent(Delta, NewRotation, false, Hit);

	FHitResult LocalHit;
	FHitResult& Result = Hit ? *Hit : LocalHit;
	const FVector Start = UpdatedComponent->GetWorldLocation();
	UWorld* World = GetOwner()->GetWorld();
	FCollisionQueryParams Params(GetOwner());
	// 접촉 상태에서 다시 스윕할 때 수치 오차로 초기 겹침이 되지 않도록 1mm 여유를 둔다.
	const float Radius = std::max(GetCapsuleRadius() - 0.1f, 0.1f);
	const float HalfHeight = std::max(GetCapsuleHalfHeight() - 0.1f, Radius);
	const FCollisionShape Shape = FCollisionShape::MakeCapsule(Radius, HalfHeight);
	auto Sweep = [&]()
	{
		return World->SweepSingleByChannel(Result, Start, Start + Delta, NewRotation.Quaternion(), ECC_Pawn, Shape, Params);
	};
	bool bBlocked = Sweep();
	if (bBlocked && Result.bStartPenetrating && Result.ImpactNormal.Dot(Delta) >= 0.0f)
	{
		// 이미 겹친 표면에서 빠져나가는 이동만 허용한다. 다른 장애물은 다시 스윕해 검사한다.
		Params.bFindInitialOverlaps = false;
		bBlocked = Sweep();
	}
	FVector Destination = Start + Delta;
	if (bBlocked)
		Destination = Result.bStartPenetrating ? Start : Start + Delta * Result.Time + Result.ImpactNormal * 0.1f;
	UpdatedComponent->SetWorldLocationAndRotation(Destination, NewRotation, false);
	return !bBlocked;
}

void UCharacterMovementComponent::TickComponent(float DeltaTime)
{
	Super::TickComponent(DeltaTime);
	if (!PawnOwner || !UpdatedComponent || DeltaTime <= 0.0f)
		return;

	const FVector InputVector = ConsumeInputVector();
	ControlledCharacterMove(InputVector, DeltaTime);
}

void UCharacterMovementComponent::ControlledCharacterMove(const FVector& InputVector, float DeltaTime)
{
	Acceleration = ScaleInputAcceleration(ConstrainInputAcceleration(InputVector));
	PerformMovement(DeltaTime);
}

FVector UCharacterMovementComponent::ConstrainInputAcceleration(const FVector& InputAcceleration) const
{
	return FVector(InputAcceleration.X, InputAcceleration.Y, 0.0f);
}

FVector UCharacterMovementComponent::ScaleInputAcceleration(const FVector& InputAcceleration) const
{
	return InputAcceleration.GetClampedToMaxSize(1.0f) * MaxAcceleration;
}

void UCharacterMovementComponent::PerformMovement(float DeltaTime)
{
	if (MovementMode == ECharacterMovementMode::Falling)
	{
		DiscardRootMotion();
		PhysFalling(DeltaTime);
		PhysicsRotation(DeltaTime);
		UpdateComponentVelocity();
		return;
	}

	// 루트 모션은 회전까지 직접 정하므로 PhysicsRotation을 하지 않는다
	const bool bRootMotion = ApplyRootMotion(DeltaTime);
	if (!bRootMotion)
		PhysWalking(DeltaTime);

	MaintainFloor();

	if (!bRootMotion)
		PhysicsRotation(DeltaTime);
	UpdateComponentVelocity();
}

void UCharacterMovementComponent::PhysWalking(float DeltaTime)
{
	CalcVelocity(DeltaTime, GroundFriction, BrakingDecelerationWalking);
	Velocity.Z = 0.0f;

	const FVector Delta = Velocity * DeltaTime;
	if (Delta.SizeSquared() > SMALL_NUMBER)
		SafeMoveWithSlide(Delta, UpdatedComponent->GetWorldRotation());
}

void UCharacterMovementComponent::PhysFalling(float DeltaTime)
{
	// 수평: 입력은 AirControl 비율만 쓰고, 마찰·제동은 없다 (UE FallingLateralFriction/BrakingDecelerationFalling = 0)
	const float VerticalSpeed = Velocity.Z;
	Velocity.Z = 0.0f;
	const FVector InputAcceleration = Acceleration;
	Acceleration = InputAcceleration * AirControl;
	CalcVelocity(DeltaTime, 0.0f, 0.0f);
	Acceleration = InputAcceleration; // 회전(bOrientRotationToMovement)은 원래 입력 방향을 쓴다

	const FRotator Rotation = UpdatedComponent->GetWorldRotation();
	const FVector Horizontal = Velocity * DeltaTime;
	if (Horizontal.SizeSquared() > SMALL_NUMBER)
		SafeMoveWithSlide(Horizontal, Rotation); // 벽에 막히면 미끄러진다 (Velocity.Z는 아직 0)

	// 수직: 중력 적분 (사다리꼴)
	const float GravityZ = -Gravity * GravityScale; // 월드 단위 cm/s²
	const float NewVerticalSpeed = std::max(VerticalSpeed + GravityZ * DeltaTime, -TerminalVelocity);
	const float DeltaZ = 0.5f * (VerticalSpeed + NewVerticalSpeed) * DeltaTime;
	Velocity.Z = NewVerticalSpeed;

	if (DeltaZ > 0.0f)
	{
		// 올라가는 중: 천장에 막히면 SafeMoveWithSlide가 위쪽 속도를 없앤다
		SafeMoveWithSlide(FVector(0.0f, 0.0f, DeltaZ), Rotation);
		return;
	}

	// 보행 가능한 바닥이 아니어도 충돌은 막아야 한다. 급경사에서 FindFloor 실패 후 관통하던 경로다.
	const FVector Down(0.0f, 0.0f, DeltaZ);
	FHitResult Hit;
	if (MoveUpdatedComponent(Down, Rotation, true, &Hit))
		return;
	if (IsWalkableFloor(Hit))
	{
		ProcessLanded(Hit);
		return;
	}
	// 급경사는 Falling을 유지하고 표면을 따라 미끄러진다. 미끄러지는 이동도 충돌 검사한다.
	HandleImpact(Hit, 0.0f, Down);
	const FVector Normal = Hit.ImpactNormal;
	const float IntoSurface = Velocity.Dot(Normal);
	if (IntoSurface < 0.0f)
		Velocity = Velocity - Normal * IntoSurface;
	FVector Slide = ComputeSlideVector(Down, 1.0f - Hit.Time, Normal, Hit);
	Slide.Z = std::min(Slide.Z, 0.0f);
	FHitResult SlideHit;
	if (Slide.SizeSquared() > SMALL_NUMBER && !MoveUpdatedComponent(Slide, Rotation, true, &SlideHit) && IsWalkableFloor(SlideHit))
		ProcessLanded(SlideHit);
}

void UCharacterMovementComponent::MaintainFloor()
{
	if (!CanUseFloor())
		return;

	FHitResult Floor;
	if (FindFloor(MaxStepHeight, Floor))
	{
		// FindFloor가 허용한 경사·턱 높이 안에서만 발을 바닥에 붙인다.
		const float Gap = Floor.Distance - GetCapsuleHalfHeight();
		// 내려갈 때는 스윕한다. 구가 못 본 계단 모서리에 캡슐 반구가 걸려 있으면 거기서 멈춘다
		// (순간이동하면 모서리에 박혀 다음 이동이 모두 막힌다)
		if (Gap > KINDA_SMALL_NUMBER)
		{
			FHitResult DownHit(1.0f);
			MoveUpdatedComponent(FVector(0.0f, 0.0f, -Gap), UpdatedComponent->GetWorldRotation(), true, &DownHit);
		}
		else if (Gap < -KINDA_SMALL_NUMBER)
		{
			MoveUpdatedComponent(FVector(0.0f, 0.0f, -Gap), UpdatedComponent->GetWorldRotation(), false, nullptr);
		}
		return;
	}

	// 발밑에 바닥이 없다 (절벽 끝): 떨어진다
	if (GravityScale > 0.0f)
	{
		Velocity.Z = 0.0f;
		SetMovementMode(ECharacterMovementMode::Falling);
	}
}

bool UCharacterMovementComponent::FindFloor(float ExtraDistance, FHitResult& OutHit) const
{
	if (!CanUseFloor())
		return false;

	const FVector Center = UpdatedComponent->GetWorldLocation();
	const float HalfHeight = GetCapsuleHalfHeight();
	const float Extra = std::max(ExtraDistance, 0.0f);
	const float StepUp = IsMovingOnGround() ? std::max(MaxStepHeight, 0.0f) : 0.0f;
	const FVector Start = Center + FVector(0.0f, 0.0f, StepUp);
	UWorld* World = GetOwner()->GetWorld();
	FCollisionQueryParams Params(GetOwner());
	Params.bFindInitialOverlaps = false;
	auto AcceptFloor = [&](FHitResult Hit, float Radius) -> bool
	{
		if (!IsWalkableFloor(Hit))
			return false;
		// 스윕 시작점의 높이와 구 반지름을 제거해 기존 중심~바닥 거리 규약으로 맞춘다.
		Hit.Distance += Radius - StepUp;
		if (HalfHeight - Hit.Distance > StepUp + 0.1f)
			return false; // 높은 장애물이나 초기 겹침을 해소하려고 위로 순간이동하지 않는다.
		OutHit = Hit;
		return true;
	};

	// 렌더 메시의 확장 AABB가 아니라 공·지형의 실제 형상과 표면 법선을 검사한다.
	const float Radius = GetCapsuleRadius();
	if (Radius > KINDA_SMALL_NUMBER && Radius < HalfHeight)
	{
		const FVector End = Start - FVector(0.0f, 0.0f, HalfHeight - Radius + StepUp + Extra);
		FHitResult SphereHit;
		if (World->SweepSingleByChannel(SphereHit, Start, End, FQuat(), ECC_Pawn,
		                                FCollisionShape::MakeSphere(Radius), Params))
		{
			if (AcceptFloor(SphereHit, Radius))
				return true;
			// 구가 낮은 턱의 모서리에 닿으면 스윕 법선은 기울어질 수 있다.
			// 발 반경 안의 실제 윗면을 레이로 확인해 평평한 턱과 가파른 곡면을 구분한다.
			if (!SphereHit.bStartPenetrating)
			{
				const FVector EdgeDirection = FVector(SphereHit.ImpactPoint.X - Center.X, SphereHit.ImpactPoint.Y - Center.Y, 0.0f).GetSafeNormal();
				const FVector EdgeStart(SphereHit.ImpactPoint.X + EdgeDirection.X * 0.1f,
				                        SphereHit.ImpactPoint.Y + EdgeDirection.Y * 0.1f, Start.Z);
				const FVector EdgeEnd = EdgeStart - FVector(0.0f, 0.0f, HalfHeight + StepUp + Extra);
				FHitResult EdgeHit;
				if (World->LineTraceSingleByChannel(EdgeHit, EdgeStart, EdgeEnd, ECC_Pawn, Params) && AcceptFloor(EdgeHit, 0.0f))
					return true;
			}
		}
	}

	// 구가 옆 장애물의 가파른 면에 닿았어도 발 바로 아래에 서 있을 바닥이 있는지 다시 확인한다.
	FHitResult LineHit;
	const FVector End = Start - FVector(0.0f, 0.0f, HalfHeight + StepUp + Extra);
	return World->LineTraceSingleByChannel(LineHit, Start, End, ECC_Pawn, Params) && AcceptFloor(LineHit, 0.0f);
}

bool UCharacterMovementComponent::IsWalkableFloor(const FHitResult& Hit) const
{
	const float WalkableZ = std::cos(FMath::DegreesToRadians(std::clamp(WalkableFloorAngle, 0.0f, 89.0f)));
	return Hit.bBlockingHit && !Hit.bStartPenetrating && Hit.ImpactNormal.Z >= WalkableZ;
}

float UCharacterMovementComponent::GetCapsuleRadius() const
{
	if (const UCapsuleComponent* Capsule = Cast<UCapsuleComponent>(UpdatedComponent))
		return Capsule->GetScaledCapsuleRadius();
	return 0.0f;
}

float UCharacterMovementComponent::GetCapsuleHalfHeight() const
{
	if (const UCapsuleComponent* Capsule = Cast<UCapsuleComponent>(UpdatedComponent))
		return Capsule->GetScaledCapsuleHalfHeight();
	return UpdatedComponent ? UpdatedComponent->GetCollisionRadius() : 0.0f;
}

bool UCharacterMovementComponent::CanUseFloor() const
{
	const AActor* Owner = GetOwner();
	return UpdatedComponent && Owner && Owner->GetActorEnableCollision() && Owner->GetWorld();
}

void UCharacterMovementComponent::SetMovementMode(ECharacterMovementMode NewMode)
{
	MovementMode = NewMode;
}

bool UCharacterMovementComponent::DoJump()
{
	if (!IsMovingOnGround() || !CanUseFloor() || JumpZVelocity <= 0.0f)
		return false;

	Velocity.Z = JumpZVelocity;
	SetMovementMode(ECharacterMovementMode::Falling);
	return true;
}

void UCharacterMovementComponent::ProcessLanded(const FHitResult& Hit)
{
	Velocity.Z = 0.0f;
	SetMovementMode(ECharacterMovementMode::Walking);

	if (ACharacter* Character = Cast<ACharacter>(PawnOwner))
		Character->Landed(Hit);
}

void UCharacterMovementComponent::DiscardRootMotion()
{
	const ACharacter* Character = Cast<ACharacter>(PawnOwner);
	USkeletalMeshComponent* Mesh = Character ? Character->SkeletalMeshComponent : nullptr;
	if (Mesh && Mesh->HasPendingRootMotion())
		Mesh->ConsumeRootMotion();
}

bool UCharacterMovementComponent::ApplyRootMotion(float DeltaTime)
{
	const ACharacter* Character = Cast<ACharacter>(PawnOwner);
	USkeletalMeshComponent* Mesh = Character ? Character->SkeletalMeshComponent : nullptr;
	if (!Mesh || !Mesh->HasPendingRootMotion())
	{
		return false;
	}

	// 월드 공간 delta. 걷기 중이므로 UE처럼 수직 이동은 버린다
	const FTransform Delta = Mesh->ConsumeRootMotion();
	const FVector Move(Delta.Location.X, Delta.Location.Y, 0.0f);
	Velocity = Move * (1.0f / DeltaTime); // 애니메이션 등에서 속도를 읽을 수 있게 남긴다

	// Root Motion의 전체 회전을 현재 회전 앞에 곱해 누적한다 (Pitch, Yaw, Roll).
	const FQuat NewQuat = (Delta.Rotation * FQuat(UpdatedComponent->GetWorldRotation())).Normalized();
	const FRotator NewRotation = NewQuat.ToFRotator();

	if (Move.SizeSquared() > SMALL_NUMBER)
		SafeMoveWithSlide(Move, NewRotation); // Sweep: 벽에 막힌다. 낮은 턱은 MaintainFloor가 올려 준다
	else
		MoveUpdatedComponent(FVector::ZeroVector, NewRotation, false, nullptr);

	UpdateComponentVelocity();
	return true;
}

namespace
{
	// UE FMath::FixedTurn: Current에서 Desired로 최단 방향으로 최대 DeltaRate도까지만 돈다
	float FixedTurn(float Current, float Desired, float DeltaRate)
	{
		if (DeltaRate <= 0.0f)
			return Current;
		const float Delta = FMath::UnwindDegrees(Desired - Current);
		if (std::abs(Delta) <= DeltaRate)
			return Desired;
		return FMath::NormalizeAxis(Current + (Delta > 0.0f ? DeltaRate : -DeltaRate));
	}
}

void UCharacterMovementComponent::PhysicsRotation(float DeltaTime)
{
	if (!bOrientRotationToMovement || !UpdatedComponent)
		return;

	const FRotator CurrentRotation = UpdatedComponent->GetWorldRotation();
	const FRotator DesiredRotation = ComputeOrientToMovementRotation(CurrentRotation);

	// 캐릭터는 수직을 유지한다 (UE ShouldRemainVertical): Pitch/Roll은 0, Yaw만 RotationRate로 돌린다
	FRotator NewRotation(0.0f, FixedTurn(CurrentRotation.Yaw, DesiredRotation.Yaw, RotationRate.Yaw * DeltaTime), 0.0f);
	if (std::abs(FMath::UnwindDegrees(NewRotation.Yaw - CurrentRotation.Yaw)) <= KINDA_SMALL_NUMBER &&
	    std::abs(CurrentRotation.Pitch) <= KINDA_SMALL_NUMBER && std::abs(CurrentRotation.Roll) <= KINDA_SMALL_NUMBER)
		return;

	// 위치는 그대로, 회전만 바꾼다
	MoveUpdatedComponent(FVector::ZeroVector, NewRotation, false, nullptr);
}

FRotator UCharacterMovementComponent::ComputeOrientToMovementRotation(const FRotator& CurrentRotation) const
{
	if (Acceleration.SizeSquared() < KINDA_SMALL_NUMBER * KINDA_SMALL_NUMBER)
		return CurrentRotation;

	FRotator Result;
	Result.LookDirection(Acceleration);
	return Result;
}

void UCharacterMovementComponent::CalcVelocity(float DeltaTime, float Friction, float BrakingDeceleration)
{
	if (Acceleration.SizeSquared() > SMALL_NUMBER)
	{
		// UE와 같이 가속 방향이 아닌 속도 성분을 Friction만큼 깎아 방향 전환을 빠르게 한다
		const float Speed = Velocity.Size();
		const FVector AccelDir = Acceleration.GetSafeNormal();
		Velocity = Velocity - (Velocity - AccelDir * Speed) * std::min(DeltaTime * Friction, 1.0f);
		Velocity = Velocity + Acceleration * DeltaTime;
		Velocity = Velocity.GetClampedToMaxSize(MaxWalkSpeed);
		return;
	}

	// 입력이 없으면 Friction 비율 감속 + 일정 감속. 0을 넘어 반대로 가지 않게 멈춘다
	const float Speed = Velocity.Size();
	if (Speed <= KINDA_SMALL_NUMBER)
	{
		Velocity = FVector::ZeroVector;
		return;
	}
	const float NewSpeed = std::max(Speed - (Speed * Friction + BrakingDeceleration) * DeltaTime, 0.0f);
	Velocity = Velocity * (NewSpeed / Speed);
}

void UCharacterMovementComponent::SafeMoveWithSlide(const FVector& Delta, const FRotator& NewRotation)
{
	FHitResult Hit(1.0f);
	if (MoveUpdatedComponent(Delta, NewRotation, true, &Hit))
		return;

	if (IsMovingOnGround() && !Hit.bStartPenetrating && !IsWalkableFloor(Hit) &&
	    std::abs(Delta.Z) <= KINDA_SMALL_NUMBER && TryStepUp(Delta * (1.0f - Hit.Time), NewRotation))
		return;

	HandleImpact(Hit, 0.0f, Delta);

	// 벽으로 들어가는 속도 성분을 없애고 남은 이동을 표면을 따라 한 번 더 시도한다
	const FVector Normal = Hit.ImpactNormal;
	const float VDotN = Velocity.Dot(Normal);
	if (VDotN < 0.0f)
		Velocity = Velocity - Normal * VDotN;

	FVector Slide = ComputeSlideVector(Delta, 1.0f - Hit.Time, Normal, Hit);
	if (!IsWalkableFloor(Hit) && Delta.Z <= 0.0f)
		Slide.Z = std::min(Slide.Z, 0.0f); // 벽·급경사의 충돌 법선으로 위로 기어오르지 않는다.
	if (Slide.SizeSquared() > SMALL_NUMBER)
		MoveUpdatedComponent(Slide, NewRotation, true, &Hit);
}

bool UCharacterMovementComponent::TryStepUp(const FVector& Delta, const FRotator& NewRotation)
{
	if (MaxStepHeight <= 0.0f || Delta.SizeSquared() <= SMALL_NUMBER)
		return false;
	const FVector Start = UpdatedComponent->GetWorldLocation();
	auto Restore = [&]()
	{
		MoveUpdatedComponent(Start - UpdatedComponent->GetWorldLocation(), NewRotation, false, nullptr);
		return false;
	};
	FHitResult Hit;
	if (!MoveUpdatedComponent(FVector(0.0f, 0.0f, MaxStepHeight), NewRotation, true, &Hit) ||
	    !MoveUpdatedComponent(Delta, NewRotation, true, &Hit))
		return Restore();
	FHitResult Floor;
	if (!FindFloor(MaxStepHeight, Floor))
		return Restore();
	const float Gap = Floor.Distance - GetCapsuleHalfHeight();
	const float Rise = UpdatedComponent->GetWorldLocation().Z - Gap - Start.Z;
	if (Rise < -0.1f || Rise > MaxStepHeight + 0.1f)
		return Restore();
	if (!MoveUpdatedComponent(FVector(0.0f, 0.0f, -Gap), NewRotation, true, &Hit) && !IsWalkableFloor(Hit))
		return Restore();
	return true;
}
