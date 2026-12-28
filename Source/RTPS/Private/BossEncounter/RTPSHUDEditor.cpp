#include "BossEncounter/RTPSBossHUD.h"

#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "Components/CanvasPanel.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

namespace
{
    using Cmd = EMeadowCommand;
    const TCHAR* PartTitle(FName Id)
    {
        static const TMap<FName,FString> Titles = {
            {TEXT("HeroHP"),TEXT("체력")},{TEXT("HeroMP"),TEXT("마나")},{TEXT("Stamina"),TEXT("스태미나")},
            {TEXT("BossHP"),TEXT("기사 체력")},{TEXT("BossPoise"),TEXT("기사 강인도")},{TEXT("Effects"),TEXT("상태 효과")},
            {TEXT("Wind"),TEXT("풍향")},{TEXT("LockOn"),TEXT("락온")},{TEXT("CombatLog"),TEXT("전투 로그")},
            {TEXT("Notification"),TEXT("알림")},{TEXT("Equipment"),TEXT("장비")},{TEXT("Item"),TEXT("소지품")},
            {TEXT("DamageNumbers"),TEXT("피해 숫자")},{TEXT("Objective"),TEXT("목표")},
            {TEXT("Hotbar1"),TEXT("단축바 1")},{TEXT("Hotbar2"),TEXT("단축바 2")}
        };
        return *Titles.FindChecked(Id);
    }
    FString PartForm(FName Id, int32 Form)
    {
        if (Id == TEXT("Stamina")) return Form ? TEXT("추적 원형") : TEXT("막대");
        if (Id == TEXT("Wind")) return Form ? TEXT("나침반") : TEXT("화살표");
        if (FMeadowProfile::Forms(Id) == 1) return TEXT("기본형");
        if (Form == 2) return Id == TEXT("Effects") || FMeadowHotbar::Bar(Id)>=0 ? TEXT("격자") : TEXT("숫자");
        return Form ? TEXT("세로") : TEXT("가로");
    }
}

bool URTPSBossHUDRoot::BeginLayoutEdit()
{
    auto* PC = GetOwningPlayer();
    auto* State = PC ? PC->GetWorld()->GetGameState<ARTPSBossGameState>() : nullptr;
    auto* Hero = PC ? Cast<ARTPSHero>(PC->GetPawn()) : nullptr;
    if (!Model || bEditing || !State || !State->bEncounterReady || State->bInCombat ||
        State->Result != ERTPSDuelResult::Fighting || !Hero || !Hero->Combat->CanAct() ||
        Hero->Blade->bAttacking || Hero->bRolling || Hero->bCharging || Hero->Combat->IsGuarding()) return false;
    if (bClickMode) SetClickMode(false);
    ClearBarEdit();
    Draft = Applied;
    State->bLayoutEditing = bEditing = true;
    bSaveFailed = false;
    Hero->InterruptActions();
    Hero->DisableInput(PC);
    PC->FlushPressedKeys();
    PC->SetIgnoreLookInput(true);
    PC->SetIgnoreMoveInput(true);
    SetIsFocusable(true);
    SetVisibility(ESlateVisibility::Visible);
    UpdateLayout();
    PC->SetShowMouseCursor(true);
    FInputModeGameAndUI Mode;
    Mode.SetWidgetToFocus(TakeWidget()).SetHideCursorDuringCapture(false).SetLockMouseToViewportBehavior(EMouseLockMode::DoNotLock);
    PC->SetInputMode(Mode);
    InvalidateLayoutAndVolatility();
    return true;
}

