# Fabled Mercenaries — Claude 작업 가이드

UE 5.9 C++ 프로젝트(2026-12-17에 5.8에서 올림). 1인 개발(프로그래머), 병목은 아트.

## 세션 시작 시 반드시

1. **`docs/STATUS.md`를 먼저 읽는다.** "지금 어디까지 했고 다음에 뭐 할지"의 단일 참조다.
   특히 §3(다음 할 일)과 §5(환경/함정)는 작업 전에 확인할 것.
2. 작업을 끝내면 STATUS.md를 갱신한다. **코드에서 확인한 것**과 **플레이해 봐야 아는 것**을 구분해 적는다(⚠️ 표시).
   최종 갱신 날짜도 바꾼다.

## 경로

- ⚠️ **프로젝트 루트는 PC마다 다르다. 경로를 여기서 베끼지 말고 현재 작업 폴더를 쓸 것.**
  - PC A: `D:\MMO\Client` — 옆에 `MMO/Server`, `MMO/SimTesst` 사본이 **있다**
  - PC B: `C:\Dev\FabledMercenaries` — Server/SimTesst 사본이 **없다**
  - 둘 다 같은 저장소다. 한글 경로는 UE 빌드를 깨므로 피한다.
- 엔진(5.9): PC A는 `C:\Users\CODE16\Epic Games\UE_5.9` (Program Files가 아니다). PC B는 설치 위치 미확인 —
  모르면 `HKCU\Software\Epic Games\Unreal Engine\Builds` 또는 Epic 런처에서 확인.
- Sim 코어 정본: `Source/FabledMercenaries/Sim/` (엔진 비의존 순수 C++ — `UWorld`/`AActor` 넣지 말 것)
- 서버 사본(`MMO/Server/GameServer/Sim/`)·SimTesst는 **체크아웃에 없을 수 있다** — 없으면 §STATUS 2의 동기화 표만 갱신하고 넘어간다.
- 설계 문서: `docs/` (`combat_class_design.md`, `prototype_phase_p0_design.md`, `server_technical_design_v2.md`, `art_pipeline.md`)

## 코드 지도 (2026-11-28 훑음, 게임 코드 ~9k줄)

### 계층과 데이터 흐름

```
입력 ─▶ AFabledMercenariesPlayerController ─▶ AFMSimManager ─▶ CombatSim (Sim/, 순수 C++)
                                                  ▲   │ Sim.Tick → DrainSimEvents → CheckCombatResolution
                                                  │   ▼
UI 위젯(WBP_*, UFM*Widget) ◀─ 델리게이트 ──── AFMUnit::UpdateFromSim (표시 전용)
UFMGameInstance(MetaPlayer: 로스터·인벤·장비) ◀▶ 전투 시작/종료 시 SimManager가 주고받음
```

- **Sim이 위치·상태의 권위.** 액터는 매 틱 `UpdateFromSim(위치, 방향, EUnitAnim, dt)` 한 통로로만 갱신. 액터 쪽에서 위치를 바꾸는 코드를 만들지 말 것.
- 좌표: Sim `pos.x/y` = UE 월드 X/Y. Z는 Sim이 모르고 `AFMSimManager::GroundZAt` (트레이스)로 붙인다.
- Sim 콜백(`OnDamaged`/`OnDeath`/…)은 **즉시 처리하지 않고** `FSimEvent` 큐에 쌓았다가 `DrainSimEvents()`에서 액터·팝업·로그로 흘린다(Sim Tick 도중 액터를 건드리지 않기 위함).
- 지휘관 id: 1=플레이어 용병, 2=`ENEMY_COMMANDER_ID`, 3=`AVATAR_COMMANDER_ID`(탐험 아바타, 게이지 무한).
- 결정성: Sim은 `Rand01`(xorshift 고정 시드), 순회가 순서에 영향을 주는 곳은 id 순 정렬. 서버와 같은 결과를 내야 하므로 `unordered_map` 순회 순서에 기대는 로직 금지.

### Sim/ (엔진 비의존 — UE 헤더·타입 금지)

