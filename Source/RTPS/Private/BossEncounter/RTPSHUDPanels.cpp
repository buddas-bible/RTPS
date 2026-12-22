#include "BossEncounter/RTPSBossHUD.h"

#include "BossEncounter/RTPSBossEncounter.h"
#include "Blueprint/WidgetTree.h"
#include "Blueprint/WidgetLayoutLibrary.h"
#include "Brushes/SlateColorBrush.h"
#include "Components/CanvasPanel.h"
#include "Components/CanvasPanelSlot.h"
#include "Components/Image.h"
#include "Components/ProgressBar.h"
#include "Components/TextBlock.h"
#include "Framework/Application/SlateApplication.h"
#include "Styling/CoreStyle.h"
#include "Engine/World.h"

namespace
{
    constexpr auto VisiblePart = ESlateVisibility::HitTestInvisible;
    constexpr auto Gone = ESlateVisibility::Collapsed;
    UCanvasPanelSlot* LayoutSlot(UWidget* W) { return CastChecked<UCanvasPanelSlot>(W->Slot); }
    FVector2D ConstrainCenter(const FBox2D& Area, FVector2D Center, FVector2D Half)
    {
        return FBox2D(Area.Min+Half,Area.Max-Half).GetClosestPointTo(Center);
    }
    bool FollowsActor(FName Id, int32 Form)
    {
        return Id == TEXT("LockOn") || Id == TEXT("DamageNumbers") || (Id == TEXT("Stamina") && Form == 1);
    }
}

void URTPSBossHUDRoot::BuildVariants()
{
    for (FName Id : Order)
    {
        if (FMeadowProfile::Forms(Id) < 2 || FMeadowHotbar::Bar(Id)>=0) continue;
        auto& Part = Parts.FindChecked(Id);
        Part.OriginalChildren = Part.Panel->GetChildrenCount();
        Part.Variant = WidgetTree->ConstructWidget<UCanvasPanel>();
        auto* Container = Part.Panel->AddChildToCanvas(Part.Variant);
        Container->SetAnchors(FAnchors(0,0,1,1));
        Container->SetOffsets(FMargin(0));
        auto Place = [&](UWidget* W, FVector2D Pos, FVector2D Dim)
        {
            auto* S = Part.Variant->AddChildToCanvas(W);
            S->SetPosition(Pos);
            S->SetSize(Dim);
        };
        auto Label = [&](FVector2D Pos, FVector2D Dim, int32 Pt, const TCHAR* Caption)
        {
            auto* T = WidgetTree->ConstructWidget<UTextBlock>();
            T->SetText(FText::FromString(Caption));
            T->SetFont(FCoreStyle::GetDefaultFontStyle("Bold", Pt));
            T->SetJustification(ETextJustify::Center);
            T->SetColorAndOpacity(FSlateColor(FLinearColor(1,.93f,.74f)));
            T->SetShadowColorAndOpacity(FLinearColor::Black);
            T->SetShadowOffset({1,1});
            Place(T, Pos, Dim);
            return T;
        };
        auto Tile = [&](FVector2D Pos, FVector2D Dim)
        {
            auto* Image = WidgetTree->ConstructWidget<UImage>();
            Image->SetBrush(FSlateColorBrush(FLinearColor::White));
            Image->SetColorAndOpacity(FLinearColor(.008f,.018f,.024f,.85f));
            Place(Image,Pos,Dim);
            Part.Segments.Add(Image);
            return Image;
        };
        if (Id == TEXT("Stamina"))
        {
            for (int32 I=0; I<36; ++I)
            {
                const FVector2D Pos = FVector2D(46,43) + FVector2D(0,-39).GetRotated(I*10.);
                Tile(Pos,{4,10})->SetRenderTransformAngle(I*10.f);
            }
            Part.AlternateText = Label({0,34},{96,32},16,TEXT(""));
        }
        else if (Id == TEXT("Wind"))
        {
            // Positive X points north. Rotate cardinal points and wind independently.
            Label({32,0},{32,23},12,TEXT("N"));
            Label({32,74},{32,22},12,TEXT("S"));
            Label({0,37},{21,22},12,TEXT("W"));
            Label({75,37},{21,22},12,TEXT("E"));
            // Keep the arrow above the compass plate.
            LayoutSlot(Part.Pointer)->SetZOrder(2);
        }
        else if (Id == TEXT("Effects"))
        {
            for (int32 I=0; I<6; ++I)
            {
                Tile({0,0},{112,32});
                Part.Badges.Add(Label({0,0},{112,26},12,TEXT("")));
            }
        }
        else
        {
            Tile({0,0},{110,248});
            Tile({47,42},{16,150})->SetRenderTransformPivot({.5,1});
            Part.Badges.Add(Label({0,8},{110,28},13,Id == TEXT("HeroHP") ? TEXT("HP") : TEXT("기사 HP")));
            Part.AlternateText = Label({0,204},{110,32},13,TEXT(""));
        }
    }
}

