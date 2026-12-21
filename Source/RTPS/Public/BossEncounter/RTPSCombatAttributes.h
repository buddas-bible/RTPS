#pragma once

#include "CoreMinimal.h"
#include "AbilitySystemComponent.h"
#include "AttributeSet.h"
#include "RTPSCombatAttributes.generated.h"

UCLASS()
class RTPS_API URTPSCombatAttributes : public UAttributeSet
{
    GENERATED_BODY()
public:
    UPROPERTY(BlueprintReadOnly, Category="Combat")
    FGameplayAttributeData Health = FGameplayAttributeData(100.f);
    ATTRIBUTE_ACCESSORS_BASIC(URTPSCombatAttributes, Health)

    UPROPERTY(BlueprintReadOnly, Category="Combat")
    FGameplayAttributeData MaxHealth = FGameplayAttributeData(100.f);
    ATTRIBUTE_ACCESSORS_BASIC(URTPSCombatAttributes, MaxHealth)

    UPROPERTY(BlueprintReadOnly, Category="Combat")
    FGameplayAttributeData Mana = FGameplayAttributeData(100.f);
    ATTRIBUTE_ACCESSORS_BASIC(URTPSCombatAttributes, Mana)

    UPROPERTY(BlueprintReadOnly, Category="Combat")
    FGameplayAttributeData MaxMana = FGameplayAttributeData(100.f);
    ATTRIBUTE_ACCESSORS_BASIC(URTPSCombatAttributes, MaxMana)

    UPROPERTY(BlueprintReadOnly, Category="Combat")
    FGameplayAttributeData Stamina = FGameplayAttributeData(100.f);
    ATTRIBUTE_ACCESSORS_BASIC(URTPSCombatAttributes, Stamina)

    UPROPERTY(BlueprintReadOnly, Category="Combat")
    FGameplayAttributeData MaxStamina = FGameplayAttributeData(100.f);
    ATTRIBUTE_ACCESSORS_BASIC(URTPSCombatAttributes, MaxStamina)

    UPROPERTY(BlueprintReadOnly, Category="Combat")
    FGameplayAttributeData Poise = FGameplayAttributeData(100.f);
    ATTRIBUTE_ACCESSORS_BASIC(URTPSCombatAttributes, Poise)

    UPROPERTY(BlueprintReadOnly, Category="Combat")
    FGameplayAttributeData MaxPoise = FGameplayAttributeData(100.f);
    ATTRIBUTE_ACCESSORS_BASIC(URTPSCombatAttributes, MaxPoise)

    UPROPERTY(BlueprintReadOnly, Category="Combat")
    FGameplayAttributeData AttackBonus = FGameplayAttributeData(0.f);
    ATTRIBUTE_ACCESSORS_BASIC(URTPSCombatAttributes, AttackBonus)

    UPROPERTY(BlueprintReadOnly, Category="Combat")
    FGameplayAttributeData DefenseBonus = FGameplayAttributeData(0.f);
    ATTRIBUTE_ACCESSORS_BASIC(URTPSCombatAttributes, DefenseBonus)

    virtual void PreAttributeChange(const FGameplayAttribute& Attribute, float& Value) override;
    virtual void PreAttributeBaseChange(const FGameplayAttribute& Attribute, float& Value) const override;
    virtual void PostAttributeChange(const FGameplayAttribute& Attribute, float Old, float Value) override;

private:
    void Clamp(const FGameplayAttribute& Attribute, float& Value) const;
};
