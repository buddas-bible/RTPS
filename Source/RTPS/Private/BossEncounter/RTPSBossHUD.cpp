#include "BossEncounter/RTPSBossHUD.h"

#include "BossEncounter/RTPSBossEncounter.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Blueprint/WidgetTree.h"
#include "Brushes/SlateColorBrush.h"
#include "Camera/PlayerCameraManager.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "Engine/World.h"
#include "Styling/CoreStyle.h"

namespace
{
    const FLinearColor Ivory(.99f,.93f,.77f);
    const FLinearColor Gold(.96f,.67f,.27f);
    const FLinearColor Jade(.32f,.91f,.55f);
    const FLinearColor Ink(.009f,.017f,.023f,.78f);
    const FLinearColor Coral(.94f,.25f,.16f);
    const FLinearColor Azure(.27f,.67f,.99f);
    const auto Passive = ESlateVisibility::HitTestInvisible;

    UCanvasPanelSlot* Place(UCanvasPanel* Parent, UWidget* Widget, double X, double Y, double W, double H)
    {
        auto* Slot = Parent->AddChildToCanvas(Widget);
        Slot->SetPosition({X,Y});
        Slot->SetSize({W,H});
        return Slot;
    }
}

TSharedRef<SWidget> URTPSBossHUDRoot::RebuildWidget()
{
    if (WidgetTree && Parts.IsEmpty()) BuildLayout();
    return Super::RebuildWidget();
}

