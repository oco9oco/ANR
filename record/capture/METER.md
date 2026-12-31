# Scope Meter 0.3.0 · Windows x64

DOOM The Dark Ages 오프라인 싱글 플레이용 진단 도구. Frame Warp, 프레임 생성, 설정 변경, 이미지 복사, 추가 GPU 제출이 없다. Vulkan 호출 관찰과 메모리 조회에 따른 CPU 비용은 남는다. 기록은 실행 폴더에만 쓴다.

## 1. DoomPascal RTX 복구 확인

1. 압축을 새 폴더에 풀고 **CheckRTX.cmd**를 실행한다. 실제 DOOMTheDarkAges.exe를 선택한다. 게임을 새로 실행하지 않고 상태만 표시한다. 게임 실행 중에도 확인할 수 있다. 복구 작업 전에 결과 화면을 보관한다.
2. 파일은 1이 존재, 0이 없음, -1이 확인 불가다. Game DLL은 게임 폴더의 vulkan-1.dll, Real DLL은 vulkan-1_real.dll이다. 파일 이름만으로 출처를 판정할 수 없다.
3. Session은 %LOCALAPPDATA% 아래 DoomPascalAlpha1 폴더의 session.json 존재 여부다. RTX channel은 oco9oco/doom-dark-ages-gtx-1080-ti의 rtx-dlss 브랜치(17ba789) 전용이다. 1은 OFF 또는 LEAN, 2는 BASELINE, 0은 현재 연결 가능한 채널 없음, -1은 확인 불가다. 채널은 같은 사용자 세션에 속하며 특정 게임 프로세스가 그 채널에 연결됐다는 증거는 아니다. 이미 실행 중인 게임은 시작 시 결정을 유지할 수 있다. 원본 DoomPascal은 이 채널을 사용하지 않는다.
4. 게임과 게임 런처를 정상 종료하고 DoomPascal의 자동 복원이 끝날 때까지 기다린다. 모두 종료한 뒤에도 session.json이 있으면 해당 포크를 설치했던 **DoomPascalRTX.exe**에서 9번 또는 --restore를 사용한다. 이것은 기록된 파일을 실제로 원복하는 작업이다. 다른 설치 또는 해시 불일치 오류가 뜨면 중단한다. 백업, session.json, DLL을 임의로 지우지 않는다. 복원 후 다시 확인한다.
5. Steam 시작 옵션과 자동 실행 CFG에 이전 LEAN 인수 r_rayTraceOpaqueUseRayQueries 0, r_irradianceVolume 0, r_raytracedReflections 0이 남았는지 확인한다. LEAN은 실행 인수로 넘긴다. 현재 값이 어디서 왔는지는 별도 확인해야 한다. 일괄로 1을 강제하지 않는다.

## 2. 같은 장면에서 비교

- 기존 Steam 시작 옵션을 보관하고 ScopeWarp와 DoomPascal을 종료한다. 첫 측정에서는 +exec low.cfg 등 자동 적용도 제외한다. Steam 시작 옵션에 실제 경로로 아래 한 줄을 넣는다.

      "C:\\ScopeMeter\\ScopeMeter.exe" %command%

- 대안으로 Steam 시작 옵션을 비운 뒤 PickMeter.cmd를 사용한다. 게임이 재시작되어 WAITING에 머물면 Steam 시작 옵션 방식을 쓴다. TestMeter.cmd는 별도의 격자이며 RT 명령 0이 정상이다. Esc로 격자와 패널을 닫은 후 게임을 실행한다.
- 1080p에서 같은 세이브와 위치, 같은 시점으로 로딩을 끝내고 10초 이상 기다린다. DLSS, 프레임 제한, VSync, 동적 해상도, 전원 상태를 고정한다. 측정 중에는 장면을 바꾸거나 메뉴를 열지 않는다.
- 게임이 활성화된 상태에서 **F9** 한 번으로 30초 자동 기록한다. 일찍 끝내려면 F9를 다시 누른다. 완료 후에만 콘솔에서 **exec low.cfg**를 실행한다. 콘솔을 닫고 같은 위치에서 안정된 후 F9로 한 번 더 기록한다. 가능하면 게임을 재시작하고 첫 조건을 반복한다. 첫 조건으로 돌아왔는지는 설정값을 확인한다.
- 실행 파일 옆의 Meter-날짜-시간.csv를 순서대로 비교한다. 파일에는 경로, 입력 내용, 화면, 채널 식별자가 없다. 끝나면 게임과 패널을 닫고 Steam 시작 옵션을 복구한다.

## 3. 수치 해석

- interval_ms는 성공 또는 SUBOPTIMAL인 단일 스왑체인 Present 호출 시작 간격이다. 실제 표시 시간이나 한 프레임의 GPU 실행 시간과 다르다. valid=1만 패널 통계에 포함한다. reason은 0 정상, 1 첫 행, 2 백그라운드, 3 스왑체인 변경, 4 간격 0 이하 또는 500ms 초과, 5 누락이다. 큰 멈춤은 CSV에서 따로 확인한다. ring_lost는 공유 버퍼 초과분이다. 서로 다른 해상도를 섞지 않는다.
- present_cpu_ms, acquire_cpu_ms는 CPU의 API 호출 시간이다. acquire는 같은 스왑체인의 직전 성공 호출로 프레임과 일대일 대응하지 않을 수 있다. present_mode는 생성 시 Vulkan 열거값이다.
- local_mib, budget_mib, nonlocal_mib, capacity_mib는 지원 장치에서 VK_EXT_memory_budget으로 집계한 로컬 할당 추정량, 가변 예산, 비로컬 할당 추정량, 로컬 힙 크기다. 실제 퇴거 횟수나 페이지 폴트 수치가 아니다. 예산 초과와 동시에 느려지는지 비교한다. heap_sample_us가 같으면 같은 표본이다. query_us는 해당 조회 비용이다.
- NVML은 단일 NVIDIA GPU에서 지원되는 항목만 기록한다. gpu_pct, mem_busy_pct는 장치 전체 사용 시간 비율이고 메모리 용량 점유율과 다르다. graphics_mhz, temp_c, watts, clock_flags는 클럭, 온도, 전력, 클럭 제한 사유 비트다. process_cpu_cores는 게임의 CPU 시간 합을 경과 시간으로 나눈 코어 수다. 한 스레드 병목을 단정할 수 없다. sensor_us가 같은 행은 같은 표본이다. 두 센서는 약 0.5초 간격이며 빈 칸은 미지원 또는 조회 실패다.
- trace_calls, indirect_calls, as_items는 연속 Present 사이에 장치에서 기록한 KHR 광선 추적 명령과 가속 구조 빌드 항목 수다. 재사용한 커맨드 버퍼, 인라인 Ray Query, 실제 GPU 실행, 각 패스 소요 시간은 알 수 없다. 0만으로 RT가 꺼졌다고 판정하지 않는다. local_loader는 게임과 같은 폴더에서 로드된 vulkan-1.dll 여부다. session_file과 rtx_channel은 측정 도중에도 갱신한다. game_dll, real_dll은 시작 전 점검 결과다.
