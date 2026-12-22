#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "RTPSBossHUD.generated.h"

class ARTPSHero;
class ARTPSAshKnight;
class ARTPSBossPlayerController;
class UCanvasPanel;
class UProgressBar;
class UTextBlock;
struct FOnAttributeChangeData;
struct FGameplayTag;

USTRUCT(BlueprintType)
struct FRTPSHUDReading
{
    GENERATED_BODY()

    UPROPERTY(BlueprintReadOnly) float Value = 0;
    UPROPERTY(BlueprintReadOnly) float Maximum = 0;
    UPROPERTY(BlueprintReadOnly) FString Text;
    UPROPERTY(BlueprintReadOnly) bool bShown = false;
    UPROPERTY(BlueprintReadOnly) float Fraction = 0;
};

struct FRTPSHitNumber
{
    FVector Location;
    float Damage;
    double Time;
    bool bPlayer;
};

// Lives for one attempt, independently of any UMG rebuild.
UCLASS()
class RTPS_API URTPSBossHUDModel : public UObject
{
    GENERATED_BODY()
public:
    void Start(ARTPSBossPlayerController& PC, ARTPSHero& Player, ARTPSAshKnight& Boss);
    void Stop();
    DECLARE_MULTICAST_DELEGATE_OneParam(FChanged, FName);
    FChanged Changed;
    TMap<FName, FRTPSHUDReading> Values;
    TArray<FRTPSHitNumber> Hits;
    int32 LogCount = 0;
    static constexpr int32 NumberLimit = 8;
    static constexpr float NumberLife = .9f;
private:
    TWeakObjectPtr<ARTPSHero> Hero;
    TWeakObjectPtr<ARTPSAshKnight> Knight;
    TArray<FString> History;
    FTimerHandle Clock;
    double NoticeUntil = 0;
    bool bEnded = false;
    void Publish(FName Id, bool bShow, FString Text = {}, float Value = 0, float Maximum = 0);
    void Resources();
    void StatChanged(const FOnAttributeChangeData& Change);
    void TagChanged(FGameplayTag Tag, int32 Count);
    void Status();
    void Lock(bool bActive);
    void Outcome(bool bWon);
    void Damage(float Amount, bool bPlayer);
    void Advance();
    void UpdateNumbers();
};

USTRUCT()
struct FRTPSHUDPart
{
    GENERATED_BODY()
    UPROPERTY() TObjectPtr<UCanvasPanel> Panel;
    UPROPERTY() TObjectPtr<UTextBlock> Label;
    UPROPERTY() TObjectPtr<UProgressBar> Bar;
    UPROPERTY() TObjectPtr<UCanvasPanel> Pointer;
};

UCLASS(Blueprintable)
class RTPS_API URTPSBossHUDRoot : public UUserWidget
{
    GENERATED_BODY()
public:
    void Bind(URTPSBossHUDModel* Source);
    UFUNCTION(BlueprintPure, Category="MeadowHUD")
    FRTPSHUDReading ReadElement(FName ElementId) const;
    UFUNCTION(BlueprintPure, Category="MeadowHUD")
    UWidget* GetElementPanel(FName ElementId) const;
    UPROPERTY(BlueprintReadOnly, Category="MeadowHUD")
    int32 DamageUpdates = 0;

protected:
    virtual TSharedRef<SWidget> RebuildWidget() override;
    virtual void NativeDestruct() override;
    virtual void NativeTick(const FGeometry& Geometry, float Delta) override;
private:
    void BuildLayout();
    void Refresh(FName Id);
    UPROPERTY(Transient) TObjectPtr<URTPSBossHUDModel> Model;
    UPROPERTY(Transient) TMap<FName, FRTPSHUDPart> Parts;
    UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> Numbers;
    TMap<FName, FRTPSHUDReading> Displayed;
};
