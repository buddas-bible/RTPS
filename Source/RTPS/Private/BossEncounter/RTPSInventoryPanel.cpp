#include "BossEncounter/RTPSBossHUD.h"
#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSMeadowInventory.h"
#include "Engine/World.h"
#include "Framework/Application/SlateApplication.h"
#include "Fonts/FontMeasure.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

namespace MeadowPanel
{
    enum Button { Hand=FMeadowBag::Capacity, Less, More, Use, Split, Merge, Drop, Close, Count };
    double Scale(FVector2D V) { return FMath::Min3(1.,V.X/590.,V.Y/460.); }
}

void URTPSBossHUDRoot::ToggleBag()
{
    if (bBagOpen) { SetClickMode(false); return; }
    SetClickMode(true);
    bBagOpen=bClickMode;
    BagNotice.Reset();
    MergeFrom=INDEX_NONE;
    BagAmount=1;
}

FBox2D URTPSBossHUDRoot::BagBox(int32 Index) const
{
    using namespace MeadowPanel;
    const double S=Scale(View);
    const auto Origin=View*.5-FVector2D(280,211)*S;
    auto Box=[&](double X,double Y,double W,double H)
    {
        return FBox2D(Origin+FVector2D(X,Y)*S,Origin+FVector2D(X+W,Y+H)*S);
    };
    if (Index<0) return Box(0,0,560,422);
    if (Index<Hand) return Box(20+131*(Index%4),85+61*(Index/4),126,56);
    if (Index==Hand) return Box(178,17,250,48);
    if (Index==Close) return Box(440,17,99,48);
    if (Index==Less || Index==More) return Box(Index==Less ? 395 : 495,280,44,36);
    return Box(20+131*(Index-Use),331,126,45);
}

void URTPSBossHUDRoot::BagClick(FVector2D Point)
{
    using namespace MeadowPanel;
    auto& PC=*CastChecked<ARTPSBossPlayerController>(GetOwningPlayer());
    auto& Inv=*PC.Inventory;
    int32 I=0;
    while (I<Count && !BagBox(I).IsInside(Point)) ++I;
    if (I==Count) return;
    if (I==Close) { ToggleBag(); return; }
    BagNotice.Reset();
    const auto Stack=Inv.Bag().Slots[BagSlot];
    bool Done=false;
    if (I<Hand)
    {
        BagSlot=I;
        BagAmount=1;
        if (MergeFrom==INDEX_NONE) return;
        Done=Inv.Merge(PC,MergeFrom,I);
    }
    else if (I==Hand || I==Use)
    {
        if (I==Use && Stack.Empty()) return;
        const auto A=I==Hand || Stack.Id==FMeadowItem::Sword.Id ? EMeadowAction::Sword : EMeadowAction::Potion;
        const auto Reason=PC.Actions.Run(PC,A,BagSlot);
        Done=Reason==EMeadowReject::None;
        if (!Done) BagNotice=FMeadowHotbar::Reason(Reason);
    }
    else if (I==MeadowPanel::Merge && !Stack.Empty())
    {
        MergeFrom=BagSlot;
        BagNotice=TEXT("합칠 대상 칸을 선택하세요");
        return;
    }
    else if (I==Less || I==More)
    {
        BagAmount=FMath::Clamp(BagAmount+(I==Less ? -1 : 1),1,FMath::Max(1,Stack.Quantity));
        MergeFrom=INDEX_NONE;
        return;
    }
    else if (I==Split) Done=Inv.Split(PC,BagSlot,BagAmount);
    else if (I==Drop) Done=Inv.Drop(PC,BagSlot,BagAmount);
    MergeFrom=INDEX_NONE;
    if (Done) BagAmount=1;
    else if (BagNotice.IsEmpty()) BagNotice=TEXT("수량과 빈 공간, 행동 가능 상태를 확인하세요");
}