void URTPSBossHUDRoot::UpdateVariant(FName Id, FRTPSHUDPart& Part, const FRTPSHUDReading& Row)
{
    const int32 Form = Profile().At(Id).Form;
    const bool bAlt = Form > 0;
    if (Part.LastForm != Form)
    {
        for (int32 I = 0; I < Part.OriginalChildren; ++I)
            Part.Panel->GetChildAt(I)->SetVisibility(bAlt ? Gone : VisiblePart);
        Part.Variant->SetVisibility(bAlt ? VisiblePart : Gone);
        Part.LastForm = Form;
    }
    if (Id == TEXT("Wind"))
    {
        LayoutSlot(Part.Pointer)->SetPosition(bAlt ? FVector2D(26,26) : FVector2D(4,3));
        Part.Pointer->SetVisibility(Row.Maximum > .001f ? VisiblePart : Gone);
        if (bAlt)
        {
            Part.Size = {96,96};
            Part.Label->SetVisibility(VisiblePart);
            LayoutSlot(Part.Label)->SetPosition({0,96});
            LayoutSlot(Part.Label)->SetSize({96,28});
            Part.Label->SetJustification(ETextJustify::Center);
            Part.Label->SetText(FText::FromString(Row.Maximum > .001f ? FString::Printf(TEXT("×%.1f"),Row.Maximum) : TEXT("무풍")));
            Part.Size.Y = 124;
            LayoutSlot(Part.Variant)->SetOffsets(FMargin(0,0,0,28));
        }
        else
        {
            Part.Size = {186,50};
            LayoutSlot(Part.Label)->SetPosition({57,21});
            LayoutSlot(Part.Label)->SetSize({125,28});
            Part.Label->SetJustification(ETextJustify::Left);
            Part.Label->SetText(FText::FromString(Row.Text));
        }
    }
    else if (Id == TEXT("Effects"))
    {
        TArray<FString> Entries;
        Row.Text.ParseIntoArray(Entries, TEXT("   ·   "),true);
        if (bEditing) Entries = {TEXT("가드"),TEXT("무적"),TEXT("반격 가능"),TEXT("기사 경직")};
        const int32 Columns = Form == 1 ? 1 : Form == 2 ? 2 : FMath::Max(1,Entries.Num());
        Part.Size = {Columns*116.-4, FMath::Max(1,FMath::DivideAndRoundUp(Entries.Num(),Columns))*36.-4};
        Part.Variant->SetVisibility(VisiblePart);
        for (int32 I=0; I<Part.OriginalChildren; ++I) Part.Panel->GetChildAt(I)->SetVisibility(Gone);
        for (int32 I=0; I<Part.Badges.Num(); ++I)
        {
            const bool Show = Entries.IsValidIndex(I);
            Part.Segments[I]->SetVisibility(Show ? VisiblePart : Gone);
            Part.Badges[I]->SetVisibility(Show ? VisiblePart : Gone);
            if (!Show) continue;
            Part.Badges[I]->SetText(FText::FromString(Entries[I]));
            const FVector2D Pos(I%Columns*116., I/Columns*36.);
            LayoutSlot(Part.Segments[I])->SetPosition(Pos);
            LayoutSlot(Part.Badges[I])->SetPosition(Pos+FVector2D(0,5));
        }
    }
    else if (Id == TEXT("Stamina"))
    {
        Part.Size = bAlt ? FVector2D(96,96) : FVector2D(276,35);
        if (!bAlt) return;
        Part.AlternateText->SetText(FText::AsNumber(FMath::CeilToInt(Row.Value)));
        for (int32 I=0; I<36; ++I)
            Part.Segments[I]->SetColorAndOpacity(I < Row.Fraction*36 ? FLinearColor(.33f,.92f,.51f) : FLinearColor(.03f,.04f,.05f,.82f));
    }
    else
    {
        Part.Size = {Id == TEXT("HeroHP") ? 315. : 568.,46};
        if (!bAlt) return;
        const bool Vertical = Form == 1;
        Part.Size = Vertical ? FVector2D(110,240) : FVector2D(154,62);
        LayoutSlot(Part.Segments[0])->SetSize(Part.Size);
        Part.Segments[1]->SetVisibility(Vertical ? VisiblePart : Gone);
        Part.Segments[1]->SetColorAndOpacity(FLinearColor(.98f,.24f,.12f));
        Part.Segments[1]->SetRenderScale({1,Row.Fraction});
        LayoutSlot(Part.Badges[0])->SetSize({Part.Size.X,26});
        Part.AlternateText->SetText(FText::FromString(Row.Text));
        LayoutSlot(Part.AlternateText)->SetPosition({0,Vertical ? 204. : 31.});
        LayoutSlot(Part.AlternateText)->SetSize({Part.Size.X,30});
    }
}

