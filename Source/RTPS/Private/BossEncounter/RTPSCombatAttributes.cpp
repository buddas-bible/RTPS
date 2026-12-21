#include "BossEncounter/RTPSCombatAttributes.h"

void URTPSCombatAttributes::Clamp(const FGameplayAttribute& Attribute, float& Value) const
{
    if (Attribute == GetHealthAttribute()) Value = FMath::Clamp(Value, 0.f, GetMaxHealth());
    else if (Attribute == GetManaAttribute()) Value = FMath::Clamp(Value, 0.f, GetMaxMana());
    else if (Attribute == GetStaminaAttribute()) Value = FMath::Clamp(Value, 0.f, GetMaxStamina());
    else if (Attribute == GetPoiseAttribute()) Value = FMath::Clamp(Value, 0.f, GetMaxPoise());
    else if (Attribute == GetMaxHealthAttribute() || Attribute == GetMaxManaAttribute() ||
             Attribute == GetMaxStaminaAttribute() || Attribute == GetMaxPoiseAttribute())
        Value = FMath::Max(1.f, Value);
}

void URTPSCombatAttributes::PreAttributeChange(const FGameplayAttribute& Attribute, float& Value)
{
    Super::PreAttributeChange(Attribute, Value);
    Clamp(Attribute, Value);
}

void URTPSCombatAttributes::PreAttributeBaseChange(const FGameplayAttribute& Attribute, float& Value) const
{
    Super::PreAttributeBaseChange(Attribute, Value);
    Clamp(Attribute, Value);
}

void URTPSCombatAttributes::PostAttributeChange(const FGameplayAttribute& Attribute, float Old, float Value)
{
    Super::PostAttributeChange(Attribute, Old, Value);
    if (Attribute == GetMaxHealthAttribute() && GetHealth() > Value) SetHealth(Value);
    if (Attribute == GetMaxManaAttribute() && GetMana() > Value) SetMana(Value);
    if (Attribute == GetMaxStaminaAttribute() && GetStamina() > Value) SetStamina(Value);
    if (Attribute == GetMaxPoiseAttribute() && GetPoise() > Value) SetPoise(Value);
}