int32 URTPSBossHUDRoot::PaintBag(const FGeometry& Geo,FSlateWindowElementList& Out,int32 Layer) const
{
    using namespace MeadowPanel;
    const auto* PC=Cast<ARTPSBossPlayerController>(GetOwningPlayer());
    if (!PC || !PC->Inventory || View.X<1 || View.Y<1) return Layer;
    const auto& Inv=*PC->Inventory;
    const auto S=Scale(View);
    const FLinearColor Ink(.009f,.017f,.024f,.98f), Gold(.98f,.72f,.31f), Paper(.96f,.95f,.86f), Mint(.38f,.88f,.73f);
    auto Fill=[&](FBox2D Box,FLinearColor Color,int32 Z)
    {
        const auto G=Geo.ToPaintGeometry(FVector2f(Box.GetSize()),FSlateLayoutTransform(FVector2f(Box.Min)));
        FSlateDrawElement::MakeBox(Out,Layer+Z,G,FCoreStyle::Get().GetBrush("WhiteBrush"),ESlateDrawEffect::None,Color);
    };
    auto Label=[&](FString Value,FVector2D Center,FLinearColor Color,int32 Size=13)
    {
        const auto Font=FCoreStyle::GetDefaultFontStyle("Bold",FMath::Max(6,FMath::RoundToInt(Size*S)));
        const FVector2f Dim=FSlateApplication::Get().GetRenderer()->GetFontMeasureService()->Measure(Value,Font);
        const auto G=Geo.ToPaintGeometry(Dim,FSlateLayoutTransform(FVector2f(Center)-Dim*.5f));
        FSlateDrawElement::MakeText(Out,Layer+5,G,Value,Font,ESlateDrawEffect::None,Color);
    };
    if (!bBagOpen)
    {
        const auto* State=PC->GetWorld()->GetGameState<ARTPSBossGameState>();
        if (!State || State->Result!=ERTPSDuelResult::Fighting || bClickMode) return Layer;
        const auto* Pickup=Inv.Nearest(*PC);
        if (!Pickup) return Layer;
        const auto* Item=FMeadowItem::Find(Pickup->Stack.Id);
        if (!Item) return Layer;
        const FVector2D C(View.X*.5,View.Y*.63), Extent=FVector2D(151,20)*S;
        Fill(FBox2D(C-Extent,C+Extent),Ink,1);
        Label(FString::Printf(TEXT("[G] %s ×%d 줍기    ·    [I] 가방"),Item->Title,Pickup->Stack.Quantity),C,Gold);
        return Layer+5;
    }
    const auto& Bag=Inv.Bag();
    const auto Origin=BagBox(-1).Min;
    Fill(BagBox(-1),Ink,1);
    Label(TEXT("소지품"),Origin+FVector2D(82,41)*S,Gold,20);
    for (int32 I=0;I<Count;++I)
    {
        const auto R=BagBox(I);
        const auto C=R.GetCenter();
        const bool bSelectedSlot=I==BagSlot || I==MergeFrom;
        if (bSelectedSlot) Fill(R.ExpandBy(2*S),Gold,2);
        Fill(R,bSelectedSlot ? FLinearColor(.09f,.14f,.15f) : FLinearColor(.03f,.055f,.067f),3);
        if (I<Hand)
        {
            const auto& Stack=Bag.Slots[I];
            const auto* Item=FMeadowItem::Find(Stack.Id);
            if (!Item) continue;
            const bool Flask=Item->Icon==EMeadowItemIcon::Flask;
            auto Glyph=[&](double Y,double W,double H)
            {
                const auto Center=C+FVector2D(-48,Y)*S, Radius=FVector2D(W,H)*S;
                Fill(FBox2D(Center-Radius,Center+Radius),Flask ? Mint : Gold,4);
            };
            Glyph(0,2,11);
            Glyph(4,Flask ? 7 : 8,Flask ? 7 : 1);
            Label(FString::Printf(TEXT("%s ×%d"),Item->Title,Stack.Quantity),C+FVector2D(10,0)*S,Paper);
        }
        else if (I==Hand) Label(Bag.MainHand.IsNone() ? TEXT("주무기  ·  한손검 장착") : TEXT("주무기  ·  한손검 해제"),C,Gold);
        else
        {
            const TCHAR* PanelCaptions[]={TEXT("−"),TEXT("+"),TEXT("사용 / 장착"),TEXT("분할"),TEXT("합치기"),TEXT("버리기"),TEXT("닫기 [I]")};
            Label(PanelCaptions[I-Less],C,I==Drop ? FLinearColor(1,.52f,.38f) : Paper);
        }
    }
    Label(FString::FromInt(BagAmount),Origin+FVector2D(467,298)*S,Paper);
    Label(FString::Printf(TEXT("회복약 %d개   ·   체력 +%.0f   /   재사용 5초"),Inv.Potions(),FMeadowItem::Potion.Heal),
        Origin+FVector2D(185,298)*S,Mint);
    Label(!Inv.IsWritable() ? TEXT("저장 데이터를 확인하세요 · 읽기 전용") :
        BagNotice.IsEmpty() ? TEXT("칸을 고른 뒤 − / + 로 분할하거나 버릴 수량을 정하세요") : BagNotice,
        Origin+FVector2D(280,397)*S,Gold,12);
    return Layer+5;
}
