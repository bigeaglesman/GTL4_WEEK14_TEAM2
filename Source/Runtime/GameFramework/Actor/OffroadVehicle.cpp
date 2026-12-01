#include "EnginePCH.h"
#include "GameFramework/Actor/OffroadVehicle.h"
#include "Components/WheeledVehicleMovementComponent.h"

AOffroadVehicle::AOffroadVehicle()
{
	UWheeledVehicleMovementComponent* Movement = GetVehicleMovementComponent();
	if (!Movement)
		return;

	// 차체가 무거워지고 무게중심은 낮춰서 경사에서 잘 안 뒤집히게 한다
	Movement->Mass = 2200.0f;
	Movement->COMOffset = FVector(0.0f, 0.0f, -25.0f);

	for (int32 Index = 0; Index < Movement->WheelSetups.Num() && Index < 4; ++Index)
	{
		FWheelSetup& Setup = Movement->WheelSetups[Index];
		const bool bFront = Index < 2;
		const bool bLeft = (Index % 2) == 0;
		// 바퀴 중심을 섀시 아래로 더 내려서 지상고를 높인다 (기본 -40). 폭도 약간 넓힌다.
		Setup.AdditionalOffset = FVector(bFront ? 155.0f : -155.0f, bLeft ? -100.0f : 100.0f, -60.0f);

		FVehicleWheelData& Wheel = Setup.Wheel;
		Wheel.ShapeRadius = 50.0f;
		Wheel.ShapeWidth = 38.0f;
		Wheel.Mass = 50.0f;
		// 긴 서스펜션을 부드럽게: 울퉁불퉁한 지형에서 바퀴가 지면을 따라간다
		Wheel.SuspensionMaxRaise = 30.0f;
		Wheel.SuspensionMaxDrop = 40.0f;
		Wheel.SuspensionNaturalFrequency = 5.5f;
		Wheel.SuspensionDampingRatio = 0.8f;
		// 접지와 제동
		Wheel.FrictionScale = 1.5f;
		Wheel.MaxBrakeTorque = 3500.0f;
		Wheel.MaxHandBrakeTorque = 7000.0f;
	}

	// 낮은 회전수에서도 힘이 나오는 토크 곡선 (RPM, N·m)
	Movement->EngineSetup.TorqueCurve.Keys.Empty();
	Movement->EngineSetup.TorqueCurve.AddKey(0.0f, 1200.0f);
	Movement->EngineSetup.TorqueCurve.AddKey(2500.0f, 1700.0f);
	Movement->EngineSetup.TorqueCurve.AddKey(4500.0f, 1200.0f);
	Movement->NotifySetupChanged();
}