void URTPSBossHUDRoot::EndLayoutEdit(bool bApply)
{
    if (!bEditing) return;
    if (bApply)
    {
        if (!Draft.Save()) { bSaveFailed = true; InvalidateLayoutAndVolatility(); return; }
        Applied = Draft;
        bRecovered = false;
    }
    PointerUp();
    ClearBarEdit();
    bEditing = false;
    Buttons.Reset();
    SetIsFocusable(false);
    if (auto* PC = GetOwningPlayer())
    {
        if (auto* State = PC->GetWorld()->GetGameState<ARTPSBossGameState>()) State->bLayoutEditing = false;
        PC->SetIgnoreLookInput(false);
        PC->SetIgnoreMoveInput(false);
        PC->SetShowMouseCursor(false);
        PC->SetInputMode(FInputModeGameOnly());
        PC->FlushPressedKeys();
        if (auto* Hero = Cast<ARTPSHero>(PC->GetPawn()))
        {
            Hero->RefreshGameplayInput();
            Hero->EnableInput(PC);
        }
        SetVisibility(PC->GetHUD() && !PC->GetHUD()->bShowHUD ? ESlateVisibility::Collapsed : ESlateVisibility::HitTestInvisible);
        UpdateLayout();
    }
    InvalidateLayoutAndVolatility();
}

void URTPSBossHUDRoot::Controls()
{
    Buttons.Reset();
    const auto& P = Draft.At(Selected);
    const double X = Safe.GetCenter().X-370;
    const double Y = bBottom ? Safe.Max.Y-203 : Safe.Min.Y+10;
    auto Button = [&](Cmd Act, double Left, double Top, double Width, FString Caption, bool bActive=false)
    {
        const FVector2D Min(X+Left,Y+Top);
        Buttons.Add({Act,FBox2D(Min,Min+FVector2D(Width,34)),MoveTemp(Caption),bActive});
    };
    Button(Cmd::Preset1,16,12,105,TEXT("프리셋 1"),Draft.Active==0);
    Button(Cmd::Preset2,127,12,105,TEXT("프리셋 2"),Draft.Active==1);
    Button(Cmd::Previous,252,12,36,TEXT("<"));
    Button(Cmd::Next,454,12,36,TEXT(">"));
    Button(Cmd::Snap,509,12,115,bSnap ? TEXT("스냅 켜짐") : TEXT("스냅 꺼짐"),bSnap);
    Button(Cmd::Dock,630,12,94,bBottom ? TEXT("위로") : TEXT("아래로"));
    Button(Cmd::Smaller,16,56,34,TEXT("−"));
    Button(Cmd::Larger,175,56,34,TEXT("+"));
    Button(Cmd::Dim,219,56,34,TEXT("−"));
    Button(Cmd::Bright,388,56,34,TEXT("+"));
    Button(Cmd::Form,432,56,139,TEXT("형태   ")+PartForm(Selected,P.Form));
    const TCHAR* Policy[] = {TEXT("항상 표시"), TEXT("전투 중만"), TEXT("숨김")};
    Button(Cmd::Display,581,56,143,Policy[int32(P.Display)]);
    Button(Cmd::Reset,16,100,148,TEXT("선택 초기화"));
    Button(Cmd::ResetAll,172,100,163,TEXT("프리셋 초기화"));
    Button(Cmd::Cancel,480,100,115,TEXT("취소"));
    Button(Cmd::Apply,603,100,121,TEXT("적용"),true);
    InvalidateLayoutAndVolatility();
}

void URTPSBossHUDRoot::Command(EMeadowCommand Action)
{
    if (!bEditing) return;
    auto& P = Draft.At(Selected);
    const int32 Index = Order.IndexOfByKey(Selected);
    switch (Action)
    {
    case Cmd::Preset1: Draft.Active = 0; break;
    case Cmd::Preset2: Draft.Active = 1; break;
    case Cmd::Previous: Selected = Order[(Index+Order.Num()-1)%Order.Num()]; break;
    case Cmd::Next: Selected = Order[(Index+1)%Order.Num()]; break;
    case Cmd::Smaller: case Cmd::Larger:
        P.Scale = FMath::Clamp(P.Scale + (Action == Cmd::Larger ? .1f : -.1f), .5f, 2.f); break;
    case Cmd::Dim: case Cmd::Bright:
        P.Opacity = FMath::Clamp(P.Opacity + (Action == Cmd::Bright ? .1f : -.1f), .2f, 1.f); break;
    case Cmd::Form: P.Form = (P.Form+1)%FMeadowProfile::Forms(Selected); break;
    case Cmd::Display: P.Display = EMeadowDisplay((int32(P.Display)+1)%3); break;
    case Cmd::Snap: bSnap = !bSnap; break;
    case Cmd::Reset: P = {}; break;
    case Cmd::ResetAll: Draft.Presets[Draft.Active].Reset(); break;
    case Cmd::Dock: bBottom = !bBottom; break;
    case Cmd::Apply: EndLayoutEdit(true); return;
    case Cmd::Cancel: EndLayoutEdit(false); return;
    }
    UpdateLayout();
}

