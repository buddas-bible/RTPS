#pragma once

#include "CoreMinimal.h"
#include "Components/ActorComponent.h"
#include "RTPSMeadowBendComponent.generated.h"

/** Short-lived world-space pressure, independent of cut, moisture and burn state. */
UCLASS()
class RTPS_API URTPSMeadowBendComponent : public UActorComponent
{
    GENERATED_BODY()
public:
    URTPSMeadowBendComponent();
    virtual void BeginPlay() override;
    virtual void EndPlay(const EEndPlayReason::Type Reason) override;
    virtual void TickComponent(float DeltaTime, ELevelTick TickType, FActorComponentTickFunction* Tick) override;
    void Land(const FVector& Point);
    void PushGrass(const FVector& Point, const FVector& Direction, float Radius, float Strength);

    UPROPERTY(Transient, BlueprintReadOnly, Category="Grass")
    TObjectPtr<class UTextureRenderTarget2D> Field;

    UPROPERTY(EditAnywhere, BlueprintReadWrite, Category="Grass", meta=(ClampMin="0.05", ClampMax="5"))
    float RecoverySeconds = 1.15f;
    UPROPERTY(EditAnywhere, Category="Grass", meta=(ClampMin="0", ClampMax="1"))
    float WalkForce = 0.36f;
    UPROPERTY(EditAnywhere, Category="Grass", meta=(ClampMin="0", ClampMax="1"))
    float SprintForce = 0.68f;
    UPROPERTY(EditAnywhere, Category="Grass", meta=(ClampMin="0", ClampMax="1"))
    float RollForce = 1.f;
    UPROPERTY(EditAnywhere, Category="Grass", meta=(ClampMin="0", ClampMax="1"))
    float LandingForce = 0.9f;

private:
    struct FContact
    {
        FVector2D Point, Direction;
        double Time;
        float Radius, Force;
    };

    FVector2D Previous;
    TArray<FContact> Trail;
    void Draw(double Now);
};
