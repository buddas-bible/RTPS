#pragma once
#include "CoreMinimal.h"
#include "ProceduralMeshComponent.h"
#include "RTPSBladeEmbers.generated.h"

// Cosmetic only. Trail segments are captured in world space during the weapon sweep.
UCLASS()
class URTPSBladeEmbers : public UProceduralMeshComponent
{
    GENERATED_BODY()
public:
    URTPSBladeEmbers(const FObjectInitializer& ObjectInitializer);
    void Ignite(UMaterialInterface* Material, float Guard, float Tip, float Width);
    void Trail(FVector A, FVector B, FVector Grip);
    void Spark(FVector Point, FVector Direction);
    virtual void TickComponent(float Delta, ELevelTick Type, FActorComponentTickFunction* Tick) override;
private:
    struct FStrip { FVector A, B, Grip; double Birth; };
    struct FFleck { FVector Origin, Velocity; double Birth; };
    TArray<FStrip> Strips;
    TArray<FFleck> Flecks;
    FRandomStream RNG{913};
};