void URTPSBossHUDRoot::MoveSelected(FVector2D Center, bool bAlign)
{
    const FVector2D Half = Parts.FindChecked(Selected).Bounds.GetExtent();
    Guides = {-1,-1};
    for (int32 Axis=0; Axis<2; ++Axis)
    {
        double Nearest = 7;
        double Match = Center[Axis];
        auto Try = [&](double Edge)
        {
            for (double Side : {-Half[Axis],0.,Half[Axis]})
            {
                const double Distance = FMath::Abs(Center[Axis]+Side-Edge);
                if (Distance < Nearest)
                {
                    Nearest = Distance;
                    Match = Edge-Side;
                    Guides[Axis] = Edge;
                }
            }
        };
        if (bSnap && bAlign)
        {
            Try(Safe.Min[Axis]);
            Try(Safe.GetCenter()[Axis]);
            Try(Safe.Max[Axis]);
            for (FName Other : Order)
            {
                if (Other == Selected || Draft.At(Other).Display == EMeadowDisplay::Hidden) continue;
                const auto& B = Parts.FindChecked(Other).Bounds;
                Try(B.Min[Axis]); Try(B.GetCenter()[Axis]); Try(B.Max[Axis]);
            }
            Center[Axis] = Guides[Axis] >= 0 ? Match : FMath::GridSnap(Center[Axis],8.);
        }
    }
    const auto Constrained = FBox2D(Safe.Min+Half,Safe.Max-Half).GetClosestPointTo(Center);
    const FVector2D UV = (Constrained-Safe.Min)/Safe.GetSize();
    auto& P = Draft.At(Selected);
    P.bMoved = true;
    P.Anchor = {FMath::GridSnap(UV.X,.5),FMath::GridSnap(UV.Y,.5)};
    P.Offset = UV - P.Anchor;
    UpdatePanel(Selected);
    InvalidateLayoutAndVolatility();
}

void URTPSBossHUDRoot::PointerDown(FVector2D Point)
{
    if (!bEditing) return;
    if (BarDown(Point,false)) return;
    for (const auto& Button : Buttons)
        if (Button.Bounds.IsInside(Point)) { Command(Button.Action); return; }
    const auto Top = Buttons[0].Bounds.Min-FVector2D(16,12);
    if (FBox2D(Top,Top+FVector2D(740,186)).IsInside(Point)) return;
    for (int32 I=Order.Num(); I>=0; --I)
    {
        FName Id = I == Order.Num() ? Selected : Order[I];
        const auto& B = Parts.FindChecked(Id).Bounds;
        if (!B.IsInside(Point)) continue;
        Selected = Id;
        DragOffset = B.GetCenter()-Point;
        bDragging = true;
        Controls();
        return;
    }
}

void URTPSBossHUDRoot::PointerMove(FVector2D Point)
{
    if (DragAction!=EMeadowAction::Empty) { DragPoint=Point; InvalidateLayoutAndVolatility(); return; }
    if (bDragging) MoveSelected(Point+DragOffset,true);
}

void URTPSBossHUDRoot::PointerUp()
{
    bDragging = false;
    Guides = {-1,-1};
    InvalidateLayoutAndVolatility();
}

