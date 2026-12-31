# Vulkan SR Scope 0.1 · Windows x64

DOOM The Dark Ages Revelations의 SR 입력 확인을 위한 실험용 OptiScaler custom DLSS provider와 별도 Win32 뷰어다. 실제 DLC 및 드라이버 호환성은 확인 중이다. 프레임 생성이나 게임 파일 패치는 하지 않는다.

## 빌드와 설치

1. 포크 전체를 ZIP으로 받아 압축을 푼다. Visual Studio 2022의 Desktop development with C++ 및 Windows SDK, LunarG Vulkan SDK가 필요하다.
2. 이 폴더에서 `scope_build.cmd demo`를 실행하면 테스트 후 합성 장면이 열린다. 전체 빌드는 `scope_build.cmd`로 한다. NVIDIA/DLSS의 고정 커밋에서 헤더 세 개를 obj로 내려받는다. ANR의 record/sr_roles.h를 함께 사용한다.
3. 게임을 종료하고 OptiScaler 설정을 백업한다. Vulkan custom DLSS provider를 지원하는 [OptiScaler](https://github.com/optiscaler/OptiScaler)를 해당 프로젝트의 [게임별 지침](https://github.com/optiscaler/OptiScaler/wiki/Doom-The-Dark-Ages)에 따라 설치한다. 오프라인 싱글 플레이에서만 사용한다.
4. OptiScaler의 custom 폴더 아래 `sr-scope/dlss/`를 새로 만들고 `out/scope_vk.dll`만 복사한다. 예시 경로는 `OptiScaler/custom/sr-scope/dlss/scope_vk.dll`이다. 게임의 nvngx 파일은 교체하지 않는다.
5. `out/Scope.exe`를 먼저 실행한다. 게임은 테두리 없는 창 모드, DLSS SR 켬, FG와 동적 해상도 끔으로 시작한다. 일시정지 메뉴에서 Insert로 OptiScaler를 열어 Vulkan 업스케일러를 sr-scope로 선택한다. 네이티브 NVIDIA DLSS가 정상 작동하는 상태에서 시도한다. 설정 저장 전 화면과 성능을 확인한다.
6. STREAMING, 해상도, VK 포맷 3개 및 # 번호 증가를 확인한다. 원복은 기존 업스케일러 재선택 후 게임을 종료하고 sr-scope 폴더를 제거한다. 시작 실패 시 게임을 종료한 상태에서 해당 폴더 제거 후 백업 설정을 복구한다.

## 화면과 조작

| 단축키 | 동작 |
|---|---|
| 0 / 1~4 | 4분할 / 한 패널 확대 |
| Space | 뷰어 정지 및 재개 |
| D | 역방향 깊이 표시 전환 |
| + / - | 동적 영역 판정 임계값 조절 |
| [ / ] | 색상 표시 게인 조절 |

- Original은 업스케일링 전 색상을 보기 쉽게 톤 매핑한다. 최종 HUD 화면과 차이가 있다.
- Depth는 비선형 깊이를 로그로 강조한다. 실제 거리 단위가 아니다.
- Motion의 빨강과 초록은 각각 X, Y 성분이고 파랑은 크기다. NGX MV.Scale을 곱한 값의 단위와 방향은 게임에서 확인해야 한다.
- Dynamic은 화면 좌표의 이차식과 깊이 항으로 배경 흐름을 추정하고 잔차가 큰 곳을 주황색으로 표시한다. 카메라 행렬이나 적 ID가 없으므로 무기, 파티클, 화면 전환, 큰 회전에도 반응할 수 있다. Active는 축소된 표본 중 잔차 비율이다.

## 재현과 실패 진단

먼저 고정 시점에서 배경을 확인하고 천천히 좌우 회전한다. 그다음 같은 위치에서 움직이는 적과 무기를 비교한다. 720p와 1080p에서 상단 상태 및 캡처를 따로 기록한다. #은 진단 표본 번호이며 게임 FPS가 아니다.

| 상태 | 확인할 내용 |
|---|---|
| WAITING | 같은 Windows 세션, provider 경로, OptiScaler 로그의 Vulkan SR 선택 여부 |
| PROVIDER READY | Init은 성공했으나 Evaluate 호출 여부 확인 필요 |
| NO INPUT | Color, Depth, MotionVectors 이미지 뷰 및 유효 사각형 확인 실패 |
| GPU INIT FAILED | 컴퓨트 파이프라인, 호스트 가시·일관 메모리, Vulkan 드라이버 점검 |
| GPU PENDING / STALE | 이벤트 도달 여부, 게임 일시정지, 커맨드 버퍼 제출 여부 |
| DLSS FORWARD FAILED | 이미 로드된 NVIDIA _nvngx.dll 및 기본 DLSS 상태 확인 |
| FEATURE RELEASED | 해상도 변경 또는 업스케일러 해제 후 다음 세션 대기 |

## 구현 범위

- D3D12 recorder와 별도인 Vulkan SR 전용 실시간 모듈이다. 기본 NGX 런타임으로 전달하며 최초 SR 핸들 하나를 관찰한다. 단일 장치, 단일 게임 세션을 가정한다.
- 입력은 단일 레이어 2D 샘플 가능 이미지 및 SHADER_READ_ONLY_OPTIMAL 레이아웃을 가정한다. 실제 레이아웃 정보는 NGX 이미지 구조체에 없다. 다른 레이아웃이나 다중 샘플 입력은 지원하지 않는다. 화면 이상 또는 불안정 시 즉시 원복한다.
- 384×216 표본을 약 30Hz 상한으로 공유한다. 4개 호스트 일관 메모리 슬롯과 GPU 이벤트를 사용한다. 호스트는 완료된 슬롯만 읽는다. 명령 버퍼 재사용 없이 순차 제출하며 기능 해제 전 GPU 작업이 완료된 환경을 가정한다.
- 공유 메모리는 같은 Windows 세션의 로컬 프로세스에서 접근할 수 있다. 디스크 녹화와 네트워크 전송은 없다. 게임을 종료하면 DLL이 잡은 매핑도 해제된다. 한 번에 뷰어 하나만 사용한다.
- 독립 테스트는 C++17로 scope_test.cpp를 컴파일해 실행한다. 합성 결과만으로 게임 호환성을 판단하지 않는다.
