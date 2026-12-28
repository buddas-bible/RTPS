#pragma once

#include "CoreMinimal.h"
#include "Blueprint/UserWidget.h"
#include "BossEncounter/RTPSHUDLayout.h"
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
    void Loadout(bool bEquipped, int32 Count);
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
    void PhaseChanged(int32 Phase);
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
    UPROPERTY() TObjectPtr<UCanvasPanel> Variant;
    UPROPERTY() TObjectPtr<UTextBlock> AlternateText;
    UPROPERTY() TArray<TObjectPtr<class UImage>> Segments;
    UPROPERTY() TArray<TObjectPtr<UTextBlock>> Badges;
    FVector2D HomeAnchor = FVector2D::ZeroVector;
    FVector2D HomeOffset = FVector2D::ZeroVector;
    FVector2D Size = FVector2D::ZeroVector;
    FBox2D Bounds = FBox2D(ForceInit);
    int32 OriginalChildren = 0;
    int32 LastForm = INDEX_NONE;
};

UCLASS(Blueprintable)
class RTPS_API URTPSBossHUDRoot : public UUserWidget
{
    GENERATED_BODY()
public:
    void Bind(URTPSBossHUDModel* Source);
    bool BeginLayoutEdit();
    void EndLayoutEdit(bool bApply);
    bool IsEditingLayout() const { return bEditing; }
    bool IsClickMode() const { return bClickMode; }
    void SetClickMode(bool bEnabled);
    bool Hotkey(FMeadowKey Key);
    EMeadowReject ActivateSlot(int32 Index);
    void UpdateLayout();
#if UE_BUILD_DEVELOPMENT
    mutable FGuid PaintedAttempt;
    mutable bool bPaintedEnding=false;
#endif
    virtual FReply NativeOnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& Event) override;
    virtual FReply NativeOnMouseButtonUp(const FGeometry& Geo, const FPointerEvent& Event) override;
    virtual FReply NativeOnMouseMove(const FGeometry& Geo, const FPointerEvent& Event) override;
    virtual FReply NativeOnMouseWheel(const FGeometry& Geo, const FPointerEvent& Event) override;
    virtual FReply NativeOnKeyDown(const FGeometry& Geo, const FKeyEvent& Event) override;
    virtual int32 NativePaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Cull,
        FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const override;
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
    friend struct FRTPSVisualProbe;
    friend struct FRTPSLayoutProbe;
    friend struct FMeadowDemoRun;
    int32 PaintDemoTitle(const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const;
    friend struct FRTPSHotbarProbe;
    friend struct FRTPSInventoryProbe;
    void ToggleBag();
    FBox2D BagBox(int32 Index) const;
    void BagClick(FVector2D Point);
    int32 PaintBag(const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const;
    bool bBagOpen=false;
    int32 BagSlot=0, BagAmount=1, MergeFrom=INDEX_NONE;
    FString BagNotice;
    friend class ARTPSBossPlayerController;
    int32 SlotAt(FVector2D Point) const;
    FBox2D SlotBox(int32 Index) const;
    FBox2D ToolBox(int32 Tool) const;
    bool BarDown(FVector2D Point, bool bRight);
    void BarDrop(FVector2D Point);
    bool BarKey(FMeadowKey Key);
    void ClearBarEdit();
    int32 PaintBars(const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const;
    bool bClickMode = false;
    int32 Binding = INDEX_NONE;
    int32 Exchange = INDEX_NONE;
    int32 DragSlot = INDEX_NONE;
    EMeadowAction DragAction = EMeadowAction::Empty;
    FVector2D DragPoint = FVector2D::ZeroVector;
    FString BarHint;
    double MessageUntil = 0;
    int32 LastSlot = INDEX_NONE;
    void BuildLayout();
    void BuildVariants();
    void UpdateVariant(FName Id, FRTPSHUDPart& Part, const FRTPSHUDReading& Row);
    void UpdatePanel(FName Id);
    void ProjectPart(FName Id, FVector2D Point, UWidget& Widget);
    void Command(EMeadowCommand Action);
    void Controls();
    void PointerDown(FVector2D Point);
    void PointerMove(FVector2D Point);
    void PointerUp();
    void MoveSelected(FVector2D Center, bool bAlign);
    FMeadowProfile Applied, Draft;
    FMeadowProfile& Profile() { return bEditing ? Draft : Applied; }
    bool bEditing = false;
    bool bDragging = false;
    bool bSnap = true;
    bool bBottom = false;
    bool bSaveFailed = false;
    bool bRecovered = false;
    bool bCombat = false;
    FName Selected = TEXT("HeroHP");
    TArray<FName> Order;
    TArray<FMeadowControl> Buttons;
    FVector2D DragOffset = FVector2D::ZeroVector;
    FVector2D Guides = FVector2D(-1,-1);
    FVector2D View = FVector2D::ZeroVector;
    FBox2D Safe = FBox2D(ForceInit);
    float UIScale = 1.f;
    void Refresh(FName Id);
    UPROPERTY(Transient) TObjectPtr<URTPSBossHUDModel> Model;
    UPROPERTY(Transient) TMap<FName, FRTPSHUDPart> Parts;
    UPROPERTY(Transient) TArray<TObjectPtr<UTextBlock>> Numbers;
    TMap<FName, FRTPSHUDReading> Displayed;
};