FReply URTPSBossHUDRoot::NativeOnMouseButtonDown(const FGeometry& Geo, const FPointerEvent& Event)
{
    const auto Point = Geo.AbsoluteToLocal(Event.GetScreenSpacePosition());
    if (bClickMode)
    {
        if (bBagOpen)
        {
            if (Event.GetEffectingButton()==EKeys::LeftMouseButton) BagClick(Point);
            return FReply::Handled();
        }
        const int32 Index = SlotAt(Point);
        if (Index>=0 && Event.GetEffectingButton()==EKeys::LeftMouseButton) ActivateSlot(Index);
        return FReply::Handled();
    }
    if (!bEditing) return FReply::Unhandled();
    if (Event.GetEffectingButton() == EKeys::LeftMouseButton)
        PointerDown(Point);
    if (Event.GetEffectingButton()==EKeys::RightMouseButton) BarDown(Point,true);
    return bDragging || DragAction!=EMeadowAction::Empty ? FReply::Handled().CaptureMouse(TakeWidget()) : FReply::Handled();
}

FReply URTPSBossHUDRoot::NativeOnMouseMove(const FGeometry& Geo, const FPointerEvent& Event)
{
    if (!bEditing) return FReply::Unhandled();
    PointerMove(Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()));
    return FReply::Handled();
}

FReply URTPSBossHUDRoot::NativeOnMouseButtonUp(const FGeometry& Geo, const FPointerEvent& Event)
{
    if (!bEditing) return FReply::Unhandled();
    if (Event.GetEffectingButton() == EKeys::LeftMouseButton)
    {
        BarDrop(Geo.AbsoluteToLocal(Event.GetScreenSpacePosition()));
        PointerUp();
    }
    return FReply::Handled().ReleaseMouseCapture();
}

FReply URTPSBossHUDRoot::NativeOnMouseWheel(const FGeometry&, const FPointerEvent& Event)
{
    if (!bEditing) return FReply::Unhandled();
    const bool Plus = Event.GetWheelDelta() > 0;
    Command(Event.IsShiftDown() ? (Plus ? Cmd::Bright : Cmd::Dim) : (Plus ? Cmd::Larger : Cmd::Smaller));
    return FReply::Handled();
}

FReply URTPSBossHUDRoot::NativeOnKeyDown(const FGeometry&, const FKeyEvent& Event)
{
    if (bClickMode)
    {
        if (!Event.IsRepeat() && Event.GetKey()==EKeys::I) ToggleBag();
        if (!Event.IsRepeat() && (Event.GetKey()==EKeys::Tab || Event.GetKey()==EKeys::Escape)) SetClickMode(false);
        return FReply::Handled();
    }
    if (!bEditing) return FReply::Unhandled();
    const FKey Key = Event.GetKey();
    if (Binding>=0 || DragAction!=EMeadowAction::Empty)
    {
        const uint8 Mask = (Event.IsControlDown()?1:0) | (Event.IsShiftDown()?2:0) | (Event.IsAltDown()?4:0);
        if (!Event.IsRepeat()) BarKey({Key,Mask});
        return FReply::Handled();
    }
    if (Key == EKeys::Left || Key == EKeys::Right || Key == EKeys::Up || Key == EKeys::Down)
    {
        const FVector2D Delta((Key==EKeys::Right)-(Key==EKeys::Left), (Key==EKeys::Down)-(Key==EKeys::Up));
        MoveSelected(Parts.FindChecked(Selected).Bounds.GetCenter()+Delta*(Event.IsShiftDown()?10.:1.)/UIScale,false);
    }
    else if (!Event.IsRepeat())
    {
        if (Key==EKeys::K || Key==EKeys::Escape) Command(Cmd::Cancel);
        if (Key==EKeys::Enter) Command(Cmd::Apply);
        if (Key==EKeys::Tab) Command(Event.IsShiftDown() ? Cmd::Previous : Cmd::Next);
    }
    return FReply::Handled();
}

