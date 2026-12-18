#include "CoreMinimal.h"

#if WITH_DEV_AUTOMATION_TESTS

#include "Misc/AutomationTest.h"

#include "Grass/RTPSGrassState.h"

IMPLEMENT_SIMPLE_AUTOMATION_TEST(
    FRTPSGrassStateDirtyCellsTest,
    "RTPS.Grass.State.DirtyCells",
    EAutomationTestFlags::EditorContext |
    EAutomationTestFlags::EngineFilter
)

bool FRTPSGrassStateDirtyCellsTest::RunTest( const FString& Parameters )
{
    FRTPSGrassState GrassState;
    TSet<FIntPoint> DirtyCells;

    const FIntPoint A( 0, 0 );
    const FIntPoint B( 1, 0 );
    const FIntPoint C( -1, -1 );

    FRTPSGrassStateCell Cell;
    Cell.FireState = ERTPSGrassFireState::Burning;
    Cell.ScorchAmount = 1.0f;

    // 초기 상태
    GrassState.ConsumeDirtyCells( DirtyCells );

    TestEqual( TEXT( "Initial dirty count" ), DirtyCells.Num(), 0 );

    // 신규 격자 등록 및 중복 변경
    GrassState.SetCell( A, Cell );
    GrassState.SetCell( A, Cell );
    GrassState.SetCell( B, Cell );

    GrassState.ConsumeDirtyCells( DirtyCells );

    TestEqual( TEXT( "Two unique dirty cells" ), DirtyCells.Num(), 2 );
    TestTrue( TEXT( "Cell A is dirty" ), DirtyCells.Contains( A ) );
    TestTrue( TEXT( "Cell B is dirty" ), DirtyCells.Contains( B ) );

    // 변경 목록 소비 이후 초기화 확인
    GrassState.ConsumeDirtyCells( DirtyCells );

    TestEqual( TEXT( "Dirty cells are cleared" ), DirtyCells.Num(), 0 );

    // 동일한 상태 재등록
    GrassState.SetCell( A, Cell );

    GrassState.ConsumeDirtyCells( DirtyCells );

    TestEqual( TEXT( "Unchanged cell is not dirty" ), DirtyCells.Num(), 0 );

    // 연소 진행도 변경
    Cell.BurnProgress = 0.5f;

    GrassState.SetCell( A, Cell );

    GrassState.ConsumeDirtyCells( DirtyCells );

    TestEqual( TEXT( "One changed cell" ), DirtyCells.Num(), 1 );
    TestTrue( TEXT( "Changed cell A is dirty" ), DirtyCells.Contains( A ) );

    // 격자 삭제
    GrassState.RemoveCell( A );

    GrassState.ConsumeDirtyCells( DirtyCells );

    TestEqual( TEXT( "One removed cell" ), DirtyCells.Num(), 1 );
    TestTrue( TEXT( "Removed cell A is dirty" ), DirtyCells.Contains( A ) );

    // 존재하지 않는 격자 삭제
    GrassState.RemoveCell( A );

    GrassState.ConsumeDirtyCells( DirtyCells );

    TestEqual( TEXT( "Missing cell is not dirty" ), DirtyCells.Num(), 0 );

    // 음수 좌표 청크 삭제
    GrassState.SetCell( C, Cell );
    GrassState.ConsumeDirtyCells( DirtyCells );

    GrassState.RemoveChunk( FRTPSGrassGrid::CellToChunk( C ) );
    GrassState.ConsumeDirtyCells( DirtyCells );

    TestEqual( TEXT( "One cell removed by chunk" ), DirtyCells.Num(), 1 );
    TestTrue( TEXT( "Negative cell C is dirty" ), DirtyCells.Contains( C ) );

    // 전체 상태 초기화
    GrassState.SetCell( A, Cell );
    GrassState.SetCell( C, Cell );
    GrassState.ConsumeDirtyCells( DirtyCells );

    GrassState.Reset();
    GrassState.ConsumeDirtyCells( DirtyCells );

    TestEqual( TEXT( "Three cells removed by reset" ), DirtyCells.Num(), 3 );

    TestTrue( TEXT( "Reset cell A is dirty" ), DirtyCells.Contains( A ) );
    TestTrue( TEXT( "Reset cell B is dirty" ), DirtyCells.Contains( B ) );
    TestTrue( TEXT( "Reset cell C is dirty" ), DirtyCells.Contains( C ) );

    GrassState.ConsumeDirtyCells( DirtyCells );

    TestEqual( TEXT( "Final dirty count" ), DirtyCells.Num(), 0 );

    return true;
}

#endif