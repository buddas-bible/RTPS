#pragma once

#include "CoreMinimal.h"
#include "RTPSGrassTypes.generated.h"

#pragma region Grass Type

UENUM( BlueprintType )
enum class ERTPSGrassType : uint8
{
    None,       // 잔디 없음
    Normal,     // 일반 잔디
    Dry         // 마른 잔디
};

UENUM( BlueprintType )
enum class ERTPSGrassDataSource : uint8
{
    Unknown,
    Distribution,
    PCG,
    Landscape
};

#pragma endregion

#pragma region Fire State

enum class ERTPSGrassFireState : uint8
{
    Unburned,       // 불타지 않음
    Burning,        // 불타는 중
	Extinguished,   // 불이 꺼짐
    Burned,         // 불 다 탔음
	Consumed        // 불 다 타고 잔디가 사라짐
};

#pragma endregion
