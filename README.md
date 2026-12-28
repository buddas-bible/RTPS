# RTPS — 잿빛 기사와 복셀 아레나

## 잿빛 기사 · 오프라인 Win64 데모

UE 5.8에서 초원의 잔디를 자르고 눕히며 대검을 든 기사와 싸우는 싱글 플레이 액션 RPG입니다. 체력이 절반 이하가 되면 기사가 불을 붙인 대검을 휘두르고 전장은 노을에서 달밤으로 바뀝니다. HUD 배치와 전리품은 다음 실행에서도 유지됩니다.

패키지의 **Play-Meadow.cmd**를 실행하고 Enter로 입장합니다. Steam 로그인은 필요하지 않습니다. 조우 전 K로 HUD를 편집하고 전투 중 1~4로 약공격, 강공격, 회전 베기, 물약을 사용합니다. 패배 후 R로 재도전하고 토벌 후 Enter로 전리품을 받습니다.

[기술 사례와 시연 순서](docs/boss/B16.md) · [패키징 스크립트](Tools/Build-RTPSMeadowDemo.ps1) · [검증 스크립트](Tools/Test-RTPSMeadowDemo.ps1)

**B16 검증 빌드**는 `c962b59`에 B16 변경을 적용한 UE 5.8.4 Win64 Development입니다. 게임 실행 파일의 SHA-256은 `1C5CC70D9DB14780A22D9F5785374D87FAACF3DD730E29A06146D43EF9C3FFBE`입니다. [실측 결과](docs/boss/B16.md#win64-측정-결과)에서 전투 3회, 성능 측정 3회와 첫 점화 지연을 확인할 수 있습니다.

저장소 루트에서 PowerShell로 빌드한 뒤 직접 실행하거나 화면 캡처 없이 검증할 수 있습니다. 기본 엔진 설치 경로가 다르면 첫 명령에 `-EngineRoot`를 지정합니다.

```powershell
./Tools/Build-RTPSMeadowDemo.ps1
./Saved/B16Stage/Windows/Play-Meadow.cmd
```

데모를 종료하고 다음 명령을 실행합니다.

```powershell
./Tools/Test-RTPSMeadowDemo.ps1 -Repeat 3 -OutputRoot ./Saved/BossTests
```

`MeadowBuild.json`은 기준 커밋, 빌드에 포함된 미커밋 경로, 실제 Win64 게임 바이너리의 SHA-256을 기록합니다. 검증 결과는 `Saved/BossTests/B16-*/result.json`에서 확인합니다. 각 프로세스의 이벤트, 프레임 측정 원본과 세이브는 회차별 폴더에 남습니다. 기존 멀티플레이는 아래 안내를 따릅니다.

## Voxel Arena

RTPS는 UE 5.8 C++로 만든 1대1 복셀 아레나입니다. 상대 발밑을 부수면 아웃시킬 수 있고, 지형을 생성하면 새 발판에 착지할 수 있습니다. 서버가 지형 편집과 낙하를 판정합니다. 결과 화면을 거쳐 로비로 돌아오면 두 사람이 다시 준비하고 초기 지형에서 재경기할 수 있습니다.

## Win64 빌드로 플레이

Windows 패키지의 파일을 같은 폴더 구조로 유지한 채 `RTPS.exe`를 실행합니다. 호스트는 방을 만들고 참가자는 세션에 참가합니다. 로비에서 호스트가 `Q` 또는 `E`로 **Voxel Arena 1v1**을 고릅니다. 두 플레이어가 각각 `R`로 준비하고 호스트가 `G`로 시작합니다. 경기 결과가 표시되고 5초 후 같은 로비로 돌아옵니다.

| 경기 조작 | 키 |
|---|---|
| 이동 및 점프 | WASD, Space |
| 복셀 파괴 | 마우스 왼쪽 버튼 |
| 복셀 생성 | 마우스 오른쪽 버튼 |

### 한 PC에서 두 프로세스로 재현

Win64 Development 패키지의 루트에서 PowerShell 두 개를 열고 아래 명령을 각각 실행합니다. 첫 프로세스가 로비를 열면 두 번째 프로세스를 연결합니다.

```powershell
# 호스트
.\RTPS.exe -windowed -ResX=960 -ResY=540 -nosteam '-ini:Engine:[OnlineSubsystem]:DefaultPlatformService=NULL' -port=17845 -RTPSAutoCreateSession -RTPSAutoReadyInLobby -RTPSAutoStartQuest -RTPSAutoQuestId=voxel_arena -RTPSAutoExpectedPlayers=2 -RTPSAutoArenaDemo

# 참가자
.\RTPS.exe 127.0.0.1:17845 -windowed -ResX=960 -ResY=540 -nosteam '-ini:Engine:[OnlineSubsystem]:DefaultPlatformService=NULL' -RTPSAutoReadyInLobby
```

자동 재현에서는 호스트가 중앙 발판을 생성하고 착지한 뒤 참가자 발밑을 제거합니다. 양쪽 결과를 확인하면 로비로 돌아가 같은 순서를 반복합니다. 직접 플레이하려면 `-RTPSAutoReadyInLobby`, `-RTPSAutoStartQuest`, `-RTPSAutoArenaDemo`를 빼고 로비 조작을 사용합니다.

## 기술 사례

- [동시 복셀 편집에서 최신 밀도와 충돌 유지하기](TECHNICAL_CASE.md)
- [Steam 재경기 자동 검증과 JSONL 기록 충돌 해결](TECHNICAL_CASE.md#steam-재경기-자동-검증과-jsonl-기록-충돌-해결)

- [서버 편집 승인](Source/RTPS/Private/Controller/RTPSPlayerController.cpp)
- [청크 메시 생성과 오래된 결과 폐기](Source/RTPS/Private/VoxelAuthoring/VoxelChunk.cpp)
- [편집 연산과 청크 스냅샷 동기화](Source/RTPS/Private/VoxelAuthoring/VoxelChunkManager.cpp)
- [서버 아웃 판정과 재경기](Source/RTPS/Private/Arena/ArenaGameMode_Steal.cpp)

## 소스에서 빌드

이 프로젝트에서 검증한 환경은 UE 5.8.4, Visual Studio 2026의 MSVC 14.51, Windows x64입니다. 저장소를 받은 뒤 Git LFS 콘텐츠를 받아야 합니다.

```powershell
git lfs pull
$ue = 'E:/Game/UE_5.8'  # 자신의 엔진 경로로 변경
$project = (Resolve-Path .\RTPS.uproject).Path
& "$ue/Engine/Build/BatchFiles/Build.bat" RTPSEditor Win64 Development "-Project=$project" -WaitMutex -NoHotReloadFromIDE
& "$ue/Engine/Build/BatchFiles/RunUAT.bat" BuildCookRun "-project=$project" -target=RTPS -platform=Win64 -clientconfig=Development -build -cook -stage -package -pak -iostore -archive "-archivedirectory=$PWD/Artifacts" '-AdditionalCookerOptions=-noshaderworker' '-ubtargs=-NoHotReloadFromIDE -MaxParallelActions=4' -unattended -nop4
```
## 패키지 검증 기록

패키지 실행 파일 두 개로 메인 메뉴에서 방 생성, 루프백 연결, 두 명 준비, 아레나 진입, 생성 발판 착지, 상대 발판 파괴와 아웃, 결과 HUD, 로비 복귀, 초기 지형에서 재경기까지 확인했습니다. 검증은 Development 빌드에서 스크립트로 조작했으며 Steam 서비스에서의 검색·접속은 포함하지 않았습니다.

유효한 Unreal 패키지 서명이 없는 매니퀸 파일 다섯 개를 제거했습니다. 그중 네 에셋의 기존 참조는 Core Redirect로 프로젝트 안의 유효한 동명 에셋에 연결했습니다. 기존 참조가 발견되지 않은 물리 에셋에는 리디렉션을 추가하지 않았습니다.

UE 5.8.4의 Win64 Development 빌드에서 이전 출력을 지우고 735개 패키지를 전체 쿠킹했습니다. 쿠커는 오류 0건과 경고 27건을 보고했고, 같은 BuildCookRun 실행에서 패키징과 아카이브가 종료 코드 0으로 완료됐습니다. 새 실행 파일 두 개로 경기와 로비 복귀를 각각 두 번 확인했습니다.

## 잔디 바람과 절단 검증

```powershell
pwsh -NoProfile -File ./Tools/Test-RTPSCommitGrass.ps1 -Commit f0278d4
```

지정한 커밋을 별도 작업 트리에 체크아웃하고 UE 5.8 에디터 타깃을 빌드합니다. 에디터 Python이 `M_Grass3`의 `MPC_Wind` 배선을 검사한 뒤, `BezierGrassTest`에서 풍향 90°와 세기 0을 순서대로 적용합니다. 각 조건에서 F에 연결된 블루프린트 이벤트를 호출해 절단 마스크, 절단 위치의 버스트, 두 Niagara 시스템의 실제 입자 수를 확인합니다.

S05가 포함된 커밋은 같은 빌드로 `BezierGrassTest`를 새로 열고 화면 캡처 없이 F 입력을 실행합니다. Niagara의 입자 수, S04 곡선 제어점과의 오차, 원본 잔디 팔레트, 지면 충돌과 수명 종료를 확인합니다. 통합 `result.json`의 `s05.observation`에 측정값이 들어가고, S05 실패 단계는 `s05/verify_shape`처럼 기록됩니다. S05 이전 커밋은 기존 검증을 실행하고 S05를 `SKIPPED`로 표시합니다.

S06이 포함된 커밋은 같은 빌드로 새 세션에서 F를 두 번 입력합니다. 밑동의 유지와 축소를 관찰하고, 실제로 제거된 인스턴스의 위치와 개수를 두 절단의 기록과 비교합니다. `s06.observation`에 묶음당 최대 제거 시간 `max_remove_batch_ms`, 업데이트당 최대 제거 시간 `max_remove_tick_ms`, 전체 제거 시간 `total_remove_ms`가 기록됩니다. 실패 단계는 `s06/remove` 같은 형태로 표시됩니다. S06 이전 커밋의 S06 결과는 `SKIPPED`입니다.

S07이 포함된 커밋은 같은 빌드로 새 세션을 열고 건조(0.0)와 습윤(1.0)의 잔디 셰이더 색을 1픽셀 렌더 타깃으로 비교합니다. F로 자른 Niagara 조각이 해당 수분·팔레트를 상속하고, 월드 수분을 바꾼 뒤에도 먼저 잘린 조각이 절단 시점의 상태를 유지하는지 확인합니다. `s07.observation`에 측정값이 기록되며, 실패 단계는 `s07/dry_shader` 같은 형태로 표시됩니다. S07 이전 커밋의 S07 결과는 `SKIPPED`입니다.

S08이 포함된 커밋은 기본 Unity 설정으로 한 번 빌드한 에디터를 사용합니다. `BezierGrassTest`에서 화면 캡처 없이 F 절단 전, 직후, 밑동 제거 후의 셀별 잔디 수·밑동 수·수분·연료를 비교합니다. Niagara 절단 조각의 수분도 원본 셀과 대조합니다. 결과는 `s08.observation`에 기록되며, 실패 단계는 `s08/after_removal` 같은 형태로 표시됩니다. S08 이전 커밋의 S08 결과는 `SKIPPED`입니다.

S09가 포함된 커밋은 같은 빌드의 에디터에서 렌더러를 끄고 `BezierGrassTest`를 실행합니다. 건조 셀의 발화, 두 단계 인접 전파와 연료 소모를 확인하고, 습윤 셀과 빈 셀은 발화가 차단되는지 검사합니다. 측정값은 `s09.observation`에 기록되며, 실패 단계는 `s09/spread` 같은 형태로 표시됩니다. S09 이전 커밋의 S09 결과는 `SKIPPED`입니다.

S10이 포함된 커밋은 같은 빌드로 렌더러를 끈 `BezierGrassTest` 세션을 열어 연료 소진, 연소 종료, 재발화 차단을 확인합니다. 탄 잔디의 색은 `M_Grass3`의 머티리얼 연결과 인스턴스의 탄 상태 값으로 검사하고, 형태는 인스턴스 스케일을 비교합니다. 측정값은 `s10.observation`에 기록되며, 실패 단계는 `s10/burnt_appearance`나 `s10/reignition` 같은 형태로 표시됩니다. S10 이전 커밋의 S10 결과는 `SKIPPED`입니다.

S11이 포함된 커밋은 같은 빌드로 렌더러를 켠 `BezierGrassTest` 세션을 엽니다. 화면 캡처 없이 Niagara의 불꽃·연기·불씨 입자 수와 속도를 읽고, 연료가 줄면서 불꽃 입자 수가 감소하는지 확인합니다. 풍향을 90° 돌리거나 세기를 0으로 바꿨을 때 불꽃과 연기가 반응하는지, 연소 종료 후 파티클이 사라지고 탄 잔디와 지면 자국이 남는지도 검사합니다. 측정값은 `s11.observation`에 기록되며, 실패 단계는 `s11/particles_and_wind`나 `s11/burnout` 같은 형태로 표시됩니다. S11 이전 커밋의 S11 결과는 `SKIPPED`입니다.

S12가 포함된 커밋은 같은 빌드의 `BezierGrassTest`에서 화면 캡처 없이 F 절단을 실행합니다. 절단 후 남은 밑동을 발화시키고, 연소 중 잘린 Niagara 조각이 원본 셀의 수분·연료·발화 상태를 이어받는지 확인합니다. 같은 범위를 다시 잘랐을 때 조각이 중복 생성되지 않는지와 연소 중인 셀에 대한 중복 발화 요청이 차단되는지도 검사합니다. 측정값은 `s12.observation`에 기록되며, 실패 단계는 `s12/hot_cut`이나 `s12/repeat_cut` 같은 형태로 표시됩니다. S12 이전 커밋의 S12 결과는 `SKIPPED`입니다.

S13이 포함된 커밋은 빌드된 S12 기준 작업 트리(`7b6fa62`, 기본값 `C:/R12`)를 재사용합니다. 기준 빌드를 다른 곳에 두었다면 `-S12BaselineWorktree`에 경로를 지정합니다. 기준 빌드는 깨끗한 작업 트리여야 하며 대상과 같은 UE 설치로 빌드해야 합니다. 통합 스크립트는 대상 커밋만 한 번 빌드합니다.

S13은 화면 캡처 없이 두 빌드에서 같은 BezierGrassTest 대량 절단·화재 부하를 순차 실행해 CPU/GPU 시간을 비교합니다. 대상 빌드에서는 플레이어 이동과 실제 PCG 정리·그래프 재생성 후 절단·연소·수분 상태도 확인합니다. 최종 `result.json`의 `s13`에 비교값을 기록하며, 원본 CSV와 런타임 JSON은 실행 폴더의 `S13-Before`, `S13-After`에 보관합니다. 기준 실행에서 활성 화재 Niagara가 한 번도 관측되지 않으면 `S13-Before-Retry`에 한 번 더 기록합니다. 실패 단계는 `s13/baseline_preflight`, `s13-after/pcg_regeneration` 같은 형식입니다. PASS는 부하 및 상태 검증 결과이며, CPU/GPU 증감은 측정값으로 보고합니다. S13 이전 커밋의 S13 결과는 `SKIPPED`입니다.

결과와 로그는 기본적으로 `C:/RTPS-G/<run_id>/`에 남습니다. `result.json`의 `result`는 `PASS` 또는 `FAIL`이고, 실패한 단계는 `stage`, 상세 원인은 `message`에서 확인할 수 있습니다. 종료 코드는 각각 0과 1입니다. 에디터 세션별 기본 대기 한도는 900초이며 `-EditorTimeoutSeconds`로 조정할 수 있습니다. 실행을 마치면 작업 트리를 정리합니다.

## PCG 잔디 종류 지정

Landscape의 PCG 컴포넌트에 `RTPS.Grass.Normal`, `RTPS.Grass.Dry`, `RTPS.Grass.None` 중 하나를 Component Tags에 넣고 그래프를 다시 생성합니다. 특정 Static Mesh Spawner 출력에만 종류를 지정하려면 해당 ISM 디스크립터의 Component Tags에 값을 넣습니다. 출력 태그가 PCG 컴포넌트 태그보다 우선합니다.

GrassMap은 100cm 셀에 종류와 원본 뿌리 높이를 저장합니다. 여러 종류가 겹치면 `None`, `Normal`, `Dry` 순으로 적용하며, 선택된 종류의 가장 낮은 월드 Z를 사용합니다. `None` 태그는 장식용 인스턴스가 있어도 해당 셀의 발화를 막습니다. 태그가 없는 기존 구역은 현재 분포와 수분 0.2 기준을 사용합니다.

`Tools/Verify-RTPSPCGGrassData.py`를 에디터의 `-ExecutePythonScript`로 실행하면 BezierGrassTest의 Landscape PCG 컴포넌트에 PIE 동안 태그를 지정해 검증합니다. 새 출력 디렉터리를 `RTPS_PCG_GRASS_DATA_TEST_DIR`에 지정하고 `-RTPSGrassCutJson=<출력 디렉터리>/cuts.jsonl`을 넘기면 `S09-PCG-result.json`에 종류·높이·절단·연소 상태와 실제 재생성 결과가 기록됩니다.

### Landscape 레이어로 종류 지정

Landscape의 Target Layers에 `Grass_Normal`과 `Grass_Dry`를 추가하고 각 Layer Info의 Blend Method를 `None`으로 지정해 독립적인 가중치로 페인팅합니다. 레벨에 `RTPSGrassLandscapeData` 액터를 배치하고 Landscape와 Bake Half Extent를 설정한 뒤 **Bake Landscape Weights**를 실행하고 저장합니다. 잔디 분류용 Edit Layer에 칠했다면 Bake Edit Layer에 그 이름을 지정합니다. 이 방식으로 지형 머티리얼의 색상과 독립적인 마스크를 만들 수 있습니다.

100cm 셀 중심에서 기록한 두 가중치 중 0.5 이상인 큰 값을 사용합니다. 동률은 일반 잔디로 처리합니다. 명시적 PCG 태그가 가장 우선이며, 유효한 레이어 값이 없거나 두 값이 모두 0.5 미만이면 기존 수분 기준을 적용합니다. 레벨에 저장된 가중치는 최초 생성과 PCG 재생성에서 동일하게 사용됩니다. 페인팅 또는 베이크 영역을 바꾼 뒤 다시 베이크하고 저장합니다.

베이크 영역은 최소 X·Y를 포함하고 최대 X·Y는 제외합니다. 베이크가 겹치면 `Bake Priority`가 높은 액터의 두 가중치를 함께 사용합니다. 우선순위가 같으면 레벨의 액터 경로 순서로 결정하고, 값이 다르면 액터 쌍당 한 번 경고를 남깁니다. 최고 우선순위의 베이크가 미페인트 상태라면 기존 수분 기준으로 판정합니다. PCG 정리부터 재생성된 잔디 상태의 복원까지 해당 영역의 신규 판정을 보류합니다.

Landscape 검증을 실행하려면 위와 같은 실행에 `RTPS_VERIFY_LANDSCAPE_GRASS=1` 환경변수와 `-RTPSVerifyLandscapeGrass`를 추가합니다. 별도 검증 작업 트리에서 진행하며, 실제 Landscape 편집 레이어의 가중치와 PIE 판정, PCG 태그 우선순위, 재생성 결과를 `S09D-observation.json`에 남깁니다.

`RTPS_VERIFY_GRASS_BOUNDARIES=1`을 함께 지정하면 `S09E-observation.json`에 양수·음수 셀과 청크 경계, 겹친 베이크 선택, 미페인트·범위 밖 판정, 실제 PCG 재생성 전후를 기록합니다. 마지막으로 임시 베이크를 제거해 같은 구역에서 기존 수분 기준이 적용되는지 확인합니다. 에디터 자동화 테스트 `RTPS.Grass.Map.NeighborhoodPopulation`에서도 베이크 등록 순서를 뒤집어 판정이 같은지 확인합니다.

S09-F에서는 위 두 환경변수에 `RTPS_VERIFY_GRASS_FINAL=1`을 추가합니다. 베이크 범위를 이동해 같은 PCG 프록시에서 범위 밖에 실제 잔디가 있는 셀과 빈 셀을 구분합니다. PCG를 세 번 재생성하면서 인스턴스 수와 수분 기반 판정이 유지되는지 `S09E-observation.json`의 `cycles[].boundaries.outside_live`에서 확인합니다.

## CLI 런타임 검증

Development 실행 파일을 `-RTPSRuntimeTestDir=<디렉터리>`로 실행하면 해당 디렉터리에 `events.jsonl`을 기록하고 `command.json`을 읽습니다. 실행마다 새 디렉터리를 사용합니다. 호스트와 참가자는 서로 다른 디렉터리를 사용합니다.

```powershell
./Tools/Send-RTPSRuntimeCommand.ps1 -Directory $hostRun -Action host
./Tools/Send-RTPSRuntimeCommand.ps1 -Directory $peerRun -Action search
./Tools/Send-RTPSRuntimeCommand.ps1 -Directory $peerRun -Action select -LobbyId $lobbyId
./Tools/Send-RTPSRuntimeCommand.ps1 -Directory $peerRun -Action join -LobbyId $lobbyId
```

각 명령을 보낸 뒤 같은 요청 ID의 `command_finished`를 기다립니다. `accepted`는 게임 코드에 요청을 전달했다는 뜻입니다. 실행 결과는 `host_created`, `search_completed`, `row_selected`, `join_completed`, `map_loaded`에서 확인합니다. `host_created.lobby_id`와 동일한 `session_row_added`가 나오면 행을 선택할 수 있습니다. 양쪽 로비에서 `ready`를 보내고 호스트에 `start`를 보내면 경기를 시작합니다. 아레나 자동 시연을 쓰려면 호스트에 `-RTPSAutoQuestId=voxel_arena -RTPSAutoArenaDemo`를 추가합니다.

### Steam 호스트와 VM 통합 검증

호스트와 실행 중인 VirtualBox Windows VM에서 서로 다른 Steam 계정으로 로그인합니다. VM에는 VirtualBox Guest Additions가 필요합니다. `$archive`는 `Windows/RTPS.exe`가 들어 있는 Development 패키지의 아카이브 경로이고, `$guestPasswordFile`은 Windows 게스트 계정의 암호가 들어 있는 로컬 파일 경로입니다.

```powershell
pwsh -NoProfile -File ./Tools/Test-RTPSRuntimeSteam.ps1 -Build $archive -VmName 'RTPS Steam Guest' -GuestUser rtpstest -GuestPasswordFile $guestPasswordFile
```

스크립트가 같은 빌드로 호스트와 VM 클라이언트를 실행합니다. Steam에서 호스트의 로비 ID가 방 목록에 나타나는지 확인하고 해당 행을 선택해 참가합니다. 두 경기의 승패 및 양쪽 로비 복귀를 런타임 이벤트로 확인합니다.

기본 출력 경로는 아카이브의 `Verification/<run_id>/`입니다. `result.jsonl`에서 마지막 `test_finished`의 `status`가 `PASS`면 종료 코드 0입니다. 실패하면 종료 코드 1과 함께 `stage`, `round`, `message`가 기록됩니다. 같은 폴더에서 양쪽 런타임 이벤트와 게임 로그를 확인할 수 있습니다.

### 커밋부터 Win64 패키징과 Steam 재경기까지

로컬 Git에서 확인할 수 있는 커밋 해시를 전달합니다. 앞 절의 Steam 및 VM 준비가 필요하며, `$ue`는 UE 5.8 설치 경로입니다.

```powershell
pwsh -NoProfile -File ./Tools/Test-RTPSCommitSteam.ps1 -Commit 71b2425 -EngineRoot $ue -VmName 'RTPS Steam Guest' -GuestUser rtpstest -GuestPasswordFile $guestPasswordFile -Repeat 3
```

커밋을 별도 작업 트리에 체크아웃하고 에디터 모듈과 Win64 Development 게임을 빌드한 뒤 한 번만 쿠킹·패키징합니다. 같은 패키지로 Steam 검증을 `-Repeat` 횟수만큼 순차 실행합니다. 기본값은 1회입니다.

통합 실행은 VM에도 런타임 패키지를 한 번만 복사합니다. PDB는 호스트 아카이브에 보관하며 VM 배포에서 제외합니다. 각 회차의 로그는 별도 폴더에 기록하고, 모든 회차가 끝나거나 검증이 실패하면 VM의 배포 사본을 정리합니다. 통합 JSONL의 `guest_build_deployed`와 `guest_build_removed`로 배포와 정리를 확인할 수 있습니다.

기본 출력은 Windows 빌드 경로 길이를 줄이기 위해 `Documents/RTPS-V/<run_id>/`에 저장합니다. 사용자 프로필 경로가 길면 `-OutputDirectory`로 더 짧은 경로를 지정할 수 있습니다. 최상위 `result.jsonl`에는 `attempt_finished`마다 회차 번호, `PASS` 또는 `FAIL`, 단계, 상세 JSONL 경로가 남습니다. 한 회차가 실패해도 남은 회차를 실행합니다. 마지막 `test_finished`는 전부 통과했을 때 `PASS`와 종료 코드 0을 반환합니다. 실패가 있으면 `FAIL`과 종료 코드 1을 반환하고 첫 실패 회차와 단계를 기록합니다.

2026년 11월 28일, UE 5.8.4에서 `71b2425`를 위 명령으로 검증했습니다. 기본 경로에서 Win64 Development 패키지를 한 번 만들고, 같은 패키지로 호스트와 VirtualBox VM을 연결해 **3회 연속 `PASS`**를 기록했습니다. 화면 캡처 없이 방 검색·선택, SteamSockets 참가, 첫 경기와 재경기 후 양쪽 로비 복귀, 양쪽 Steam 세션 정상 종료를 확인했습니다. 검색 재시도는 0회였고 통합 실행 종료 코드는 0이었습니다. [검증 커밋](https://github.com/buddas-bible/RTPS/commit/71b242561071610c753ac37238f62c288e62c8bd)

UE 5.8의 Steam 검색은 후보 로비 중 상세 정보가 하나라도 누락되면 약 15초 뒤 검색 전체를 실패 처리합니다. Steam 검색을 RTPS 방으로 제한하고, 자동 검증에서는 회차 ID로 현재 방만 조회합니다. 검색이 `success:false`를 반환하면 5초 간격으로 총 네 번까지 시도합니다. 회차를 마칠 때는 양쪽에서 Steam 세션 종료 성공을 확인합니다. [검색 타임아웃 기술 사례](TECHNICAL_CASE.md#steam-로비-검색-타임아웃-해결)

이전에는 VM의 실시간 `events.jsonl`을 복사하는 동안 게임의 추가 기록이 Windows 파일 공유 충돌로 실패할 수 있었습니다. 게임은 읽기를 허용하면서 기록하고, 검증 스크립트는 읽기·쓰기 공유를 허용해 VM에서 스냅샷을 만든 뒤 그 사본을 가져오도록 수정했습니다. [기록 충돌 수정 커밋](https://github.com/buddas-bible/RTPS/commit/0e05f891cb5db7852d67978065e0cb460e71740c)
