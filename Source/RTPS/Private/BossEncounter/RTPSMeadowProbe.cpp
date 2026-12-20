#include "BossEncounter/RTPSBossEncounter.h"

#if UE_BUILD_DEVELOPMENT
#include "Blueprint/WidgetBlueprintLibrary.h"
#include "Blueprint/UserWidget.h"
#include "Components/DirectionalLightComponent.h"
#include "Components/SkeletalMeshComponent.h"
#include "Engine/DirectionalLight.h"
#include "Engine/GameInstance.h"
#include "Engine/World.h"
#include "EngineUtils.h"
#include "Game/RTPSRuntimeTest.h"
#include "Grass/RTPSVegetationGridSubsystem.h"
#include "Kismet/GameplayStatics.h"
#include "Kismet/KismetSystemLibrary.h"
#include "Misc/CommandLine.h"
#include "OnlineSubsystem.h"
#include "TimerManager.h"

void RecordMeadowStart(ARTPSHero& Hero, ARTPSAshKnight& Knight)
{
    UWorld* World = Hero.GetWorld();
    int32 Heroes = 0, Knights = 0, Possessed = 0;
    for (ACharacter* Actor : TActorRange<ACharacter>(World))
    {
        Heroes += Actor->IsA<ARTPSHero>();
        Knights += Actor->IsA<ARTPSAshKnight>();
        Possessed += Actor->IsPlayerControlled();
    }
    TArray<UUserWidget*> Widgets;
    UWidgetBlueprintLibrary::GetAllWidgetsOfClass(World, Widgets, UUserWidget::StaticClass(), true);
    const FVector Delta = Knight.GetActorLocation() - Hero.GetActorLocation();
    const FVector Facing = Delta.GetSafeNormal2D();
    const auto* Online = IOnlineSubsystem::Get();
    RTPSRuntimeTest::Emit(TEXT("world_ready"), {
        {TEXT("map"), World->GetMapName()},
        {TEXT("mode"), World->GetAuthGameMode()->GetClass()->GetName()},
        {TEXT("controller"), Hero.GetController()->GetClass()->GetName()},
        {TEXT("pawn_class"), Hero.GetClass()->GetName()},
        {TEXT("knight_class"), Knight.GetClass()->GetName()},
        {TEXT("world_seconds"), LexToString(World->GetTimeSeconds())},
        {TEXT("standalone"), LexToString(int32(World->GetNetMode() == NM_Standalone))},
        {TEXT("net_driver"), LexToString(int32(World->GetNetDriver() != nullptr))},
        {TEXT("provider"), Online ? Online->GetSubsystemName().ToString() : TEXT("None")},
        {TEXT("local_players"), LexToString(World->GetGameInstance()->GetLocalPlayers().Num())},
        {TEXT("heroes"), LexToString(Heroes)}, {TEXT("knights"), LexToString(Knights)},
        {TEXT("possessed"), LexToString(Possessed)}, {TEXT("widgets"), LexToString(Widgets.Num())},
        {TEXT("hero"), Hero.GetActorLocation().ToString()},
        {TEXT("knight"), Knight.GetActorLocation().ToString()},
        {TEXT("hero_scale"), LexToString(Hero.GetActorScale3D().Z)},
        {TEXT("knight_scale"), LexToString(Knight.GetActorScale3D().Z)},
        {TEXT("distance_cm"), LexToString(Delta.Size2D())},
        {TEXT("hero_dot"), LexToString(Hero.GetActorForwardVector() | Facing)},
        {TEXT("knight_dot"), LexToString(Knight.GetActorForwardVector() | -Facing)},
        {TEXT("meshes"), LexToString(int32(Hero.GetMesh()->GetSkeletalMeshAsset() != nullptr)
            + int32(Knight.GetMesh()->GetSkeletalMeshAsset() != nullptr))}
    });

    for (auto* Light : TActorRange<ADirectionalLight>(World))
    {
        const auto* Component = Light->GetLightComponent();
        RTPSRuntimeTest::Emit(TEXT("meadow_light"), {
            {TEXT("role"), Light->ActorHasTag(TEXT("MeadowSun")) ? TEXT("sun") : TEXT("moon")},
            {TEXT("pitch"), LexToString(Component->GetComponentRotation().Pitch)},
            {TEXT("intensity"), LexToString(Component->Intensity)},
            {TEXT("kelvin"), LexToString(Component->bUseTemperature ? Component->Temperature : 0.f)},
            {TEXT("visible"), LexToString(int32(Component->IsVisible() && !Light->IsHidden()))}
        });
    }

    auto* Grid = World->GetSubsystem<URTPSVegetationGridSubsystem>();
    auto Sample = [Grid](const FVector& Point)
    {
        const auto Map = Grid->GetGrassMapSample(Point);
        const auto Cell = Grid->GetCellAtLocation(Point);
        RTPSRuntimeTest::Emit(TEXT("meadow_cell"), {
            {TEXT("position"), Point.ToString()},
            {TEXT("kind"), StaticEnum<ERTPSGrassType>()->GetNameStringByValue(int64(Map.Type))},
            {TEXT("source"), StaticEnum<ERTPSGrassDataSource>()->GetNameStringByValue(int64(Map.Source))},
            {TEXT("roots"), LexToString(Cell.InstanceCount)},
            {TEXT("fuel"), LexToString(Cell.Fuel)}
        });
    };
    Sample(FVector(-350, 50, 100));
    Sample(FVector(-350, 550, 100));
    // The open strip runs along the south edge. Require a ground hit, not just an empty grid cell.
    FHitResult Ground;
    if (World->LineTraceSingleByChannel(Ground, FVector(50, -6750, 1500),
        FVector(50, -6750, -1000), ECC_Visibility))
    {
        Sample(Ground.ImpactPoint);
    }
    RTPSRuntimeTest::Emit(TEXT("meadow_sampled"));
    // Only the unattended Development verifier owns level reloads and process exit.
    if (World->WorldType == EWorldType::Game && FParse::Param(FCommandLine::Get(), TEXT("RTPSVerifyMeadow")))
    {
        const int32 Run = UGameplayStatics::GetIntOption(World->GetAuthGameMode()->OptionsString, TEXT("MeadowRun"), 1);
        FTimerHandle Timer;
        World->GetTimerManager().SetTimer(Timer, FTimerDelegate::CreateWeakLambda(World, [World, Run]()
        {
            if (Run < 3)
            {
                UGameplayStatics::OpenLevel(World, FName(TEXT("/Game/BossEncounter/Maps/L_BossMeadow")),
                    true, FString::Printf(TEXT("MeadowRun=%d"), Run + 1));
            }
            else
            {
                UKismetSystemLibrary::QuitGame(World, World->GetFirstPlayerController(), EQuitPreference::Quit, false);
            }
        }), 1.f, false);
    }
}
#endif
