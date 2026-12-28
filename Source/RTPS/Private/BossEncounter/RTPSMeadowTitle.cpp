#include "BossEncounter/RTPSBossEncounter.h"
#include "BossEncounter/RTPSBossHUD.h"
#include "Engine/World.h"
#include "Fonts/FontMeasure.h"
#include "Framework/Application/SlateApplication.h"
#include "Game/RTPSRuntimeTest.h"
#include "Rendering/DrawElements.h"
#include "Styling/CoreStyle.h"

// The demo URL is used only on the first visit. Absolute retry travel drops the option.
void ARTPSBossPlayerController::OpenDemoTitle()
{
    if (!MeadowHUD || bDemoTitle) return;
    FlushPressedKeys();
    SetIgnoreLookInput(true);
    SetIgnoreMoveInput(true);
    bDemoTitle=true;
    MeadowHUD->InvalidateLayoutAndVolatility();
}

void ARTPSBossPlayerController::EnterDemo()
{
    if (!bDemoTitle || !bTitlePainted) return;
    bDemoTitle=false;
    FlushPressedKeys();
    SetIgnoreLookInput(false);
    SetIgnoreMoveInput(false);
    MeadowHUD->InvalidateLayoutAndVolatility();
    RTPSRuntimeTest::Emit(TEXT("meadow_enter"),{{TEXT("map"),GetWorld()->GetMapName()}});
}

int32 URTPSBossHUDRoot::PaintDemoTitle(const FGeometry& Geo,FSlateWindowElementList& Out,int32 Layer) const
{
    const FVector2f ViewSize(Geo.GetLocalSize());
    const float Scale=FMath::Min(ViewSize.X/1280.f,ViewSize.Y/720.f);
    const FVector2f Origin=ViewSize*.5f-FVector2f(640,360)*Scale;
    const auto Measure=FSlateApplication::Get().GetRenderer()->GetFontMeasureService();
    const FLinearColor Gold(1,.66f,.26f),Paper(.99f,.96f,.84f),Mist(.68f,.84f,.80f);
    auto Box=[&](FVector2f At,FVector2f Extent,FLinearColor Color)
    {
        const auto G=Geo.ToPaintGeometry(Extent,FSlateLayoutTransform(At));
        FSlateDrawElement::MakeBox(Out,Layer+1,G,FCoreStyle::Get().GetBrush("WhiteBrush"),ESlateDrawEffect::None,Color);
    };
    auto Label=[&](const TCHAR* Value,float Top,int32 Points,FLinearColor Tint)
    {
        const FString Text(Value);
        const auto Font=FCoreStyle::GetDefaultFontStyle("Bold",Points);
        const FVector2f Size=Measure->Measure(Text,Font);
        const auto G=Geo.ToPaintGeometry(Size,FSlateLayoutTransform(Scale,Origin+FVector2f(98,Top)*Scale));
        FSlateDrawElement::MakeText(Out,Layer+2,G,Text,Font,ESlateDrawEffect::None,Tint);
    };
    // Keep the live, wind-swept field visible behind the type.
    Box({0,0},ViewSize,{.004f,.012f,.017f,.20f});
    for (int32 I=0;I<96;++I)
        Box({ViewSize.X*I/96.f,0},{ViewSize.X/96.f+.5f,ViewSize.Y},
            {.006f,.016f,.022f,.92f*(1-FMath::SmoothStep(.19f,.84f,I/96.f))});
    Box(Origin+FVector2f(98,184)*Scale,FVector2f(58,3)*Scale,Gold);
    Label(TEXT("A S H E N    /    M E A D O W"),131,14,Gold);
    Label(TEXT("잿빛 기사"),211,58,Paper);
    Label(TEXT("바람의 초원  ·  일대일 결투"),322,17,Mist);
    Label(TEXT("ENTER    결투 시작"),466,21,Gold);
    Label(TEXT("K   HUD 편집      I   가방      Q   게임 종료"),538,13,Paper);
    return Layer+2;
}