void URTPSBossHUDRoot::BuildLayout()
{
    auto* Canvas = WidgetTree->ConstructWidget<UCanvasPanel>();
    WidgetTree->RootWidget = Canvas;
    auto Element = [&](FName Id, double Ax, double Ay, int X, int Y, int W, int H) -> FRTPSHUDPart&
    {
        auto& Part = Parts.Add(Id);
        Order.Add(Id);
        Part.HomeAnchor = {Ax,Ay};
        Part.HomeOffset = {double(X),double(Y)};
        Part.Size = {double(W),double(H)};
        Part.Panel = WidgetTree->ConstructWidget<UCanvasPanel>(UCanvasPanel::StaticClass(), Id);
        auto* PanelSlot = Place(Canvas, Part.Panel, X,Y,W,H);
        PanelSlot->SetAnchors(FAnchors(Ax,Ay));
        PanelSlot->SetAlignment({Ax,Ay});
        Part.Panel->SetRenderTransformPivot({Ax,Ay});
        Part.Panel->SetVisibility(ESlateVisibility::Collapsed);
        return Part;
    };
    auto Rect = [&](UCanvasPanel* Panel, double X, double Y, double W, double H, FLinearColor Color)
    {
        auto* Image = WidgetTree->ConstructWidget<UImage>();
        Image->SetBrush(FSlateColorBrush(Color));
        Place(Panel, Image, X,Y,W,H);
        return Image;
    };
    auto Text = [&](UCanvasPanel* Panel, int X, int Y, int W, int H, const TCHAR* Caption, int Size,
                    FLinearColor Tint, ETextJustify::Type Align = ETextJustify::Left)
    {
        auto* Label = WidgetTree->ConstructWidget<UTextBlock>();
        Label->SetFont(FCoreStyle::GetDefaultFontStyle("Bold", Size));
        Label->SetColorAndOpacity(FSlateColor(Tint));
        Label->SetShadowOffset({1,1});
        Label->SetShadowColorAndOpacity(FLinearColor(0,0,0,.88f));
        Label->SetJustification(Align);
        Label->SetText(FText::FromString(Caption));
        Place(Panel, Label, X,Y,W,H);
        return Label;
    };
    auto Meter = [&](FName Id, const TCHAR* Name, int Y, int Width, FLinearColor Accent, bool bBoss)
    {
        const bool Major = Id == TEXT("HeroHP") || Id == TEXT("BossHP");
        const int Height = Major ? 46 : 35;
        auto& P = Element(Id, bBoss ? .5 : 0, bBoss ? 1 : 0, bBoss ? 0 : 42, Y, Width, Height);
        Rect(P.Panel, 0,0,Width,Height, Ink);
        Rect(P.Panel, 0,0,3,Height, Accent);
        Rect(P.Panel, 14,11,7,7, Accent)->SetRenderTransformAngle(45);
        Text(P.Panel, 30,3,Width-146,28,Name, Major ? 14 : 11, Ivory);
        P.Label = Text(P.Panel, Width-132,4,120,26,TEXT(""), Major ? 13 : 11, Accent, ETextJustify::Right);
        P.Bar = WidgetTree->ConstructWidget<UProgressBar>();
        FProgressBarStyle Style;
        Style.SetBackgroundImage(FSlateColorBrush(FLinearColor(.09f,.09f,.09f)));
        Style.SetFillImage(FSlateColorBrush(FLinearColor::White));
        P.Bar->SetWidgetStyle(Style);
        P.Bar->SetFillColorAndOpacity(Accent);
        P.Bar->SetBorderPadding(FVector2D::ZeroVector);
        Place(P.Panel, P.Bar, 12, Major ? 30 : 24, Width-24, Major ? 9 : 5);
        if (Major)
        {
            for (int I = 1; I < 4; ++I)
                Rect(P.Panel, 12+(Width-24)*I/4,30,2,9, Ink);
        }
    };
    Meter(TEXT("HeroHP"), TEXT("HP"), 40, 315, Coral, false);
    Meter(TEXT("HeroMP"), TEXT("MP"), 89, 276, Azure, false);
    Meter(TEXT("Stamina"), TEXT("스태미나"), 127, 276, Jade, false);
    Meter(TEXT("BossHP"), TEXT("잿빛 기사"), -78, 568, Coral, true);
    Meter(TEXT("BossPoise"), TEXT("강인도"), -40, 456, Gold, true);

    auto Banner = [&](FName Id, double Ax, double Ay, int X, int Y, int W, int H, int Size,
                      FLinearColor Accent, ETextJustify::Type Align = ETextJustify::Left)
    {
        auto& P = Element(Id,Ax,Ay,X,Y,W,H);
        Rect(P.Panel, 0,0,W,H, Ink);
        Rect(P.Panel, 0,0,3,H, Accent);
        P.Label = Text(P.Panel, 14,7,W-28,H-7,TEXT(""),Size,Accent,Align);
    };
    Banner(TEXT("Effects"), 0,0,42,169,315,36,12,Gold);
    Banner(TEXT("Objective"), 1,0,-42,40,274,40,14,Ivory,ETextJustify::Center);
    Banner(TEXT("CombatLog"), 1,1,-42,-40,244,85,13,Ivory);
    Banner(TEXT("Notification"), .5,0,0,106,244,46,17,Gold,ETextJustify::Center);
    auto Gear = [&](FName Id, const TCHAR* Name, int X, FLinearColor Color)
    {
        auto& P = Element(Id,0,1,X,-40,126,66);
        Rect(P.Panel, 0,0,126,66, Ink);
        Rect(P.Panel, 0,0,126,2, Color);
        Text(P.Panel, 11,7,104,22,Name,10,Color);
        P.Label = Text(P.Panel, 11,29,108,30,TEXT(""),14,Ivory);
    };
    Gear(TEXT("Equipment"), TEXT("주 무기"), 42, Gold);
    Gear(TEXT("Item"), TEXT("소지품"), 173, Jade);

    auto& Wind = Element(TEXT("Wind"),1,0,-42,85,186,50);
    Rect(Wind.Panel, 0,0,186,50, Ink);
    Text(Wind.Panel, 57,4,125,18,TEXT("풍향"),10,Jade);
    Wind.Label = Text(Wind.Panel, 57,21,125,28,TEXT(""),13,Ivory);
    Wind.Pointer = WidgetTree->ConstructWidget<UCanvasPanel>();
    Place(Wind.Panel, Wind.Pointer, 4,3,44,44);
    Rect(Wind.Pointer, 20,7,4,30, Jade);
    Rect(Wind.Pointer, 16,5,3,15, Jade)->SetRenderTransformAngle(38);
    Rect(Wind.Pointer, 25,5,3,15, Jade)->SetRenderTransformAngle(-38);

    auto& Marker = Element(TEXT("LockOn"),0,0,0,0,36,36);
    auto* Anchor = CastChecked<UCanvasPanelSlot>(Marker.Panel->Slot);
    Anchor->SetAlignment({.5,.5});
    Marker.Panel->SetRenderTransformPivot({.5,.5});
    Marker.Panel->SetRenderTransformAngle(45);
    for (int Offset : {0,33})
    {
        Rect(Marker.Panel, -1,Offset-1,38,5, Ink);
        Rect(Marker.Panel, Offset-1,-1,5,38, Ink);
        Rect(Marker.Panel, 0,Offset,36,3, Ivory);
        Rect(Marker.Panel, Offset,0,3,36, Ivory);
    }
    Rect(Marker.Panel, 15,15,6,6, Gold);
    auto& Damage = Element(TEXT("DamageNumbers"),0,0,0,0,0,0);
    auto* Full = CastChecked<UCanvasPanelSlot>(Damage.Panel->Slot);
    Full->SetAnchors(FAnchors(0,0,1,1));
    Full->SetOffsets(FMargin(0));
    for (int I=0; I<URTPSBossHUDModel::NumberLimit; ++I)
    {
        auto* Number = Text(Damage.Panel, 0,0,124,48,TEXT(""),24,Gold,ETextJustify::Center);
        Number->SetVisibility(ESlateVisibility::Collapsed);
        CastChecked<UCanvasPanelSlot>(Number->Slot)->SetAlignment({.5,.5});
        Numbers.Add(Number);
    }
    Element(TEXT("Hotbar1"),.5,1,0,-136,744,76);
    Element(TEXT("Hotbar2"),.5,1,0,-216,744,76);
    BuildVariants();
}

