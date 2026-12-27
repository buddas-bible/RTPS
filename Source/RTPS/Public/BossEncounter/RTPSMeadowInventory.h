#pragma once

#include "CoreMinimal.h"
#include "GameFramework/Actor.h"
#include "GameFramework/SaveGame.h"
#include "Subsystems/GameInstanceSubsystem.h"
#include "RTPSMeadowInventory.generated.h"

class ARTPSBossPlayerController;

enum class EMeadowGearSlot : uint8 { None, MainHand };
enum class EMeadowItemIcon : uint8 { Flask, Blade };
struct FMeadowItem
{
    FName Id;
    const TCHAR* Title;
    int32 Limit;
    EMeadowGearSlot Slot;
    float Heal;
    EMeadowItemIcon Icon;
    static const FMeadowItem Potion;
    static const FMeadowItem Sword;
    static const FMeadowItem* Find(FName Id);
};

USTRUCT()
struct FMeadowStack
{
    GENERATED_BODY()
    UPROPERTY() FName Id;
    UPROPERTY() int32 Quantity = 0;
    bool Empty() const { return Quantity==0; }
    bool Valid() const;
};

USTRUCT()
struct FMeadowBag
{
    GENERATED_BODY()
    static constexpr int32 Capacity = 12;
    FMeadowBag() { Slots.SetNum(Capacity); }
    UPROPERTY() TArray<FMeadowStack> Slots;
    UPROPERTY() FName MainHand;
    int32 Count(FName Id) const;
    bool Add(FName Id, int32 Amount);
    bool Remove(int32 Slot, int32 Amount);
    bool Split(int32 Slot, int32 Amount);
    bool Merge(int32 From, int32 Into);
    bool ToggleSword();
};

USTRUCT()
struct FMeadowDrop
{
    GENERATED_BODY()
    UPROPERTY() FGuid Key;
    UPROPERTY() FMeadowStack Stack;
    UPROPERTY() FVector Location = FVector::ZeroVector;
};

UCLASS()
class URTPSMeadowSave : public USaveGame
{
    GENERATED_BODY()
public:
    UPROPERTY() int32 Version = 1;
    UPROPERTY() FMeadowBag Bag;
    UPROPERTY() TArray<FMeadowDrop> Field;
    bool Valid() const;
};

UCLASS()
class ARTPSMeadowPickup : public AActor
{
    GENERATED_BODY()
public:
    ARTPSMeadowPickup();
    FGuid Key;
    FMeadowStack Stack;
    void Initialize(const FMeadowDrop& Drop);
};

// Only value data survives travel. All pickup actors belong to the current world.
UCLASS()
class URTPSMeadowInventory : public UGameInstanceSubsystem
{
    GENERATED_BODY()
public:
    void Enter(ARTPSBossPlayerController& PC);
    const FMeadowBag& Bag() const { return Save->Bag; }
    int32 Potions() const { return Bag().Count(FMeadowItem::Potion.Id); }
    ARTPSMeadowPickup* Nearest(const ARTPSBossPlayerController& PC) const;
    bool Pickup(ARTPSBossPlayerController& PC, ARTPSMeadowPickup* Drop);
    bool Drop(ARTPSBossPlayerController& PC, int32 Slot, int32 Amount);
    bool Split(ARTPSBossPlayerController& PC, int32 Slot, int32 Amount);
    bool Merge(ARTPSBossPlayerController& PC, int32 From, int32 Into);
    bool CanEdit(const ARTPSBossPlayerController& PC) const;
    bool IsWritable() const { return bWritable; }
private:
    friend struct FMeadowActions;
    bool ToggleSword(ARTPSBossPlayerController& PC);
    bool Drink(ARTPSBossPlayerController& PC, int32 Slot);
    bool Commit(ARTPSBossPlayerController& PC, FMeadowBag Next, TArray<FMeadowDrop> Field);
    UPROPERTY() TObjectPtr<URTPSMeadowSave> Save;
    bool bWritable = true;
    bool bUpdating = false;
};