int32 URTPSBossHUDRoot::NativePaint(const FPaintArgs& Args, const FGeometry& Geo, const FSlateRect& Cull,
    FSlateWindowElementList& Out, int32 Layer, const FWidgetStyle& Style, bool bEnabled) const
{
    if (auto* PC=Cast<ARTPSBossPlayerController>(GetOwningPlayer()); PC && PC->bDemoTitle)
    {
        PC->bTitlePainted=true;
        return PaintDemoTitle(Geo,Out,Layer);
    }
    const int32 BaseLayer = PaintBars(Geo,Out,Super::NativePaint(Args,Geo,Cull,Out,Layer,Style,bEnabled));
    if (!bEditing) return PaintBag(Geo,Out,BaseLayer);
    if (Buttons.IsEmpty()) return BaseLayer;
    const auto Highlight = FLinearColor(.99f,.72f,.31f);
    const auto Border = FLinearColor(.62f,.88f,.86f,.62f);
    const auto Background = FLinearColor(.006f,.015f,.024f,.97f);
    auto Fill = [&](FVector2D Pos, FVector2D Dim, FLinearColor Tint, int32 Z)
    {
        auto G = Geo.ToPaintGeometry(FVector2f(Dim), FSlateLayoutTransform(FVector2f(Pos)));
        FSlateDrawElement::MakeBox(Out, BaseLayer+Z, G, FCoreStyle::Get().GetBrush("WhiteBrush"), ESlateDrawEffect::None, Tint);
    };
    auto Outline = [&](const FBox2D& B, FLinearColor Tint, double Weight)
    {
        for (int I : {0,1})
        {
            Fill({B.Min.X, I ? B.Max.Y-Weight : B.Min.Y},{B.GetSize().X,Weight},Tint,1);
            Fill({I ? B.Max.X-Weight : B.Min.X,B.Min.Y},{Weight,B.GetSize().Y},Tint,1);
        }
    };
    Outline(Safe,Border,1);
    for (FName Id : Order) Outline(Parts.FindChecked(Id).Bounds, Id == Selected ? Highlight : Border, Id == Selected ? 3 : 1);
    if (Guides.X >= 0) Fill({Guides.X,Safe.Min.Y},{1,Safe.GetSize().Y},Highlight,1);
    if (Guides.Y >= 0) Fill({Safe.Min.X,Guides.Y},{Safe.GetSize().X,1},Highlight,1);
    const FVector2D Top = Buttons[0].Bounds.Min-FVector2D(16,12);
    Fill(Top,{740,186},Background,2);
    Fill(Top,{740,2},Highlight,3);
    const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    auto Caption = [&](FString Value, FVector2D Center, FLinearColor Tint, int32 Pt=13)
    {
        auto Font = FCoreStyle::GetDefaultFontStyle("Bold",Pt);
        const FVector2f Dim = Measure->Measure(Value,Font);
        auto G = Geo.ToPaintGeometry(Dim, FSlateLayoutTransform(FVector2f(Center)-Dim*.5f));
        FSlateDrawElement::MakeText(Out, BaseLayer+4, G, Value, Font, ESlateDrawEffect::None, Tint);
    };
    for (const auto& B : Buttons)
    {
        Fill(B.Bounds.Min,B.Bounds.GetSize(),B.bHighlight ? Highlight : FLinearColor(.034f,.066f,.09f),3);
        Caption(B.Label,B.Bounds.GetCenter(),B.bHighlight ? Background : FLinearColor::White);
    }
    const auto& P = Draft.Presets[Draft.Active].FindChecked(Selected);
    Caption(PartTitle(Selected),Top+FVector2D(371,29),Highlight,15);
    Caption(FString::Printf(TEXT("배율 %.0f%%"),P.Scale*100), Top+FVector2D(112,73),FLinearColor::White);
    Caption(FString::Printf(TEXT("불투명도 %.0f%%"),P.Opacity*100), Top+FVector2D(320,73),FLinearColor::White);
    Caption(bSaveFailed ? TEXT("저장 실패 · 경로를 확인하세요") : bRecovered ? TEXT("손상된 설정을 기본값으로 복구했습니다") :
        TEXT("드래그로 이동    ·    휠로 크기 조절    ·    Tab 선택    ·    방향키 미세 조정    ·    Enter 적용    ·    K 취소"),
        Top+FVector2D(370,158),bSaveFailed ? Highlight : Border,11);
    return BaseLayer+4;
}
