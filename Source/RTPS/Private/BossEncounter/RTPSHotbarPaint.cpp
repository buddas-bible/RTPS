#include "BossEncounter/RTPSBossHUD.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSMeadowInventory.h"
#include "Components/CanvasPanel.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

int32 URTPSBossHUDRoot::PaintBars(const FGeometry& Geo, FSlateWindowElementList& Out, int32 Layer) const
{
    using Bar = FMeadowHotbar;
    using Act = EMeadowAction;
    using Reject = EMeadowReject;
    const auto* PC = Cast<ARTPSBossPlayerController>(GetOwningPlayer());
    if (!PC || !Model || View.X<=0 || !Parts.Contains(TEXT("Hotbar2"))) return Layer;
    const auto& B = (bEditing ? Draft : Applied).Hotbar;
    const auto BarInk = FLinearColor(.008f,.018f,.024f,.92f);
    const auto BarGold = FLinearColor(.99f,.73f,.34f);
    const auto Aqua = FLinearColor(.44f,.86f,.75f);
    const auto BarCoral = FLinearColor(1,.32f,.19f);
    const auto White = FLinearColor(.98f,.94f,.82f);
    const auto Measure = FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    float Alpha = 1;
    auto Fill = [&](FBox2D Box,FLinearColor Tint,int32 Z)
    {
        Tint.A*=Alpha;
        auto G=Geo.ToPaintGeometry(FVector2f(Box.GetSize()),FSlateLayoutTransform(FVector2f(Box.Min)));
        FSlateDrawElement::MakeBox(Out,Layer+Z,G,FCoreStyle::Get().GetBrush("WhiteBrush"),ESlateDrawEffect::None,Tint);
    };
    auto Text = [&](FString S,FVector2D Center,float Pt,FLinearColor Tint,int32 Z)
    {
        if (S.IsEmpty()) return;
        Tint.A*=Alpha;
        auto Font=FCoreStyle::GetDefaultFontStyle("Bold",FMath::Max(5,FMath::RoundToInt(Pt)));
        const FVector2f Dim=Measure->Measure(S,Font);
        auto G=Geo.ToPaintGeometry(Dim,FSlateLayoutTransform(FVector2f(Center)-Dim*.5f));
        FSlateDrawElement::MakeText(Out,Layer+Z,G,S,Font,ESlateDrawEffect::None,Tint);
    };
    const double Now=PC->GetWorld()->GetTimeSeconds();
    for (int32 Row=0; Row<2; ++Row)
    {
        const auto& Part=Parts.FindChecked(Row ? TEXT("Hotbar2") : TEXT("Hotbar1"));
        if (!Part.Panel->IsVisible()) continue;
        const auto& Bounds=Part.Bounds;
        const float S=Bounds.GetSize().X/Part.Size.X;
        Alpha=Part.Panel->GetRenderOpacity();
        if (bEditing)
        {
            Fill({Bounds.Min,{Bounds.Max.X,Bounds.Min.Y+19*S}},BarInk,1);
            Text(Part.Size.X<100 ? FString::FromInt(Row+1) :
                FString::Printf(TEXT("단축바 %d  ·  여기를 드래그하여 이동"),Row+1),
                {Bounds.GetCenter().X,Bounds.Min.Y+9*S},10*S,BarGold,2);
        }
        for (int32 I=Row*Bar::Width; I<(Row+1)*Bar::Width; ++I)
        {
            const auto A=B.Actions[I];
            const auto Box=SlotBox(I);
            const auto C=Box.GetCenter();
            const bool Active=bEditing ? I==Binding || I==DragSlot || I==Exchange :
                I==LastSlot && Now<MessageUntil;
            const auto Result=bEditing ? Reject::None : PC->Actions.Check(*PC,A);
            const bool Low=Result==Reject::Stamina || Result==Reject::Weapon || Result==Reject::Depleted;
            const auto Accent=Active ? BarGold : Low ? BarCoral : A==Act::Potion ? Aqua : White;
            Fill(Box,Active ? FLinearColor(.12f,.085f,.04f,.96f) : BarInk,1);
            Fill({Box.Min,{Box.Max.X,Box.Min.Y+2*S}},A==Act::Empty ? FLinearColor(.12f,.16f,.18f) : Accent,2);
            auto Key=B.Keys[I].Caption();
            Text(Key,C-FVector2D(0,14*S), (Key.Len()>5 ? 8 : 10)*S,Active ? BarGold : Aqua,3);
            FString Name=Bar::Caption(A);
            if (A==Act::Potion) Name+=FString::Printf(TEXT(" %d"),PC->Inventory->Potions());
            if (A==Act::Sword) Name=TEXT("장착/해제");
            const double Left=PC->Actions.Remaining(A,Now);
            if (!bEditing && Left>0 && Result!=Reject::Depleted) Name=FString::Printf(TEXT("%.1fs"),Left);
            else if (!bEditing && Low) Name=Bar::Reason(Result);
            Text(Name,C+FVector2D(0,8*S), (Name.Len()>4 ? 8.5f : 10.f)*S,
                Result==Reject::Busy || Result==Reject::Full ? FLinearColor(.48f,.48f,.46f) : Accent,3);
        }
    }
    Alpha=1;
    if (bEditing && !Buttons.IsEmpty())
    {
        Fill(ToolBox(-1),BarInk,4);
        const TCHAR* Commands[]={B.bLocked ? TEXT("잠금 해제") : TEXT("잠금"),TEXT("단축바 초기화"),TEXT("모두 비우기"),TEXT("여기에 제거")};
        for (int32 I=0; I<=10; ++I)
        {
            const auto Box=ToolBox(I);
            Fill(Box,I==10 ? FLinearColor(.20f,.045f,.03f) : FLinearColor(.032f,.066f,.09f),5);
            Text(I<7 ? Bar::Caption(Act(I+1)) : Commands[I-7],Box.GetCenter(),11,I<7 ? White : BarGold,6);
        }
        Text(TEXT("집중참  ·  락온 + 회전 베기"),ToolBox(12).GetCenter(),11,Aqua,6);
        Text(BarHint.IsEmpty() ? TEXT("위 기술을 칸에 드래그   ·   우클릭 키 설정   ·   C Ctrl     S Shift     A Alt") : BarHint,
            ToolBox(-1).GetCenter()+FVector2D(0,40),11,BarGold,6);
        if (DragAction!=Act::Empty)
        {
            Fill({DragPoint-FVector2D(40,16),DragPoint+FVector2D(40,16)},BarInk,7);
            Text(Bar::Caption(DragAction),DragPoint,12,BarGold,8);
        }
    }
    else if (!bBagOpen && (bClickMode || (Now<MessageUntil && PC->Actions.Last!=Reject::None)))
    {
        const auto Pos = FVector2D(View.X*.5,Safe.Min.Y+44);
        Fill({Pos-FVector2D(156,18),Pos+FVector2D(156,18)},BarInk,4);
        Text(Now<MessageUntil && PC->Actions.Last!=Reject::None ? Bar::Reason(PC->Actions.Last) :
            TEXT("단축바 클릭   ·   Tab 전투 복귀"),Pos,13,BarGold,5);
    }
    return Layer+8;
}
