#include "BossEncounter/RTPSBossHUD.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSBladeComponent.h"
#include "BossEncounter/RTPSCombatSystem.h"
#include "Components/CanvasPanel.h"
#include "Engine/World.h"

namespace
{
    using Bar = FMeadowHotbar;
    using Act = EMeadowAction;
    FName PanelId(int32 Index) { return Index<Bar::Width ? TEXT("Hotbar1") : TEXT("Hotbar2"); }
}

void URTPSBossHUDRoot::SetClickMode(bool bEnabled)
{
    auto* PC = GetOwningPlayer();
    auto* H = PC ? Cast<ARTPSHero>(PC->GetPawn()) : nullptr;
    if (!PC || bClickMode==bEnabled || bEditing) return;
    const auto* State=PC->GetWorld()->GetGameState<ARTPSBossGameState>();
    if (bEnabled && (!H || !IsVisible() || H->bCharging || H->Combat->IsGuarding() ||
        !State || State->Result!=ERTPSDuelResult::Fighting)) return;
    bClickMode=bEnabled;
    if (!bEnabled) bBagOpen=false;
    PC->FlushPressedKeys();
    PC->SetShowMouseCursor(bEnabled);
    PC->SetIgnoreMoveInput(bEnabled);
    PC->SetIgnoreLookInput(bEnabled);
    SetIsFocusable(bEnabled);
    if (bEnabled)
    {
        H->RefreshGameplayInput();
        H->DisableInput(PC);
        SetVisibility(ESlateVisibility::Visible);
        FInputModeGameAndUI Mode;
        Mode.SetWidgetToFocus(TakeWidget()).SetHideCursorDuringCapture(false);
        PC->SetInputMode(Mode);
    }
    else
    {
        SetVisibility(ESlateVisibility::HitTestInvisible);
        PC->SetInputMode(FInputModeGameOnly());
        if (H) { H->RefreshGameplayInput(); H->EnableInput(PC); }
    }
    InvalidateLayoutAndVolatility();
}

bool URTPSBossHUDRoot::Hotkey(FMeadowKey Key)
{
    if (bEditing || bClickMode) return false;
    const int32 Index = Applied.Hotbar.Find(Key);
    if (Index==INDEX_NONE) return false;
    ActivateSlot(Index);
    return true;
}

EMeadowReject URTPSBossHUDRoot::ActivateSlot(int32 Index)
{
    auto* PC = Cast<ARTPSBossPlayerController>(GetOwningPlayer());
    if (bEditing || !PC || Index<0 || Index>=Bar::Count) return EMeadowReject::Focus;
    LastSlot=Index;
    MessageUntil=PC->GetWorld()->GetTimeSeconds()+.75;
    const auto Result = PC->Actions.Run(*PC,Applied.Hotbar.Actions[Index]);
    InvalidateLayoutAndVolatility();
    return Result;
}

FBox2D URTPSBossHUDRoot::SlotBox(int32 Index) const
{
    const auto& Part = Parts.FindChecked(PanelId(Index));
    const double Scale = Part.Bounds.GetSize().X / Part.Size.X;
    const int32 Cols = FMath::RoundToInt(Part.Size.X/62.);
    Index %= Bar::Width;
    const FVector2D Start = Part.Bounds.Min+FVector2D(62*(Index%Cols)+1,20+56*(Index/Cols))*Scale;
    return FBox2D(Start,Start+FVector2D(60,54)*Scale);
}

int32 URTPSBossHUDRoot::SlotAt(FVector2D Point) const
{
    for (int32 I=Bar::Count-1; I>=0; --I)
        if (Parts.FindChecked(PanelId(I)).Panel->IsVisible() && SlotBox(I).IsInside(Point)) return I;
    return INDEX_NONE;
}

// Palette follows the B07 toolbar when docked on the opposite edge.
FBox2D URTPSBossHUDRoot::ToolBox(int32 Tool) const
{
    const FVector2D Origin(Safe.GetCenter().X-370,bBottom ? Safe.Max.Y-326 : Safe.Min.Y+202);
    if (Tool<0) return FBox2D(Origin,Origin+FVector2D(740,116));
    const FVector2D Start = Origin + FVector2D(13+(Tool%7)*102, Tool<7 ? 9 : 47);
    return FBox2D(Start,Start+FVector2D(97,33));
}