| 파일 | 내용 |
|---|---|
| `CombatSim.h/.cpp` | 허브. `AddUnit`/`IssueCommand`/`Tick`/`ResolveHit`/투사체/범위피해/밀어내기/내비 연동. 튜닝 상수는 헤더의 `static constexpr`. `Tick` 순서: 게이지·쿨·스턴·턴 충전 → Brain 결정 → 명령 수행 → 투사체 → 밀어내기 |
| `Unit.h` | 유닛 단일 타입(스탯+수행상태+내비+턴테이블). `GetActionState()`가 애님 상태 파생 |
| `Command.h` / `Commander.h` | 명령 구조체(`CommandType`), 지휘관 게이지·코스트 |
| `Class.h` | 클래스별 스탯 표(`GetClassStats`)와 기본 스킬(`GetClassSkills`) — 수치 튜닝은 여기 |
| `Skill.h` | `SkillType`, `Make*` 팩토리 |
| `Item.h` | `ItemType`, `GetItemDef`, 장비 보너스 |
| `AIBrain.h/.cpp` | Chase/Kite/Mage/Healer/Tank/Guard Brain. `brain==null` = 사람이 조종 |
| `NavGrid.h/.cpp` | 장애물 격자 + A* + 시야 + 직렬화(서버 공유용) |

`Meta/Player.h` — `MetaPlayer`/`Mercenary`/`ItemStack`. Sim 밖의 영속 데이터(역시 순수 C++).

**`Sim/Tests/`** — Sim 단독 테스트. **전투 규칙을 고치면 에디터 왕복 전에 여기부터 돌릴 것:**
`.\Source\FabledMercenaries\Sim\Tests\RunSimTests.ps1 -W4` (종료 코드 0 = 통과).
⚠️ 테스트 코드는 반드시 `#ifdef FM_SIM_STANDALONE_TEST` 안에 — UBT가 모듈의 모든 `.cpp`를 가져가므로
UE 빌드에서는 빈 파일이어야 한다. 자세한 건 STATUS §5 "Sim (순수 C++)".

### UE 레이어

| 클래스 | 파일 | 비고 |
|---|---|---|
| `AFMSimManager` | `FMSimManager.h/.cpp` (1.4k줄, 가장 큼) | Sim 소유, 유닛 스폰, 선택/명령 API, 인카운터 흐름(`RequestEncounter`→페이드→`OnEncounterFadedOut`→`StartEncounter`→`EndEncounter`), NavGrid 베이크, 디버그 드로우(HP바·링) |
| `AFabledMercenariesPlayerController` | `FabledMercenariesPlayerController.h/.cpp` | 입력 전부. `BP_TopDownController`의 부모(abstract). 원형 메뉴 명령(`EnterMoveMode`/`CmdDefend`/`ChooseSkill`…) |
| `AFM_CameraPawn` | `Core/FM_CameraPawn.*` | 카메라 + 턴 연출(`TryExpandToInclude`/`AbortExpand`). BP 서브클래스 없음 |
| `AFM_CommanderAvatar` | `Core/FM_CommanderAvatar.*` | 탐험 아바타 |
| `AFMUnit` | `FMUnit.*` → `BP_Unit` | 표시 액터. 애님·몬타주·사망/래그돌·무기 외형·외곽선. `BP_On*` 이벤트로 BP 확장 |
| `UFMGameInstance` | `FMGameInstance.*` | `MetaPlayer` 소유. 로스터·인벤토리 BP API |
| `UFMChatSubsystem` | `FMChatSubsystem.*` | 채팅/전투로그 버스(GameInstanceSubsystem) + 말하는 주체 등록부(이름→액터, 말풍선이 쓴다) |
| `AFMNpc` | `FMNpc.*` → `BP_Npc` | 대화 NPC. Sim 밖(싸우지 않음). 다가가면 인사, 클릭하면 다음 대사 |
| 인카운터 데이터 | `FMEncounter.h` | `EFMClass`, `FFMUnitSpawn`, `FFMEncounterDef`(DataTable 행) |
| 맵 액터 | `FMEncounterSymbol`, `FMWorldMapNode`, `FMRestNode` | 배회 심볼 / 월드맵 노드 / 휴식 |
| 위젯 C++ 부모 | `FM*Widget.*` | 각각 `Content/UI/WBP_*`의 부모. 레이아웃은 BP, 로직은 C++ |

- `Variant_Strategy/`, `Variant_TwinStick/` — **UE 템플릿 잔재.** 게임 코드에서 참조 없음. 건드리지 말 것.
- `FabledMercenariesCharacter.*` — 템플릿 캐릭터(`BP_TopDownCharacter`의 부모로 추정). 컨트롤러가 include만 한다. 실제 유닛은 `AFMUnit`.
- 빈 폴더: `Data/`, `System/`, `Unit/Component/`.

### 주요 에셋

