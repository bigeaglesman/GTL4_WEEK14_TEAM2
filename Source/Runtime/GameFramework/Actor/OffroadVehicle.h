#pragma once

#include "GameFramework/WheeledVehicle.h"
#include "OffroadVehicle.generated.h"

// 산악형으로 개조한 승용차. 기본 AWheeledVehicle의 상자 차체는 그대로 쓰고 차량 설정만 바꾼다.
// 큰 바퀴와 긴 서스펜션으로 지상고를 높이고, 마찰과 토크를 키워 거친 지형을 오르게 한다.
UCLASS()
class AOffroadVehicle : public AWheeledVehicle
{
	GENERATED_BODY()
public:
	AOffroadVehicle();
};