void URTPSBossHUDRoot::UpdateLayout()
{
    auto* PC = GetOwningPlayer();
    if (!Model || !PC) return;
    const auto* Encounter = PC->GetWorld()->GetGameState<ARTPSBossGameState>();
    bCombat = Encounter && Encounter->bInCombat;
    UIScale = FMath::Max(.01f,UWidgetLayoutLibrary::GetViewportScale(PC));
    const auto Pixels = UWidgetLayoutLibrary::GetViewportSize(PC);
    View = Pixels / UIScale;
    if (View.X < 1 || View.Y < 1) return;
    FMargin Margins;
    FSlateApplication::Get().GetSafeZoneSize(Margins, Pixels);
    Safe = FBox2D(FVector2D(Margins.Left,Margins.Top)/UIScale + FVector2D(12,12),
        View - FVector2D(Margins.Right,Margins.Bottom)/UIScale - FVector2D(12,12));
    for (FName Id : Order) UpdatePanel(Id);
    if (bEditing) Controls();
}

void URTPSBossHUDRoot::UpdatePanel(FName Id)
{
    auto& Part = Parts.FindChecked(Id);
    const auto& Row = Displayed.FindChecked(Id);
    const auto& P = Profile().At(Id);
    const bool Show = bEditing || (Row.bShown && P.AllowsDisplay(bCombat));
    Part.Panel->SetVisibility(Show ? VisiblePart : Gone);
    if (Part.Variant) UpdateVariant(Id,Part,Row);
    if (FMeadowHotbar::Bar(Id)>=0) Part.Size = FMeadowHotbar::Size(P.Form);
    if (Id == TEXT("LockOn")) Part.Size = {56,56};
    if (Id == TEXT("DamageNumbers")) Part.Size = {124,48};
    // Keep a tall bar fully usable even when a previous horizontal form was enlarged.
    const double RenderScale = FMath::Min(double(P.Scale),(Safe.GetSize()/Part.Size).GetMin());
    const FVector2D Half = Part.Size * (RenderScale*.5);
    FVector2D Center = Part.HomeAnchor*View + Part.HomeOffset + (FVector2D(.5,.5)-Part.HomeAnchor)*Half*2;
    if (FollowsActor(Id,P.Form))
        Center = Safe.GetCenter() + (Id == TEXT("Stamina") ? FVector2D(95,80) :
            Id == TEXT("DamageNumbers") ? FVector2D(0,-120) : FVector2D(0,-40));
    if (P.bMoved) Center = Safe.Min + (P.Anchor+P.Offset)*Safe.GetSize();
    Center = ConstrainCenter(Safe,Center,Half);
    Part.Bounds = FBox2D(Center-Half,Center+Half);
    Part.Panel->SetRenderOpacity(bEditing && P.Display == EMeadowDisplay::Hidden ? .34f : P.Opacity);
    const bool NumbersPanel = Id == TEXT("DamageNumbers");
    auto* S = LayoutSlot(Part.Panel);
    S->SetAnchors(FAnchors(0,0));
    S->SetAlignment({.5,.5});
    S->SetPosition(NumbersPanel && !bEditing ? View*.5 : Center);
    S->SetSize(NumbersPanel && !bEditing ? View : Id == TEXT("LockOn") ? FVector2D(36,36) : Part.Size);
    Part.Panel->SetRenderTransformPivot({.5,.5});
    Part.Panel->SetRenderScale(NumbersPanel ? FVector2D(1,1) : FVector2D(RenderScale,RenderScale));
    if (NumbersPanel)
    {
        for (const auto& T : Numbers) T->SetRenderScale({P.Scale,P.Scale});
        if (bEditing)
        {
            for (const auto& T : Numbers) T->SetVisibility(Gone);
            Numbers[0]->SetText(FText::FromString(TEXT("34")));
            Numbers[0]->SetRenderOpacity(1);
            Numbers[0]->SetVisibility(VisiblePart);
            LayoutSlot(Numbers[0])->SetPosition(Part.Size*.5);
        }
    }
    if (Id == TEXT("Notification") || Id == TEXT("CombatLog"))
        Part.Label->SetText(FText::FromString(bEditing && Row.Text.IsEmpty() ?
            (Id == TEXT("Notification") ? TEXT("전투 알림") : TEXT("전투 로그")) : Row.Text));
}

void URTPSBossHUDRoot::ProjectPart(FName Id, FVector2D Point, UWidget& Widget)
{
    const auto& Part = Parts.FindChecked(Id);
    const auto& P = Applied.At(Id);
    if (P.bMoved)
    {
        const FVector2D Preview = Safe.GetCenter() + (Id == TEXT("Stamina") ? FVector2D(95,80) :
            Id == TEXT("DamageNumbers") ? FVector2D(0,-120) : FVector2D(0,-40));
        Point += Part.Bounds.GetCenter()-Preview;
    }
    LayoutSlot(&Widget)->SetPosition(ConstrainCenter(Safe, Point, Part.Size*(P.Scale*.5)));
}
