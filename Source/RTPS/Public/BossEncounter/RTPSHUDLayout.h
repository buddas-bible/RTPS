#pragma once

#include "CoreMinimal.h"
#include "BossEncounter/RTPSHotbar.h"

enum class EMeadowDisplay : uint8 { Always, Combat, Hidden };

struct FMeadowPlacement
{
    // An anchor on the safe area and an offset measured as a fraction of it.
    FVector2D Anchor = FVector2D::ZeroVector;
    FVector2D Offset = FVector2D::ZeroVector;
    bool bMoved = false;
    float Scale = 1;
    float Opacity = 1;
    int32 Form = 0;
    EMeadowDisplay Display = EMeadowDisplay::Always;

    bool AllowsDisplay(bool bInCombat) const
    {
        return Display == EMeadowDisplay::Always || (Display == EMeadowDisplay::Combat && bInCombat);
    }
};

struct FMeadowProfile
{
    TMap<FName, FMeadowPlacement> Presets[2];
    int32 Active = 0;
    FMeadowHotbar Hotbar;
    FMeadowPlacement& At(FName Id) { return Presets[Active].FindOrAdd(Id); }
    static int32 Forms(FName Id);
    static FString Path();
    bool Load();
    bool Save() const;
};

enum class EMeadowCommand : uint8
{
    Preset1, Preset2, Previous, Next, Smaller, Larger, Dim, Bright, Form,
    Display, Snap, Reset, ResetAll, Apply, Cancel, Dock
};

struct FMeadowControl
{
    EMeadowCommand Action;
    FBox2D Bounds;
    FString Label;
    bool bHighlight;
};