- 맵: 시작 `Lvl_World`(GameDefaultMap), 에디터 시작 `Lvl_TopDown`, 마을 `World/Lvl_WorldVillage`
- `TopDown/Blueprints/`: `BP_TopDownGameMode`, `BP_TopDownController`, `BP_Unit`, `BP_TopDownCharacter`
- `Characters/Mannequins/Anims/ABP_Unit`, `.../Death/MM_Death_*`, `FX/M_PP_CommandReadyOutline`, `Data/DT_WeaponVisuals`
- `UI/WBP_*` 16종 (RadialMenu, SkillList/Row, ItemList/Row, CharPanel, InvPanel, Chat, SpeechBubble, DamagePopup, Minimap, WorldHUD …)

### 새 기능 붙일 때의 경로

- **전투 규칙/수치** → `Sim/`만 고친다. 결과를 화면에 보이려면 `CombatSim`에 콜백 추가 → `BindSimCallbacks`에서 `FSimEvent` 적재 → `DrainSimEvents`에서 `AFMUnit::Notify*` / 델리게이트.
- **새 명령** → `CommandType` 추가 → `CombatSim::Tick` 수행 switch → `AFMSimManager::Issue*Selected` → 컨트롤러 `Cmd*` (BlueprintCallable) → `WBP_RadialMenu` 버튼 배선(에디터).
- **UI** → C++ 부모 위젯에 `BindWidget`/BlueprintCallable로 로직, BP는 배치만.
- Sim을 바꾸면 STATUS §2 "Client → Server 미반영 목록"에 추가할 것.

## 빌드

VS "빌드" 금지(MSB4018). UBT 직접 — **`-Project`는 현재 작업 폴더의 `.uproject`로** (루트가 PC마다 다르다):

```powershell
& "<엔진>\Engine\Build\BatchFiles\Build.bat" --% FabledMercenariesEditor Win64 Development -Project="<체크아웃>\FabledMercenaries.uproject" -WaitMutex
# PC A 예: & "C:\Users\CODE16\Epic Games\UE_5.9\Engine\Build\BatchFiles\Build.bat" --% FabledMercenariesEditor Win64 Development -Project="D:\MMO\Client\FabledMercenaries.uproject" -WaitMutex
```
사용자 터미널은 홈 폴더에서 시작하므로 `$PWD`를 쓰지 말고 절대경로를 박을 것.

- **에디터가 켜져 있으면 풀 빌드가 막힌다**("Unable to build while Live Coding is active"). 헤더(UFUNCTION/UPROPERTY/멤버/시그니처) 변경 → 에디터 닫고 풀 빌드. .cpp만이면 Live Coding(Ctrl+Alt+F11).
- 빌드 반영 확인: `Binaries/Win64/UnrealEditor-FabledMercenaries.dll` 수정 시각 vs 소스 수정 시각.
- 프로젝트 파일 재생성: `Build.bat -projectfiles -project="$PWD\FabledMercenaries.uproject"`
- 편집기는 Rider.

## 규칙 / 함정 요약 (자세한 건 STATUS §5)

- 소스는 한글 주석 사용 — `/utf-8` 필수. 파일 인코딩 바꾸지 말 것.
- 에디터 로그(`Saved/Logs/FabledMercenaries.log`) 시각은 **UTC**(KST−9).
- `ABP_Unit`의 `DefaultSlot`은 **전신 슬롯**이다(2026-11-28 MCP 실측). "상체 전용"이라던 옛 기록은 오진이었고 2026-12-03에 문서·주석 모두 정정했다. 사망은 현재 `AnimationSingleNode`로 그래프를 우회하는데, 그 길을 고른 이유가 오진이었을 뿐 동작은 맞으므로 그대로 둔다.
- 애님 BP는 MCP `read_graph_dsl`이 빈 값 → `list_graphs` → `find_nodes` → `get_node_infos`로 읽는다.
- BP는 자동저장 안 됨. `.uasset`은 바이너리라 Claude가 직접 못 고친다 → 에디터 작업은 사용자에게 단계로 안내하거나 unreal-mcp(`http://127.0.0.1:8000/mcp`, 에디터 켜져 있어야 연결됨) 사용.
  - MCP 서버 자동 시작: `Config/DefaultEditorPerProjectUserSettings.ini`의 `bAutoStartServer=True`(플러그인 기본값은 꺼짐). 안 뜨면 에디터 콘솔 `ModelContextProtocol.StartServer`.
  - 도구는 `list_toolsets` → `describe_toolset` → `call_tool` 순으로 찾아 쓴다. 에디터보다 세션을 먼저 켜면 연결 실패 → 세션에서 재연결.
- 생성 파일(`*.sln`, `*.slnx`, `.idea/`, `*.DotSettings.user`)의 변경은 커밋 대상이 아니다(사용자가 원할 때만).
