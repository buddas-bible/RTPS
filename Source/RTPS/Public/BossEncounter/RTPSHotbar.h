#pragma once

#include "CoreMinimal.h"
#include "InputCoreTypes.h"

class FJsonObject;
class ARTPSBossPlayerController;

enum class EMeadowAction : uint8 { Empty, Light, Heavy, Spin, Potion, Sword, Lock, FocusSpin, Count };
enum class EMeadowReject : uint8 { None, Empty, Focus, Busy, Weapon, Stamina, Cooldown, Depleted, Full, Target };

struct FMeadowKey
{
    FKey Key;
    uint8 Mods = 0; // Ctrl, Shift, Alt
    bool operator==(const FMeadowKey& Other) const { return Key == Other.Key && Mods == Other.Mods; }
    FString Caption() const;
    static bool Allowed(FKey Key);
};

struct FMeadowHotbar
{
    static constexpr int32 Width = 12;
    static constexpr int32 Count = Width*2;
    FMeadowHotbar();
    FMeadowKey Keys[Count];
    EMeadowAction Actions[Count] = {};
    bool bLocked = false;
    int32 Find(FMeadowKey Key) const;
    bool Bind(int32 Slot, FMeadowKey Key, bool bExchange);
    void Save(FJsonObject& Root) const;
    bool Load(const FJsonObject& Root);
    static int32 Bar(FName Id);
    static FVector2D Size(int32 Form);
    static const TCHAR* Caption(EMeadowAction Action);
    static const TCHAR* Reason(EMeadowReject Result);
};

// Owned by the controller, independent of layout changes and widget reconstruction.
struct FMeadowActions
{
    int32 Potions = 3;
    double SpinReady = 0;
    double PotionReady = 0;
    EMeadowReject Last = EMeadowReject::None;
    int32 Requests = 0;
    double Remaining(EMeadowAction Action, double Now) const;
    EMeadowReject Check(const ARTPSBossPlayerController& PC, EMeadowAction Action) const;
    EMeadowReject Run(ARTPSBossPlayerController& PC, EMeadowAction Action);
};