void URTPSBossHUDRoot::Bind(URTPSBossHUDModel* Source)
{
    if (Model) Model->Changed.RemoveAll(this);
    Model = Source;
    if (!Model) return;
    bRecovered = !Applied.Load();
    if (const auto* PC = Cast<ARTPSBossPlayerController>(GetOwningPlayer()))
        for (auto& Key : Applied.Hotbar.Keys)
            if (Key.Key.IsValid() && PC->IsDirectKey(Key.Key)) { Key = {}; bRecovered = true; }
    Model->Changed.AddUObject(this, &ThisClass::Refresh);
    for (const auto& Entry : Model->Values) Refresh(Entry.Key);
    UpdateLayout();
    DamageUpdates = 0; // A snapshot is not a new hit.
}

void URTPSBossHUDRoot::NativeDestruct()
{
    Bind(nullptr);
    Super::NativeDestruct();
}

void URTPSBossHUDRoot::Refresh(FName Id)
{
    auto* Part = Parts.Find(Id);
    if (!Part || !Model) return;
    const auto& Row = Model->Values.FindChecked(Id);
    Displayed.Add(Id, Row);
    if (Id == TEXT("CombatLog")) ++DamageUpdates;
    if (Part->Label)
    {
        FString Value = Row.Text;
        if (bEditing && Value.IsEmpty())
        {
            if (Id == TEXT("CombatLog")) Value = TEXT("전투 로그");
            else if (Id == TEXT("Notification")) Value = TEXT("전투 알림");
            else if (Id == TEXT("Effects")) Value = TEXT("가드   ·   반격 가능");
        }
        Part->Label->SetText(FText::FromString(Value));
    }
    if (Part->Bar) Part->Bar->SetPercent(Row.Fraction);
    if (Part->Pointer) Part->Pointer->SetVisibility(Row.Maximum > .001f ? Passive : ESlateVisibility::Collapsed);
    if (View.X > 0) UpdatePanel(Id);
}

UWidget* URTPSBossHUDRoot::GetElementPanel(FName ElementId) const
{
    const auto* Part = Parts.Find(ElementId);
    return Part ? Part->Panel.Get() : nullptr;
}

