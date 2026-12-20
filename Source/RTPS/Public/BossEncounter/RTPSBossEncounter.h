#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Character.h"
#include "GameFramework/GameModeBase.h"
#include "GameFramework/GameStateBase.h"
#include "GameFramework/PlayerController.h"
#include "RTPSBossEncounter.generated.h"

UCLASS(Abstract)
class RTPS_API ARTPSCombatCharacter : public ACharacter
{
    GENERATED_BODY()
public:
    ARTPSCombatCharacter();
};

UCLASS()
class RTPS_API ARTPSHero : public ARTPSCombatCharacter
{
    GENERATED_BODY()
public:
    ARTPSHero();
};

UCLASS()
class RTPS_API ARTPSAshKnight : public ARTPSCombatCharacter
{
    GENERATED_BODY()
public:
    ARTPSAshKnight();
};

UCLASS()
class RTPS_API ARTPSBossPlayerController : public APlayerController
{
    GENERATED_BODY()
};

UCLASS()
class RTPS_API ARTPSBossGameState : public AGameStateBase
{
    GENERATED_BODY()
public:
    UPROPERTY(BlueprintReadOnly, Category="Encounter")
    bool bEncounterReady = false;

    UPROPERTY(BlueprintReadOnly, Category="Encounter")
    TObjectPtr<ARTPSAshKnight> AshKnight;
};

UCLASS()
class RTPS_API ARTPSBossGameMode : public AGameModeBase
{
    GENERATED_BODY()
public:
    ARTPSBossGameMode();
    virtual AActor* ChoosePlayerStart_Implementation(AController* Player) override;
    virtual void BeginPlay() override;

private:
    void PrepareEncounter();
    FTimerHandle PrepareTimer;
    double PrepareDeadline = 0;
};
