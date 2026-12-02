#pragma once

#include "GameFramework/WheeledVehicle.h"
#include "RockCrawlerVehicle.generated.h"

// 짧고 높은 차체, 차체 밖으로 뺀 대형 타이어, 저속 4륜구동을 갖춘 산악 차량.
UCLASS()
class ARockCrawlerVehicle : public AWheeledVehicle
{
	GENERATED_BODY()
public:
	ARockCrawlerVehicle();
};