void URTPSBossHUDRoot::ClearBarEdit()
{
    DragAction=Act::Empty;
    DragSlot=Binding=Exchange=INDEX_NONE;
    BarHint.Reset();
    InvalidateLayoutAndVolatility();
}

bool URTPSBossHUDRoot::BarDown(FVector2D Point, bool bRight)
{
    auto& B = Draft.Hotbar;
    const int32 Index = SlotAt(Point);
    if (Binding>=0 || DragAction!=Act::Empty) { ClearBarEdit(); return true; }
    if (ToolBox(-1).IsInside(Point))
    {
        ClearBarEdit();
        if (ToolBox(7).IsInside(Point)) B.bLocked=!B.bLocked;
        else if (B.bLocked) BarHint=TEXT("잠금을 먼저 해제하세요");
        else if (ToolBox(8).IsInside(Point)) B=Bar();
        else if (ToolBox(9).IsInside(Point)) for (auto& A : B.Actions) A=Act::Empty;
        else
        {
            for (int32 I=0; I<7; ++I)
                if (ToolBox(I).IsInside(Point)) { DragAction=Act(I+1); DragPoint=Point; break; }
        }
        return true;
    }
    if (Index<0 || Buttons.IsEmpty()) return false;
    const auto Top = Buttons[0].Bounds.Min - FVector2D(16,12);
    if (FBox2D(Top,Top+FVector2D(740,186)).IsInside(Point)) return false;
    ClearBarEdit();
    Selected = PanelId(Index);
    Controls();
    if (B.bLocked) { BarHint=TEXT("잠금을 먼저 해제하세요"); return true; }
    if (bRight)
    {
        Binding=Index;
        BarHint=TEXT("새 키 입력   ·   Ctrl / Shift / Alt 조합   ·   Delete 키 해제   ·   Esc 취소");
    }
    else if (B.Actions[Index]!=Act::Empty)
    {
        DragSlot=Index;
        DragAction=B.Actions[Index];
        DragPoint=Point;
    }
    return true;
}

void URTPSBossHUDRoot::BarDrop(FVector2D Point)
{
    if (DragAction==Act::Empty) return;
    auto& B = Draft.Hotbar;
    if (!B.bLocked)
    {
        const int32 Target = SlotAt(Point);
        const FVector2D Top = Buttons[0].Bounds.Min-FVector2D(16,12);
        if (DragSlot>=0 && ToolBox(10).IsInside(Point)) B.Actions[DragSlot]=Act::Empty;
        else if (Target>=0 && !ToolBox(-1).IsInside(Point) && !FBox2D(Top,Top+FVector2D(740,186)).IsInside(Point))
        {
            if (DragSlot>=0) Swap(B.Actions[Target], B.Actions[DragSlot]);
            else B.Actions[Target]=DragAction;
        }
    }
    ClearBarEdit();
}

bool URTPSBossHUDRoot::BarKey(FMeadowKey Key)
{
    if (Key.Key==EKeys::Escape) { ClearBarEdit(); return true; }
    if (Binding<0 || Key.Key.IsModifierKey()) return false;
    InvalidateLayoutAndVolatility();
    auto& B = Draft.Hotbar;
    if (Exchange>=0)
    {
        if (Key.Key==EKeys::Enter && B.Bind(Binding,B.Keys[Exchange],true)) ClearBarEdit();
        return true;
    }
    if (Key.Key==EKeys::Delete) Key={};
    else if (CastChecked<ARTPSBossPlayerController>(GetOwningPlayer())->IsDirectKey(Key.Key))
    {
        BarHint=TEXT("기본 조작과 충돌합니다. 다른 키를 입력하세요.   ·   Esc 취소");
        return true;
    }
    else if (!FMeadowKey::Allowed(Key.Key))
    {
        BarHint=TEXT("영문자, 숫자, - 또는 = 키를 선택하세요.   ·   Esc 취소");
        return true;
    }
    if (!B.Bind(Binding,Key,false))
    {
        Exchange=B.Find(Key);
        BarHint=FString::Printf(TEXT("%d번 바 %d번 칸과 충돌   ·   Enter 키 교환   ·   Esc 취소"),Exchange/12+1,Exchange%12+1);
    }
    else ClearBarEdit();
    return true;
}
