#include "EnginePCH.h"
#include "GameFramework/Actor/RockCrawlerVehicle.h"
#include "Asset/AssetManager.h"
#include "Components/BoxComponent.h"
#include "Components/StaticMeshComponent.h"
#include "Components/WheeledVehicleMovementComponent.h"
#include "GameFramework/SpringArmComponent.h"
#include "Render/Material.h"
#include <cmath>

namespace
{
	UMaterial* ColorMaterial(float R, float G, float B, float Shininess = 16.0f)
	{
		UMaterial* Material = UMaterial::CreateInstance(UAssetManager::GetAssetByPath<UMaterial>("DefaultMaterial"));
		if (Material)
		{
			Material->BaseColor = FVector4(R, G, B, 1.0f);
			Material->Shininess = Shininess;
		}
		return Material;
	}
}

ARockCrawlerVehicle::ARockCrawlerVehicle()
{
	// 앞뒤 차체를 줄여 타이어 접지점이 범퍼보다 먼저 턱에 도달하게 한다.
	GetChassis()->BoxExtent = FVector(190.0f, 100.0f, 35.0f);
	UWheeledVehicleMovementComponent* Movement = GetVehicleMovementComponent();
	Movement->Mass = 2400.0f;
	Movement->COMOffset = FVector(0.0f, 0.0f, -45.0f);
	Movement->InertiaTensorScale = FVector(1.4f, 1.25f, 1.5f);
	Movement->DifferentialSetup.DifferentialType = EVehicleDifferential4W::LimitedSlip_4W;
	Movement->DifferentialSetup.FrontRearSplit = 0.5f;
	Movement->DifferentialSetup.CentreBias = 3.0f;
	Movement->DifferentialSetup.FrontBias = 3.0f;
	Movement->DifferentialSetup.RearBias = 3.0f;
	for (int32 Index = 0; Index < Movement->WheelSetups.Num(); ++Index)
	{
		FWheelSetup& Setup = Movement->WheelSetups[Index];
		Setup.AdditionalOffset = FVector(Index < 2 ? 210.0f : -210.0f, Index % 2 == 0 ? -140.0f : 140.0f, -65.0f);
		FVehicleWheelData& Wheel = Setup.Wheel;
		Wheel.ShapeRadius = 72.0f;
		Wheel.ShapeWidth = 48.0f;
		Wheel.Mass = 55.0f;
		Wheel.SuspensionMaxRaise = 45.0f;
		Wheel.SuspensionMaxDrop = 55.0f;
		// 이 엔진의 고유진동수 단위는 rad/s다. 긴 스트로크에서도 차체가 과하게 출렁이지 않게 한다.
		Wheel.SuspensionNaturalFrequency = 8.5f;
		Wheel.SuspensionDampingRatio = 0.95f;
		Wheel.FrictionScale = 1.5f;
		Wheel.SteerAngle = Index < 2 ? 38.0f : 0.0f;
		Wheel.MaxBrakeTorque = 4000.0f;
		Wheel.MaxHandBrakeTorque = 7500.0f;
	}
	Movement->EngineSetup.MaxRPM = 4200.0f;
	Movement->EngineSetup.TorqueCurve.Keys.Empty();
	Movement->EngineSetup.TorqueCurve.AddKey(0.0f, 700.0f);
	Movement->EngineSetup.TorqueCurve.AddKey(1200.0f, 1050.0f);
	Movement->EngineSetup.TorqueCurve.AddKey(2600.0f, 1000.0f);
	Movement->EngineSetup.TorqueCurve.AddKey(4200.0f, 650.0f);
	Movement->TransmissionSetup.FinalRatio = 6.0f;
	Movement->TransmissionSetup.GearSwitchTime = 0.25f;
	Movement->TransmissionSetup.GearAutoBoxLatency = 1.0f;
	Movement->TransmissionSetup.ClutchStrength = 20.0f;
	Movement->TransmissionSetup.ForwardGears.Empty();
	for (float Ratio : {5.2f, 3.6f, 2.6f, 1.9f})
	{
		FVehicleGearData Gear;
		Gear.Ratio = Ratio;
		Gear.DownRatio = 0.35f;
		Gear.UpRatio = 0.8f;
		Movement->TransmissionSetup.ForwardGears.Add(Gear);
	}
	Movement->SteeringCurve.Keys.Empty();
	Movement->SteeringCurve.AddKey(0.0f, 1.0f);
	Movement->SteeringCurve.AddKey(20.0f, 0.6f);
	Movement->SteeringCurve.AddKey(50.0f, 0.3f);
	Movement->SteeringCurve.AddKey(80.0f, 0.15f);
	Movement->LowForwardSpeedSubStepCount = 8;
	Movement->HighForwardSpeedSubStepCount = 3;
	Movement->ThresholdLongitudinalSpeed = 800.0f;
	Movement->IdleBrakeInput = 0.3f;
	Movement->ResetLiftHeight = 200.0f;
	Movement->NotifySetupChanged();

	UMaterial* Paint = ColorMaterial(0.82f, 0.29f, 0.055f, 48.0f);
	UMaterial* Steel = ColorMaterial(0.07f, 0.08f, 0.09f);
	UMaterial* Rubber = ColorMaterial(0.025f, 0.03f, 0.035f, 3.0f);
	if (Rubber)
		Rubber->SpecularColor = FVector(0.03f, 0.03f, 0.03f);
	UMaterial* Light = ColorMaterial(1.0f, 0.88f, 0.56f, 64.0f);
	auto ResizePart = [&](const char* Name, const FVector& Location, const FVector& Size, UMaterial* Material = nullptr)
	{
		if (auto* Part = Cast<UStaticMeshComponent>(FindComponentByName(FName(Name))))
		{
			Part->SetRelativeLocation(Location);
			Part->SetRelativeScale3D(Size / 100.0f);
			if (Material)
				Part->SetMaterial(0, Material);
		}
	};
	ResizePart("Mesh", FVector(0, 0, 0), FVector(380, 190, 50), Paint);
	ResizePart("Cabin", FVector(-35, 0, 55), FVector(165, 170, 60));
	ResizePart("Roof", FVector(-35, 0, 89), FVector(180, 180, 8), Paint);
	ResizePart("Grille", FVector(192, 0, 7), FVector(5, 85, 22), Steel);
	ResizePart("Headlight_L", FVector(194, -70, 22), FVector(6, 30, 17), Light);
	ResizePart("Headlight_R", FVector(194, 70, 22), FVector(6, 30, 17), Light);
	ResizePart("Taillight_L", FVector(-194, -70, 10), FVector(6, 25, 14));
	ResizePart("Taillight_R", FVector(-194, 70, 10), FVector(6, 25, 14));
	ResizePart("Bumper_F", FVector(196, 0, -12), FVector(18, 195, 16), Steel);
	ResizePart("Bumper_R", FVector(-196, 0, -12), FVector(18, 195, 16), Steel);
	auto AddPart = [&](const FString& Name, USceneComponent* Parent, const FVector& Location, const FVector& Size, UMaterial* Material)
	{
		auto* Part = CreateDefaultSubobject<UStaticMeshComponent>(Name.c_str());
		Part->SetupAttachment(Parent);
		Part->SetRelativeLocation(Location);
		Part->SetRelativeScale3D(Size / 100.0f);
		Part->SetCollisionProfileName(FName("NoCollision"));
		Part->bGenerateOverlapEvents = false;
		Part->SetMaterial(0, Material);
		return Part;
	};
	AddPart("CrawlerHood", GetChassis(), FVector(98, 0, 32), FVector(175, 188, 15), Paint);
	AddPart("CrawlerSkidPlate", GetChassis(), FVector(0, 0, -31), FVector(335, 182, 8), Steel);
	AddPart("CrawlerWinch", GetChassis(), FVector(199, 0, 4), FVector(26, 62, 26), Steel);
	AddPart("CrawlerFairlead", GetChassis(), FVector(214, 0, 4), FVector(5, 38, 9), Light);
	for (int32 Side : {-1, 1})
	{
		const FString Suffix = Side < 0 ? "L" : "R";
		AddPart("CrawlerSlider_" + Suffix, GetChassis(), FVector(0, Side * 108.0f, -10), FVector(340, 12, 12), Steel);
		AddPart("CrawlerCageFront_" + Suffix, GetChassis(), FVector(65, Side * 94.0f, 66), FVector(7, 7, 95), Steel);
		AddPart("CrawlerCageRear_" + Suffix, GetChassis(), FVector(-130, Side * 94.0f, 66), FVector(7, 7, 95), Steel);
		AddPart("CrawlerCageRoof_" + Suffix, GetChassis(), FVector(-32, Side * 94.0f, 112), FVector(202, 7, 7), Steel);
		for (int32 Axle : {-1, 1})
			AddPart("CrawlerFender_" + Suffix + (Axle < 0 ? "R" : "F"), GetChassis(),
			        FVector(Axle * 210.0f, Side * 116.0f, 64), FVector(150, 24, 10), Steel);
	}
	AddPart("CrawlerRoofBar", GetChassis(), FVector(65, 0, 112), FVector(7, 195, 7), Steel);
	for (int32 Index = 0; Index < 4; ++Index)
		AddPart("CrawlerRoofLamp_" + std::to_string(Index), GetChassis(), FVector(68, -60.0f + Index * 40.0f, 122), FVector(13, 22, 15), Light);

	const char* Wheels[] = {"Wheel_FL", "Wheel_FR", "Wheel_RL", "Wheel_RR"};
	for (int32 WheelIndex = 0; WheelIndex < 4; ++WheelIndex)
	{
		auto* Tire = Cast<UStaticMeshComponent>(FindComponentByName(FName(Wheels[WheelIndex])));
		if (!Tire)
			continue;
		const FWheelSetup& Setup = Movement->WheelSetups[WheelIndex];
		Tire->SetMaterial(0, Rubber);
		Tire->GetAttachParent()->SetRelativeLocation(Setup.AdditionalOffset);
		Tire->SetRelativeScale3D(FVector(Setup.Wheel.ShapeRadius / 100.0f, Setup.Wheel.ShapeRadius / 100.0f, Setup.Wheel.ShapeWidth / 100.0f));
		// 타이어 자식이라 서스펜션·조향·구르는 회전과 크기를 함께 따른다.
		for (int32 LugIndex = 0; LugIndex < 16; ++LugIndex)
		{
			const float Degrees = LugIndex * 22.5f;
			const float Angle = Degrees * 3.14159265f / 180.0f;
			auto* Lug = AddPart("CrawlerTread_" + std::to_string(WheelIndex) + "_" + std::to_string(LugIndex), Tire,
			                    FVector(std::cos(Angle) * 100.0f, std::sin(Angle) * 100.0f, 0), FVector(10, 22, 108), Rubber);
			Lug->SetRelativeRotation(FRotator(0, Degrees, 0));
		}
	}
	auto* Spare = AddPart("CrawlerSpareTire", GetChassis(), FVector(-190, 0, 108), FVector(58, 58, 36), Rubber);
	Spare->SetStaticMesh(UAssetManager::GetAssetByPath<UStaticMesh>("Cylinder"));
	// 메시 교체는 재질과 충돌 설정을 초기화하므로 시각용 설정을 다시 적용한다.
	Spare->SetMaterial(0, Rubber);
	Spare->SetCollisionProfileName(FName("NoCollision"));
	Spare->SetRelativeRotation(FRotator(90, 0, 0));
	if (auto* Arm = Cast<USpringArmComponent>(FindComponentByName(FName("SpringArm"))))
	{
		Arm->TargetArmLength = 1000.0f;
		Arm->TargetOffset = FVector(0, 0, 175);
	}
}