FRTPSHUDReading URTPSBossHUDRoot::ReadElement(FName ElementId) const
{
    auto Row = Displayed.FindRef(ElementId);
    if (const auto* Part = Parts.Find(ElementId))
    {
        Row.bShown = IsVisible() && Part->Panel->IsVisible();
        if (Part->Bar) Row.Fraction = Part->Bar->GetPercent();
        if (Part->Label) Row.Text = Part->Label->GetText().ToString();
    }
    return Row;
}

void URTPSBossHUDRoot::NativeTick(const FGeometry& Geometry, float Delta)
{
    Super::NativeTick(Geometry, Delta);
    auto* PC = Cast<ARTPSBossPlayerController>(GetOwningPlayer());
    if (!PC || !Model) return;
    const auto* Encounter = PC->GetWorld()->GetGameState<ARTPSBossGameState>();
    if (bClickMode && (!Encounter || Encounter->Result != ERTPSDuelResult::Fighting)) SetClickMode(false);
    if (bEditing && (!Encounter || Encounter->bInCombat || Encounter->Result != ERTPSDuelResult::Fighting))
        EndLayoutEdit(false);
    const FVector2D Size = Geometry.GetLocalSize();
    if ((Size.X > 0 && !Size.Equals(View, .1)) || (Encounter && Encounter->bInCombat != bCombat))
        UpdateLayout();
    if (bEditing) return;
    auto& Wind = Parts.FindChecked(TEXT("Wind"));
    const float Yaw = PC->PlayerCameraManager ? PC->PlayerCameraManager->GetCameraRotation().Yaw : PC->GetControlRotation().Yaw;
    Wind.Pointer->SetRenderTransformAngle(Displayed.FindChecked(TEXT("Wind")).Value - Yaw);
    auto Project = [&](FName Id, UWidget* Panel, FVector Location, FVector2D Bias)
    {
        FVector2D Screen;
        const bool Seen = UWidgetLayoutLibrary::ProjectWorldLocationToWidgetPosition(PC, Location, Screen, true);
        Panel->SetVisibility(Seen ? Passive : ESlateVisibility::Collapsed);
        if (Seen) ProjectPart(Id, Screen + Bias, *Panel);
    };
    if (Applied.At(TEXT("Wind")).Form && Wind.Variant) Wind.Variant->SetRenderTransformAngle(-Yaw);
    // A target behind the camera is collapsed for that frame. Retry when it comes back into view.
    auto CanProject = [&](FName Id)
    {
        return Displayed.FindChecked(Id).bShown && Applied.At(Id).AllowsDisplay(bCombat);
    };
    if (Applied.At(TEXT("Stamina")).Form && CanProject(TEXT("Stamina")) && PC->GetPawn())
        Project(TEXT("Stamina"), GetElementPanel(TEXT("Stamina")), PC->GetPawn()->GetActorLocation(), {95,-30});
    if (PC->LockTarget.IsValid() && CanProject(TEXT("LockOn")))
        Project(TEXT("LockOn"), GetElementPanel(TEXT("LockOn")), PC->LockTarget->GetActorLocation()+FVector(0,0,44), FVector2D::ZeroVector);

    const double Now = PC->GetWorld()->GetTimeSeconds();
    for (int32 I = 0; I < Numbers.Num(); ++I)
    {
        auto* Label = Numbers[I].Get();
        if (!Model->Hits.IsValidIndex(I))
        {
            if (Label->IsVisible()) Label->SetVisibility(ESlateVisibility::Collapsed);
            continue;
        }
        const auto& Hit = Model->Hits[I];
        const float Age = (Now - Hit.Time) / URTPSBossHUDModel::NumberLife;
        Label->SetRenderOpacity(1.f - FMath::SmoothStep(.6f, 1.f, Age));
        Label->SetColorAndOpacity(FSlateColor(Hit.bPlayer ? Coral : Gold));
        Label->SetText(FText::AsNumber(FMath::CeilToInt(Hit.Damage)));
        Project(TEXT("DamageNumbers"), Label, Hit.Location, FVector2D((I%3-1)*30, -Age*72 - I*12));
    }
}
