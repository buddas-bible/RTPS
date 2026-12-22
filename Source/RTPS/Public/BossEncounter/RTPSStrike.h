#pragma once

#include "CoreMinimal.h"
#include "RTPSStrike.generated.h"

UENUM(BlueprintType)
enum class ERTPSStrike : uint8
{
    Light, ReturnCut, Finisher, Heavy, Charged, Spin, Cleave, Smash,
    Shoulder, Thrust, KnightSpin, LeapSlam, FlameCleave, FlameSmash, DragRush
};

UENUM(BlueprintType)
enum class ERTPSDefense : uint8
{
    None, Hit, Dodge, PerfectDodge, Guard, GuardBreak, Parry
};

struct FRTPSStrikeSpec
{
    float Open, Close;
    float Damage, Poise, Cost;
    float PressureRadius;
    bool bSlam;
    bool bParryable;
};

namespace RTPSStrike
{
    constexpr float ChargeTime = .70f;
    constexpr float GuardCost = 10.f;
    constexpr float ParryWindow = .16f;
    constexpr float PerfectWindow = .14f;
    constexpr float CounterWindow = 1.45f;
    constexpr float BreakDuration = 1.1f;

    inline FRTPSStrikeSpec Get(ERTPSStrike Kind)
    {
        using E = ERTPSStrike;
        switch (Kind)
        {
        case E::Light:     return {.25f,.55f, 34,25,15,  94,false,true};
        case E::ReturnCut: return {.25f,.55f, 32,28,15, 100,false,true};
        case E::Finisher:  return {.32f,.66f, 46,50,15, 128,false,true};
        case E::Heavy:     return {.40f,.80f, 47,55,24, 152,true, true};
        case E::Charged:   return {.40f,.80f, 68,95,36, 212,true, false};
        case E::Spin:      return {.30f,1.0f, 39,35,30, 125,false,true};
        case E::Cleave:    return {.55f,.95f, 40,45,15, 154,false,true};
        case E::Smash:     return {.55f,.95f, 40,60,15, 215,true, false};
        case E::Shoulder:  return {0,.26f, 17,45,10, 100,false,true};
        case E::Thrust:    return {0,.48f, 33,40,15, 125,false,true};
        case E::KnightSpin:return {.30f,1.0f, 34,45,20, 165,false,true};
        case E::LeapSlam:  return {.55f,.95f, 48,75,20, 245,true, false};
        case E::FlameCleave:return {.55f,.95f, 47,50,15, 185,false,true};
        case E::FlameSmash:return {.55f,.95f, 49,70,15, 245,true, false};
        case E::DragRush:  return {0,.78f, 43,55,20, 195,false,false};
        default: checkNoEntry(); return {};
        }
    }

    inline bool Flame(ERTPSStrike Type)
    {
        return Type==ERTPSStrike::FlameCleave || Type==ERTPSStrike::FlameSmash || Type==ERTPSStrike::DragRush;
    }

    inline bool CanChain(ERTPSStrike Current, float Time)
    {
        return (Current == ERTPSStrike::Light || Current == ERTPSStrike::ReturnCut)
            && Time >= .24f && Time <= .68f;
    }

    inline bool CanCancel(ERTPSStrike Current, float Time)
    {
        return Time >= Get(Current).Close;
    }

    inline ERTPSDefense Defend(bool bImmune, bool bRolling, float RollAge, bool bGuard,
        float FacingDot, float GuardAge, bool bParryable, float Stamina)
    {
        using D = ERTPSDefense;
        if (bImmune)
            return bRolling && RollAge >= 0 && RollAge <= PerfectWindow ? D::PerfectDodge : D::Dodge;
        if (!bGuard || FacingDot < .5f) return D::Hit;
        if (bParryable && GuardAge >= 0 && GuardAge <= ParryWindow) return D::Parry;
        return Stamina <= GuardCost ? D::GuardBreak : D::Guard;
    }
}
