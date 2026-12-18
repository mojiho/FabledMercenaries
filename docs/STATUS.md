# Fabled Mercenaries — 진행 현황 & 다음 할 일 (STATUS)

> 단일 "지금 어디까지 했고 다음에 뭐 할지" 참조. 최종 갱신: **2026-12-18**.
> 관련 문서: 전투/클래스 설계 `combat_class_design.md`, P0 프로토타입 설계 `prototype_phase_p0_design.md`, 서버 설계 `server_technical_design_v2.md`, **아트 파이프라인 `art_pipeline.md`**.
>
> 제약 메모: 1인 **프로그래머** — 코드/개발 시간 충분, **병목은 아트(특히 3D 모델링)**. 전략은 `art_pipeline.md` 참조(베이스 에셋+Mixamo+툰 셰이더+모듈러로 우회).
>
> ⚠️ **이 문서를 갱신할 때**: 코드에서 확인한 것과 "돌려봐야 아는 것"을 구분해 적을 것.
> 2026-09-08판은 2개월 반 방치돼 "적 클릭 공격 붙이는 중"이라고 거짓말을 하고 있었다.

---

## 0. 한 줄 요약

P0 싱글 프로토타입이 **"탐험 → 조우 → 전투 → 복귀"의 한 바퀴가 도는 상태**까지 왔다.
엔진 비의존 전투 Sim 코어 + UE 와이어링 + **장애물 내비게이션(A*)** + **턴테이블 전투** +
인카운터 연출 + 월드맵/탐험맵 전환 + 인벤토리·장비·캐릭터창 + 채팅·말풍선·데미지 팝업까지 동작.

**지금 작업 중**: NPC 대화(C++ 끝 — `BP_Npc` 만들어 배치하는 에디터 작업만 남음) · 전투 연출.
**일부러 안 하는 것**: 적 전용 Brain(§4) — 설계한 전투 규칙이 다듬어졌다고 판단될 때부터 만든다(사용자 결정 12-04).
**최근에 끝낸 것**: 접촉 교전 규칙 §7(12-04, 전사·탱커 밀치기/반격 + 암살자 회피 후 대기·백스탭 + **기습 대응**(정면 즉시 / 후면은 한 대 맞고) + **제자리 자동 반격** — Sim 테스트 46개 통과 · 기습·제자리는 플레이 확인 완료, 나머지는 ⚠️ 대기) ·
점프 공중 조종 제거(턱 넘기는 유지) + 점프/낙하 동작 전환 수정(12-03, 플레이 확인 완료) ·
입력 모드 소유권 정리(12-02~03, ⚠️ 모달 경로 미검증) · 사망 연출(래그돌 — 플레이 확인 완료) · 턴 카메라 연출(구현 완료, 플레이 확인 대기).

---

## 0.5 ✅ UE 클라이언트 현황 (2026-11-26 기준, 코드에서 확인)

> ⚠️ **체크아웃이 PC마다 다르다.** 경로를 문서에서 베끼지 말고 **지금 작업 중인 폴더를 쓸 것.**
> - 작업 PC A: `D:\MMO\Client` — 여기엔 `MMO/Server`, `MMO/SimTesst` 사본이 같이 있다(§2 동기화 표는 이 PC 기준).
> - 작업 PC B: `C:\Dev\FabledMercenaries` (2026-11-28 확인) — D: 드라이브가 없고 Server/SimTesst 사본도 없다.
> - 둘 다 한글 경로를 피한 자리다(한글 경로가 UE 빌드를 깬다).
>
> 빌드는 **VS "빌드" 금지**(MSB4018) → **`Build.bat`(UBT)** 또는 Rider.

### 핵심 아키텍처

| 클래스 | 역할 |
|---|---|
| **`AFMSimManager`** (AActor) | `CombatSim Sim` 1개 소유. 모든 것의 허브 — Tick에서 `Sim.Tick()` → 액터 갱신 → 이벤트 소진 → 승패 검사. 유닛은 **Sim이 위치 권위**, 액터는 표시자. |
| **`AFabledMercenariesPlayerController`** (`UCLASS(abstract)`, `BP_TopDownController` 상속) | 입력 전부. `PlayerTick`에서 카메라 추적·턴 연출·드래그 이동 처리. |
| **`AFM_CameraPawn`** (APawn) | SpringArm 쿼터뷰. DefaultPawn. 줌/궤도/WASD/QE + **턴 연출 줌아웃**. |
| **`AFM_CommanderAvatar`** | 탐험 아바타(지휘관). 전투 밖 상시 존재. |
| **`AFMUnit`** (`BP_Unit`) | 유닛 표시 액터. `UpdateFromSim(위치, 방향, 애님상태, dt)` 한 통로로만 갱신. 명령 가능 외곽선(`SetCommandReady`). |
| **`UFMGameInstance`** | 전투 밖 데이터(용병 로스터·인벤토리·장비) 소유 — 레벨을 넘어가도 살아남게. |
| **`UFMChatSubsystem`** | 채팅/로그 버스. 전투 줄기·시스템 줄기 분리. 채팅창·말풍선이 구독. + **말하는 주체 등록부**(이름 → 액터, 말풍선이 머리 위를 찾는 길). |
| **`AFMNpc`** (`FMNpc.*`) | 레벨에 놓는 대화 상대. Sim 밖 — 싸우지 않고 말풍선·채팅에만 등장. 다가가면 인사, 클릭하면 다음 대사. |

### 완료된 시스템

**조작**
- **선택**: 좌클릭=유닛 선택(`FindUnitNear`), 우클릭=해제. 링 표시는 `HasSelectedUnit`(+메뉴 열림/타겟팅 상태).
- **이동**: 원형 메뉴 → 이동모드(커서 고스트 + 지형 따라가는 네비선). `MoveSelectedTo`/`MoveSelectedAlong`.
- **예약 이동**: Ctrl+클릭으로 경유지 누적 → Ctrl 없이 실행.
- **드래그 도착방향**: 이동 확정 클릭을 누른 채 드래그 → 도착 시 그 방향을 봄. (예약은 마지막 도착지만)
- **카메라**: 휠=줌, 우클릭 드래그=궤도, WASD=패닝, Q/E=회전. 월드맵 드래그 이동(누르고 있으면 목적지 추적).
- **점프**: 탐험 아바타만(우클릭). 턱 높이(`MaxStepUpHeight`) 넘는 곳은 걸어 못 오름 → 점프. 버퍼 입력 있음(공중에서 누르면 착지 순간에 나간다).
  **공중 조종이 없다**(`DriveAvatarInAir`, 2026-12-03) — 체공 중엔 Sim의 이동 계산을 버리고
  **뛰어오른 순간의 방향·속도로만** 날아간다. ✅ 플레이 확인 완료(12-03, 턱 넘기·낙폭 점프 포함).
  - 서서 뛰면 제자리에 떴다 내려온다(= "발이 땅에 닿아야 이동"), 달려가다 뛰면 그 방향으로 나아가 **턱을 넘는다.**
  - 🔴 **속도는 착지할 때까지 줄이지 않는다.** 처음엔 '목적지까지 남은 거리'로 잘랐는데, 턱에서 뛰어내리면
    체공이 길어 그 거리를 금방 소진하고 **공중에서 뚝 멈춘 뒤 수직으로 떨어졌다**(12-03 플레이에서 잡음).
    지나쳐 날아가도 Sim이 지나가는 길에 이동 명령을 완료 처리하므로 착지 후 되돌아오지 않는다.
  - 같은 이유로 애님도 둘로 갈린다: 점프 동작은 체공 시간(`JumpAnimEnd`)에 맞춰져 있으므로,
    턱에서 뛰어내려 그보다 오래 떠 있으면 **낙하 루프로 넘긴다** — 안 넘기면 공중에서 대기/달리기 자세가 된다.
  - 체공 중 클릭은 **궤적을 바꾸지 않고 착지 뒤부터** 듣는다. 명령은 지우지 않으므로 착지하면 그 목적지로 이어서 간다.
  - 방향은 '실제로 움직인 양'이 아니라 **'가려던 방향'**(현재 웨이포인트 쪽)에서 뽑는다 — 턱에 막혀
    제자리에서 비비는 중에 뛰는 게 바로 턱 넘기 상황인데 그때 실제 이동량은 0이다.
  - `Tick`에서 **`DriveAvatarInAir` → `BlockAvatarAtLedges`** 순서가 중요하다. 턱 판정이 발 높이(`GetFootZ`)
    기준이라, 공중 궤적을 먼저 깔아야 떠오른 높이만큼 높은 턱에 들어갈 수 있다.
  - 건드리는 건 **점프(`IsJumping`)뿐이고 낙하는 아니다.** 작은 턱에서 걸어 나가는 것까지 멈추면
    울퉁불퉁한 지형을 달릴 때 한두 프레임씩 끊긴다(`FallAnimDelay`가 있는 이유와 같은 문제).
  - `moveProgDist`/`moveStuckTimer`는 되돌린다 — 안 하면 제자리 점프의 체공 시간이 '못 나아간 시간'으로
    쌓여서 점프를 연달아 누르면 Sim이 `STUCK_GIVEUP`으로 이동 명령을 버린다.

**전투**
- **턴테이블** — `Unit.turnGauge/turnMax/turnRate`, `TurnReady()`. 가득 차면 명령 1회분. **행동 중에도 찬다**(끼어들기가 전투 설계의 핵심). 아바타는 탐험 중 `turnMax=0`(제한 없음).
- **명령 가능 외곽선** — `M_PP_CommandReadyOutline` 포스트 프로세스를 **카메라에 직접** 건다(레벨마다 볼륨 놓지 않음). 턴이 찬 아군만 빛난다.
- **턴 카메라 연출** — 턴이 찬 아군이 화면 밖이면 붐을 벌려 담고 잠시 머문 뒤 돌아온다. 조작하면 즉시 포기(`AbortExpand`). ⚠️ **구현 완료·빌드 확인 완료, 플레이 확인 미완.**
- **원형 커맨드 링**(`WBP_RadialMenu`) — 이동/방어/정신집중/정지/스킬/아이템. C++(`EnterMoveMode`/`CmdDefend`/`CmdFocus`/`CmdStop`/`ChooseSkill`/`ActivateItem`)과 위젯은 전부 있다. ⚠️ **스킬·아이템 버튼의 BP 배선은 코드에서 확인 불가** — 2026-09-08판에 "배선 남음"으로 적혀 있었으니 눌러서 확인할 것.
- **스킬** — `WBP_SkillList` + `WBP_SkillRow`. MP·쿨다운 게이팅, 대상 모드(유닛/지점), 진영 필터. 지점 스킬은 바닥 마법진 + 조준 원 + 폭발 표시.
- **아이템** — `WBP_ItemList`/`WBP_ItemRow`. 소모품 즉시 사용, 장비 착용.
- **데미지 팝업**(`WBP_DamagePopup`) — `OnUnitHitDisplay` 구독. 숫자/방어 텍스트, 크리는 크게, 아군/적 구분.
- **사망 연출**(2026-11-26) — `AFMUnit::NotifyDeath` → `PlayDeathPose` → 끝나면 래그돌. ✅ 플레이 확인 완료.
  애님 그래프를 **통째로 우회**한다(`SetAnimationMode(AnimationSingleNode)` + `PlayAnimation`) — 이유는 §5 "애님 슬롯" 함정 참조.
  쓰러지는 동작이 선 자세로 끝나므로 그 뒤를 물리에 넘긴다(`bRagdollOnDeath`, 기본 켜짐).
  전투 시작부터 시체인 용병(`PlayEntrance`)도 같은 경로로 처리 — 곧바로 물리.
  충돌은 엔진 `Ragdoll` 프로파일: `Visibility`를 무시하므로 **바닥 높이 측정·장애물 판정·클릭(전부 `ECC_Visibility`)에 시체가 안 걸린다.** 바닥(WorldStatic)에만 떨어진다.
  ⚠️ Mesh가 루트라 물리가 켜지면 위치를 물리가 쥔다 → `UpdateFromSim`이 중간에 빠진다(페이드 처리 **뒤**에서. 앞에서 빠지면 시체가 영영 안 보인다).
  ⚠️ **되살린 용병 경로(`EndRagdoll`)는 아직 안 타 봤다.** 부활시킨 용병이 시체처럼 끌려다니면 호출 지점이 틀린 것.
- **승패 처리** — 적 전멸=승리, 아군 전멸=패배. `OnCombatEnded` → 결과 창 확인 → 월드맵 복귀(결과 창을 지정 안 했으면 `ReturnDelay` 뒤 자동). 보상·결과 창은 §3 9번.

**인카운터 / 맵**
- **조우 연출** — 심볼 접촉 → 암전 → 전투 배치 → 밝아지며 양 진영이 맵 끝에서 달려 들어옴(유닛마다 출발 시각 어긋남). 연출 중 조작 차단.
- **배회 심볼**(`AFMEncounterSymbol`) — 탐험맵을 돌아다니다 아바타에 닿으면 전투.
- **진형 배치** — `FFMEncounterDef`(DataTable 행 가능): 적 편성 + 양 진영 간격. 아군은 GameInstance 로스터로 치른다.
- **휴식**(`AFMRestNode`) — 월드맵에서만 용병 부활·회복.
- **월드맵**(`AFMWorldMapNode`, `WBP_WorldHUD`, `WBP_Minimap`) — 노드 이동, 전투 후 복귀 지점 복원.

**내비게이션 (신규 — 10월 이후)**
- **`NavGrid`** — `AFMSimManager`가 `BeginPlay`에서 레벨을 훑어 "못 서는 칸" 격자를 굽고 Sim에 포인터로 넘긴다(`CombatSim::SetNavGrid`). 에디터에서 `BakeNavGrid` 버튼으로 재베이크.
  - 벽·건물 + 절벽/턱(높이차)까지 막는다. 에이전트 반경만큼 부풀려 벽에 몸이 박히지 않게.
  - **서버는 같은 격자를 파일로 읽으면 된다**(`NavGrid::Deserialize`) — 설계상 이미 분리돼 있다.
- **A* 경로 + 재탐색** — 추격 중 `REPATH_INTERVAL`(0.4s) 주기로 다시 탐색. 매 틱 A*는 너무 비쌈.
- **시야/거점**(`HasLineOfSight`, `FindVantagePoint`) — 원거리 유닛이 벽에 막히면 쏠 수 있는 자리를 찾아 옮긴다.
- **몸 겹침 해소**(`SeparateUnits`) + 클래스별 `bodyRadius`(탱커 44 ~ 암살자 28).
- **이동 포기**(`STUCK_GIVEUP`) — 1.2초 동안 못 나아가면 포기. 벽에 끼어 영원히 비비는 걸 막는다.

**UI 전반**
`WBP_MenuBar`, `WBP_CharPanel`, `WBP_InvPanel`/`WBP_InvItem`/`WBP_EquipSlot`(드래그 앤 드롭), `WBP_MercCard`, `WBP_Chat`, `WBP_SpeechBubble`, `WBP_Minimap`, `WBP_WorldHUD`.

**입력 모드 소유권**(2026-12-02~03) — **입력 모드의 주인은 컨트롤러다.** UE에 "지금 입력 모드"를 조회하는 API가 없어서, 위젯마다 제 모드를 걸면 먼저 열린 UI의 모드를 덮어쓴다.
- `SetModalUI(위젯)` / `ClearModalUI()` / `IsModalOnScreen()` / `ApplyBaseInputMode(포커스위젯=null)` — 전부 `AFabledMercenariesPlayerController`.
- 모달이 화면에 붙어 있으면 `UI Only`, 아니면 `Game+UI`. 위젯은 **모드를 직접 걸지 말고** `ApplyBaseInputMode`만 부른다. 포커스만 옮기고 싶으면 인자로 위젯을 준다.
- 모달 생존 판정은 `IsVisible()`만으로 부족하다 — `RemoveFromParent()`가 슬레이트 부모만 떼고 visibility는 그대로 두므로, **부모가 붙어 있는지까지** 본다(엔진도 `UWidget::RemoveFromParent()`에서 같은 판정을 쓴다). 안 그러면 `ClearModalUI`를 빼먹었을 때 입력이 영영 갇힌다.
- 채팅은 슬레이트 **입력 프리프로세서**로 Enter를 잡으므로 `UI Only` 중에도 열린다. 그래서 채팅 여는 쪽도 `ApplyBaseInputMode(InputBox)`를 거친다 — 모달이 떠 있으면 `UI Only`를 유지한 채 포커스만 간다(안 그러면 대화창 위에서 WASD·클릭이 되살아난다).
- ⚠️ **모달 경로는 아직 실행된 적이 없다.** 첫 사용자는 전투 결과 창(`HandleBattleResult`/`HandleResultConfirmed`, 2026-12-18 빌드 확인) — §3 9번에서 같이 검증할 것.

**무기 외형** — `DT_WeaponVisuals` + `FindWeaponVisual`로 장비 아이템 → 손에 들 메시.

### 레벨

| 레벨 | 용도 |
|---|---|
| `Lvl_World` | 월드맵 |
| `Lvl_WorldVillage` | 마을(탐험) — 가장 최근 작업 |
| `Lvl_TopDown` | 전투/기능 테스트 |
| `map_village_*`, `Main`, `Overview` | 구매 에셋 데모 맵(참고용) |

---

## 1. ✅ Sim 코어 (엔진 비의존, 순수 C++)

전부 `UWorld`/`AActor` 비의존. **`Client/Source/FabledMercenaries/Sim/`가 정본.**

- **기반**: `Vec3`, `Command`(slotId/type/waypoints/targetId/skillId/itemId/arriveFacing/targetPos), 결정적 난수 `Rand01`(xorshift).
- **유닛 모델**: `Unit` 단일 타입 — pos/hp/mp/alive/moveSpeed/faction/facing + 수행상태(execGauge/current/executing/reserveQueue) + `vector<Skill>` + 원거리 파라미터 + **턴테이블** + **bodyRadius** + **내비 상태**(navPath/navIndex/repathTimer/vantage/stuck). 다형성은 `Brain`(컴포넌트)로, faction은 데이터(런타임 전향 가능).
- **명령 시스템**: 이동(웨이포인트), 즉시 대체(인터럽트), 명시적 예약 큐, 자동 승격. 2계층 게이지(지휘관 `cmdGauge` × 유닛 수행) + **턴테이블**.
- **클래스/스탯**: 전사·탱커·마법사·궁수·암살자·힐러 — 이속/사거리/원거리/선딜/후딜/공격력/체력/**코스트**/**몸반경**.
- **방어**: Passive(패링·방패·회피 확률 롤 + 쿨다운) + Active(방어 태세 — 차단율↑·공격 둔화·이동 불가).
- **후면 크리**: 피격 방향이 `facing` 뒤면 방어 무시 + 크리 2배. idle 유닛은 피격 후 돌아봄.
- **이동 중 피격**(§4, 2026-12-07): 이동 명령 수행 중 **근접 평타**를 맞으면 크리 + 때린 쪽에서
  멀어지는 방향으로 **200cm** 넉백(900cm/s, 13틱 = 0.22초) + **명령 취소(예약까지) 후 정지**.
  밀리는 동안 **피격 모션**을 재생한다(`OnKnockback` → `AFMUnit::NotifyKnockback` →
  `HitReactAnims`/`HitReactBackAnims`를 DefaultSlot 몬타주로). 애니 상태로는 못 보내는데
  밀리는 중은 '이동'으로 보고하기 때문이다(회피와 같은 상태 — 거기선 달리는 게 맞다).
  몬타주가 애님 그래프를 덮으므로 `ABP_Unit`에 상태·전이를 추가하지 않아도 된다.
  기본 동작은 C++ 생성자에서 `MM_HitReact_Front_Med_01/02`·`Front_Hvy_01`·`Back_Med_01`을
  물려 둔다 — **에디터 작업 없이 바로 보인다**. ⚠️ Rifle 폴더 동작이라 총 자세가 섞여 보일 수 있다
  (마네킹에 맨손 피격 리액션이 없다). 거슬리면 `BP_Unit` 디테일에서 바꿔 끼우면 된다.
  `ResolveHit(..., bMovingHitRule)` 한 플래그가 크리·넉백을 같이 켜고, **켜는 곳은 근접 평타 1곳뿐**이다.
  🔴 방패 반격에는 켜지 말 것 — 밀고 들어온 쪽은 정의상 이동 중이라 반격이 항상 크리가 되어
  §7 반격뎀 9가 조용히 18이 된다(`Tests/` T1이 잡았다). 투사체·범위도 끄는 이유는 화살 한 발에
  진형 전체의 이동이 끊기기 때문. 막아내면(패링 50%) 피해도 넉백도 없다 — 방어 롤은 이동 중에도 돈다.
  밀어내기는 암살자 회피와 **같은 상태·같은 루프**(`Unit::push*` + `DrivePushback`)를 쓴다.
  🔴 **치려던 놈에게는 밀려나지 않는다**(안전장치 3겹: 이동 명령일 때만 / 노리던 대상 제외
  (`current.targetId == attackerId`) / 호출부가 켜야 함). 없으면 붙었다 떨어졌다를 반복하며
  교전이 성립하지 않는다 — 암살자 회피의 '노리던 대상 예외'와 같은 이유다.
  밀리는 **방향은 '달려오던 방향의 반대'**(`TravelDir`), 때린 놈의 위치에서 뽑지 않는다 —
  선딜 동안 달려온 유닛은 타격 순간 이미 지나쳐 있어서 거기서 뽑으면 통과를 더 밀어 준다.
  `PlanKnockback`이 두 보정을 같이 본다: **몸 통과 금지**(도망치다 등 뒤를 맞으면 축을 뒤집는다 —
  단 '지금보다 더 가까워지는' 경우만, 안 그러면 몸이 닿은 상태에서 늘 뒤집힌다)와
  **사거리 밖 보장**(끝 자리가 `attackRange × 1.15` 밖, 최대 2배까지 — 적 공격범위 파고들기 차단).
  밀리는 동안 몸을 돌리지 않는다(`pushLookDir`) — 회피만 가는 쪽을 본다.
- **접촉 교전**(§7, 2026-12-04): `SeparateUnits`의 겹침 해소 위에 클래스별 규칙을 얹었다.
  - **전사/탱커** — 이동·접근 중이면 밀어내기 질량 ×4(`IsPushingThrough`)로 **진형을 비집고 들어간다.**
    **방어 태세인 적**과 몸이 닿으면 반격뎀(방어자 공격력×0.5) + 0.5초 스턴 → 현재 명령 해제(`ResolveContacts`).
  - **암살자** — 접근 중 **노리던 대상이 아닌 적 몸**과 닿으면 **근접 공격이 닿지 않는 거리까지
    물러난 뒤 명령 취소 + 정지**(`TryAssassinEvade`, 자기 사거리 ×1.15 = 138cm).
    밀고 들어가지도, 몸을 통과하지도 않는다 — 진형에 막히면 파고들기를 포기한다.
    거리를 사거리에서 파생시킨 이유는 겹침만 푸는 100cm로는 사거리(120) 안이라 그 자리에서
    바로 다시 맞붙었기 때문이다. 이제 `GuardBrain`도 다시 달려들지 않는다(실측 재교전 0틱).
    물러나기는 **몇 프레임에 걸쳐** 민다(`StartPushback`+`DrivePushback`, 이속×1.5 = 10틱에 한 틱 9cm).
    이 밀어내기 상태(`Unit::push*`)는 이동 중 피격 넉백(§4)과 공용이다.
    물러나는 동안은 애니 상태를 '이동'으로 주고, 다 빠지면 막은 놈 쪽으로 돌아선다.
    ⚠️ 물러나는 중엔 `GuardBrain`이 끼어들지 않는다 — 안 그러면 브레인 명령이 물러나기를 덮어
    제자리에서 다시 맞붙는다(실측 재교전 78틱). 플레이어 명령은 여전히 물러나기를 끊는다.
    사거리에 들어와도 **정면이면 등 뒤로 더 돌아간다**(백스탭). 대상 중심 반경 84cm 원을 따라 60°씩
    도는데, 직선으로 가면 대상의 몸에 막혀 영원히 밀기만 하기 때문이다. 후면 크리가 보편 규칙이라
    별도 배율은 없다. 대상이 나를 공격 중이면 뒤를 못 잡으므로 정면으로 찌른다(무한 선회 방지).
  - 원거리는 밀치지도 물러나지도 않는다 — 규칙 밖이다.
  - **화면 신호**: 받아친 쪽에 **"방패!"**, 물러난 쪽에 **"물러남!"**, 기절한 쪽에 **"기절!"** 팝업 + 전투 로그
    (`OnContactCounter`/`OnEvade`/`OnStunned`). 평타 로그(`bLogEveryHit`)와 달리 항상 남긴다.
    "회피!"는 방어 롤(`DefenseKind::Dodge`)이 이미 쓰는 말이라 회피 이탈은 "물러남!"으로 구분했다.
    `OnStunned`는 돌진 충돌(`CHARGE_STUN`)도 같이 타므로 돌진 스턴도 이제 보인다.
  - 수치와 근거는 `combat_class_design.md` §7 확정 표. 테스트는 `Sim/Tests/`.
- **투사체**: 호밍/포물선 + **몸빵(interception)** — 경로상 적 진영 유닛이 맞고 아군은 관통(탱커가 화살 차단).
- **스킬**: `MakeDefenseStance` / `MakeCharge`(돌진+스턴) / `MakeMagicBolt` / `MakeHeal` / **`MakeMeteor`**(지점 지정 범위 마법, `ApplyAreaDamage`). MP·쿨다운 게이팅.
- **AI Brain**: `ChaseAttackBrain` / `KiteBrain` / `MageBrain` / `HealerBrain` / `TankBrain`(후방 딜러 앞을 방어 태세로 지킴) / `GuardBrain`(어그로 반경 자동 반격).
- **기습**(2026-12-04): 서 있는 유닛은 **정면의 적에게만 즉시** 대응하고 **등 뒤의 적은 못 본다** — 한 대 맞아야
  대응이 시작된다(`Unit::alerted`, `GuardBrain`). 포위됐을 때는 뒤가 더 가까워도 보이는 정면 쪽을 고른다.
  자동 반격은 **제자리에서만** 한다 — 사거리 안의 적만 고르고(`Command::holdPosition`), 사거리를 벗어나거나
  사선이 막히면 접근하는 대신 명령을 놓는다. **붙어서 싸우는 건 플레이어 명령으로만** 한다.
  **원거리는 자동 반격을 아예 하지 않는다**(2026-12-07) — 사거리 500~700짜리는 "몸이 닿아서 어쩔 수 없이
  받아친다"는 전제가 없고, 넉백으로 떨어진 뒤에도 서로를 사거리에 담고 있어 전장이 저절로 교전 상태가 됐다.
  누구를 쏠지가 원거리의 전술 그 자체이므로 **대상 지정(명령)을 요구한다.**
  ⚠️ 판정은 `CombatSim::IsRangedUnit`(사거리 ≥ `RANGED_MIN_RANGE` 250) — `Unit::ranged` 플래그로 물으면
  안 된다. **마법사는 `ranged = false`인데 사거리가 600**이고 힐러도 500이다(플래그는 '투사체·조준' 여부).
  전투 시작 시 양 진영이 서로를 보고 서게 했다(`StartEncounter`) — 기본 `facing`이 월드 +X라서
  조우 방향에 따라 한쪽이 등을 보이고 있었고, 이 규칙이 들어오면 그대로 서서 맞게 된다.
- **지휘관**: 전투형/지휘형(`CommanderType`), `costBudget`/`usedCost` + **코스트 소프트캡 불복종**(`DISOBEY_SLOPE`/`DISOBEY_MAX`, `CommandResult::Disobeyed`).
- **이벤트 콜백**: `OnCommandComplete` / `OnDamaged` / `OnDefended` / `OnDeath` / `OnSkillCast` / `OnAttackFired`
  / **`OnContactCounter`·`OnEvade`·`OnStunned`**(접촉 교전, 12-04) / **`OnKnockback`**(이동 중 피격, 12-07)
  — UE 쪽 연출·팝업·로그가 여기에 붙는다.
  ⚠️ `DrainSimEvents`는 표시 액터가 없어도 팝업·로그는 흘린다(액터가 필요한 `Notify*`만 건너뛴다).
  ⚠️ `OnDeath`는 **`uint64 id` 하나만** 넘긴다. 피격 방향을 모르므로 방향별 사망 연출을 고를 수 없다. 하려면 시그니처를 바꿔야 하고, 그러면 서버 사본과 더 벌어진다(§2).

### ⚙️ 의도적으로 그렇게 둔 값 (버그 아님)

- **`GUARD_AGGRO = 300`** — 조작감을 보려고 일부러 좁게 둠. 떨어져 있는 유닛이 자동 교전하지 않는 건 설계다.
- **턴 게이지가 행동 중에도 찬다** — 끼어들기가 전투 설계의 핵심이라 의도된 것.

---

## 2. 📁 코드 위치 & ⚠️ 동기화 상태 (2026-11-26 실측)

- **`MMO/Client/Source/FabledMercenaries/Sim/`** — **Sim 코어 정본.** UE 와이어링을 하며 계속 앞서간다.
- **`MMO/Server/GameServer/Sim/`** — 서버 사본. **2026-10-07~14에 한 번 동기화됨.** 게임시스템 설계는 서버가 정본이지만 구현은 Client가 앞섬.
- **`MMO/SimTesst/SimTesst/`** — 콘솔 테스트. **2026-06-30 이후 방치(심각하게 stale).** 사실상 버려진 상태 — 되살릴지 폐기할지 결정이 필요하다.

### Client → Server 미반영 목록 (파일 단위 실측)

| 파일 | 상태 | Client에만 있는 것 |
|---|---|---|
| **`NavGrid.h` / `NavGrid.cpp`** | **서버에 없음** | **신규 파일 전체** — 장애물 격자 |
| `CombatSim.h` | 다름 (+80줄) | `SetNavGrid`/`Nav()`, `HasLineOfSight`, `FindVantagePoint`, `BuildPath`/`ResolveStep`/`ChaseStep`/`LastWalkableAlong`, `SeparateUnits`, `TryDefend`, `ApplyAreaDamage`, `OnDamaged`/`OnDefended`/**`OnContactCounter`**/**`OnEvade`**/**`OnStunned`**/**`OnKnockback`** 콜백, 상수(`REPATH_INTERVAL`/`PUSH_RATE`/`STUCK_*`/`VANTAGE_*`/`PROJ_HIT_MIN`) · **접촉 교전**(`ResolveContacts`/`TryShieldCounter`/`IsPushingThrough`/`IsBehindTarget`/`ActiveDefense`, 암살자 회피(`IsAssassinOnApproach`/`TryAssassinEvade`/`CancelAndStop`, `EVADE_*`), 밀어내기(`StartPushback`/`DrivePushback`/`PlanKnockback`/`AwayDir`/`TravelDir`, `KNOCKBACK_RANGE_MARGIN`), `AdvanceCommand`/`ReleaseCommand`, `PUSH_THROUGH_MASS`/`CONTACT_*`/`EVADE_CLEARANCE`/`BACKSTAB_APPROACH`/`BACKSTAB_ARC`/**`KNOCKBACK_DIST`·`KNOCKBACK_SPEED`**, **`STAGGER_ON_HIT`·`STAGGER_ON_BLOCK`**(12-15)) · `IsBehindTarget`·**`IsRangedUnit`/`RANGED_MIN_RANGE`**가 public(Brain이 쓴다 — `VANTAGE_MIN_RANGE`를 이걸로 흡수했다) · ⚠️ **`ResolveHit` 시그니처 변경** — `bool ResolveHit(Unit&, const Vec3&, float, bool bMovingHitRule = false, uint64_t attackerId = 0)`. 서버에 반영할 때 **호출부 4곳**(근접 평타만 `true, u.id`, 방패 반격·범위·투사체는 기본값)을 같이 봐야 한다 |
| `CombatSim.cpp` | 다름 (+505줄) | 위 전부의 구현 · **방어 태세 `attackSlow` 적용 수정**(preD/postD를 실제로 쓰게) · 암살자 회피 후 대기 · 백스탭 원호 접근 · `ResolveHit`이 `alerted`를 켠다(기습) · **이동 중 피격 크리+넉백+정지**(§4) · **12-15 확실한 저지**: 경직 감소/수행 차단, 막아내도 정지+경직, `bMovingHit`=접근 중(Attack 포함), `DrivePushback` 경직 중 밀림 유지, `SegPointDist2D` 삭제 · **근접 판정 호**(`SWING_ARC_COS`, 선딜 중 facing 고정 `bWindingUp`) + **넉백 방향 = `swingDir`**(`TravelDir` 폐기) |
| `Unit.h` | 다름 (+56줄) | `bodyRadius`, `useNavGrid`, 내비 상태(`navPath`/`navIndex`/`repathTimer`), 거점(`vantagePos`/`hasVantage`/`vantageTimer`), 끼임 감지(`moveStuckTimer`/`moveProgDist`), **턴테이블**(`turnGauge`/`turnMax`/`turnRate`/`TurnReady`/`TurnRatio`), **`contactCd`**, **`alerted`**(기습 — 등 뒤의 적을 알아챘나), **밀려나는 중**(`pushDir`/`pushFaceAfter`/`pushRemaining`/`pushSpeed`/`pushLookDir` — 회피·넉백 공용 + `GetActionState`가 밀리는 중엔 Moving), **`staggerRemaining`**(경직, 12-15), **`swingDir`**(선딜 시작 때 겨눈 방향, 12-15) |
| `Class.h` | 다름 (+21/−9) | `ClassStats.bodyRadius` + 클래스별 값, 스탯 수치 조정, 마법사에 Meteor 추가 |
| `Skill.h` | 다름 (+27줄) | `SkillType::Meteor`, `Skill.radius`, `MakeMeteor` |
| `AIBrain.cpp` | 다름 (+38줄) | 내비/거점 연동 · **TankBrain 방어 태세 깜빡임 수정**(토글을 상태로 관리) · **GuardBrain 기습 규칙**(등 뒤의 적은 `alerted` 전까지 안 보임, 포위 시 정면 우선, **사거리 안에서만·제자리**, 밀려나는 중엔 끼어들지 않음, **원거리는 자동 반격 자체를 안 함**, **경직·스턴 중엔 판단 안 함**(12-15)) |
| `Command.h` | 다름 (+1줄) | **`Command::holdPosition`** — 접근 금지(자동 반격 전용). 전에는 "같음"이었다 |
| `Tests/` | **Client 전용** | Sim 단독 테스트(`ContactRulesTest.cpp`, `RunSimTests.ps1`). 서버로 복사할 필요 없다 — 서버에도 Sim이 있으니 거기서 쓰고 싶으면 그때 가져가면 된다 |
| 같음 (복사 불필요) | — | `AIBrain.h`, `Brain.h`, `Commander.h`, `Item.h`, `Projectile.h`, `Vec3.h` |

`Meta/Player.h`는 Sim 밖(메타 데이터)이라 서버 사본과 무관.

> **동기화 방향은 Client → Server/SimTesst다.** 반대로 하면 최신 작업이 날아간다.

---

## 3. 🎯 다음 할 일

### 지금 당장 (작은 것부터)

1. ✅ **턴 카메라 플레이 확인 완료**(2026-12-04) — 잘 돈다. 쿨다운(`ExpandCooldown = 2.0`)도 그대로 두기로 했다
   (턴 주기 `turnMax = 2.0`과 같아서 걱정했는데 실제로는 거슬리지 않았다).
2. ✅ **`[FM][DBG]` 로그 제거 완료**(2026-12-04) — 8곳 전부. 지우면서 쓰이지 않게 된 지역 변수도 같이 걷어냈다
   (`CastSkill`의 `CommandResult R`, `HandleClick`의 로그 전용 줄).
3. ✅ **이동 중 피격 = 크리 + 넉백 + 정지**(2026-12-07, §1·§4). Sim 테스트 67개 전부 통과(T11 신규).
   플레이 피드백으로 네 번 고쳤다(모두 12-07): **원거리 자동 반격 제거**(넉백으로 떨어져도
   전장이 저절로 교전 상태가 됐다 — §1 기습 문단) / **거리 100 → 200**(한 걸음은 너무 짧았다) /
   **밀리는 중 피격 모션**(달리기 자세로 미끄러졌다) / **밀 방향을 이동 방향에서 뽑기**
   (때린 놈을 지나친 뒤 밀려서 통과가 더 심해졌다) + 몸 통과 금지 · 사거리 밖 보장.
   ⚠️ **플레이 확인 필요**: ① 200cm/900cm/s = 0.22초가 "맞고 튕겼다"로 읽히는지
   ② 피격 동작이 Rifle 리액션이라 총 자세가 섞여 보이는지(그러면 다른 동작으로 교체)
   ③ `HitReactMaxTime = 0.45`가 적당한지 — 길면 다 밀린 뒤에도 비틀거려 다음 명령 반응이 느려 보이고,
   짧으면 동작이 빨라져 우스워진다 ④ 멈춘 직후 다시 이동 명령을 주면 또 맞고 또 밀리는 연쇄가
   핀볼처럼 보이는지(그러면 넉백 쿨다운을 넣는다).
4. ✅ **이동 중 피격 '확실한 저지' + 경직**(2026-12-15). 플레이에서 "맞아도 뚫고 나간다"는 피드백 →
   300조합 시뮬로 재현해 원인 셋을 찾았다: ⓐ 방어 성공(패링·블록·회피)이면 멈추지 않음 14건
   ⓑ 다른 적을 치러 가는 Attack 명령이면 넉백 제외 33건 ⓒ 몸을 스치며 맞으면 넉백이 앞으로 뒤집힘 17건.
   고친 것: **경직**(`Unit::staggerRemaining`, 피격 0.40초 / 막아냄 0.25초 — 명령 수행·GuardBrain 판단 정지,
   밀림은 계속) · 막아내도 `CancelAndStop`+경직(`TryDefend` 호출 수 불변 → rng 불변) · `bMovingHit`을
   '접근 중'(Move, 또는 Attack인데 목표가 사거리 밖)으로 · `TravelDir`이 Attack도 인정 ·
   `PlanKnockback`의 축 뒤집기를 **선딜 시작 시점 위치 되짚기**로 교체(다가왔으면 뒤로, 도망치다 맞았으면 앞으로) ·
   `DrivePushback`은 경직 중엔 새 명령이 들어와도 밀림을 끊지 않는다. Sim 테스트 전부 통과(T13 신규 — 고치기 전 12건 중 8건 뚫림 → 0건).
   ⚠️ **플레이 확인 필요**: ① 경직 0.4/0.25초 손맛 ② 막고도 멈추는 게 답답한지
   상태이상은 지금 경직·기절(`stunRemaining`) 둘이다(속박은 필요해지면 같은 방식으로 필드 하나).
5. ✅ **근접 판정 호 + 넉백 = 휘두른 방향**(2026-12-15, 같은 날 4번을 덮어씀). 플레이 판단:
   "넉백은 상대가 때리는 방향" + **"선딜 중에 지나치면 안 맞는 게 정상"**.
   - 근접은 선딜이 시작되면 겨눈 방향(`Unit::swingDir`)으로 **굳는다**(`bWindingUp` 동안 facing 갱신 안 함, 원거리는 예외).
   - 휘두르는 순간 대상이 `swingDir` 기준 ±60°(`SWING_ARC_COS = 0.5`) 밖이면 **헛친다**(`OnAttackFired`는 나간다).
   - 넉백 방향 = 때린 놈의 `swingDir`(4번의 '선딜 시작 위치 되짚기'·`TravelDir`를 대체). 정면 돌진 → 뒤로, 도망 → 앞으로.
   Sim 테스트 전부 통과 — T11 (다)를 "옆을 지나치면 헛친다"로 바꿈(휘두름 1 / 맞음 0 / 끝 x=570),
   T13은 정면 4건만 접촉(옆 40/70은 이제 헛침).
   ⚠️ **플레이 확인 필요**: ① ±60°가 적당한지(좁히면 잘 피하고 넓히면 잘 맞는다) ② 휘두르는 동안 몸을 안 돌리는 게
   어색하지 않은지 ③ 옆 40cm처럼 몸이 겹치는 거리도 몸을 비비며 빠져나가 헛친다 — 몸으로 막는 건 별개 문제
   🧹 정리 완료(12-17): 옛 `sStart` 블록·`TravelDir`(선언·주석 처리한 정의)·옛 `else` 블록 삭제, 관련 주석을 `swingDir` 기준으로.
   `FMUnit.h`에 잘못 들어갔던 `swingDir`/`attackFired`/`#include "Sim/Vec3.h"`도 뺐다(액터는 Sim 상태를 `UpdateFromSim`으로만 받는다).
6. ✅ **채팅창 클릭 통과 + 행동창 떠 있을 때 시점 이동**(2026-12-17, UE 레이어만 — Sim·서버 무관). 빌드 성공 확인.
   - 채팅: `WBP_Chat`에서 마우스를 받는 건 `MessageScroll`(ScrollBox, 기본 Visible) 하나였다(MCP로 위젯 트리 확인).
     엔진 소스상 ScrollBox는 스크롤이 생기면 휠·우클릭을 먹는다 → 채팅창 위에서 줌·우클릭 회전이 막혔다.
     평소엔 `HitTestInvisible`, 입력 중(`BeginTyping`)에만 `Visible`(휠로 기록 보기) — `FMChatWidget.cpp`.
   - 시점: 원인은 UI가 아니라 `PlayerTick`의 선택 유닛 추적 — 링이 떠 있으면(`HasSelectedUnit()`) 매 프레임
     카메라를 유닛 쪽으로 `VInterpTo`해서 WASD가 바로 되끌려 갔다. 이제 WASD를 누르면 그 선택 동안 추적을 끊고
     (`bCamFollowBroken`), **다른 유닛을 고르면** 다시 따라간다. 변화 감지는 `AFMSimManager::GetSelectedUnitId()`(신규, 원본 id)로 —
     `HasSelectedUnit()`으로 보면 목록을 열었다 닫는 순간 카메라가 되끌려 간다.
   ⚠️ **플레이 확인 필요**: ① 채팅창 위 좌클릭·우클릭 드래그·휠이 월드로 가는지(좌클릭은 원래도 통과해야 했다 —
   그래도 막히면 다른 위젯, Widget Reflector "Pick Hit-Testable Widgets"로 확인) ② 입력 중 휠로 기록이 올라가는지
   ③ 링 띄운 채 WASD로 옮긴 시점이 유지되는지 ④ 같은 유닛을 다시 클릭해도 재추적되지 않는다 — 불편하면
   "다시 클릭 = 재추적"이나 복귀 키를 붙인다.
7. ✅ **적 위에 마우스를 올려도 공격 표시가 안 뜸**(2026-12-17, UE 레이어만). 빌드 성공 확인.
   원인: 유닛 액터는 충돌이 없다(`NoCollision`) → 커서 트레이스가 몸을 지나 **뒤의 땅**에 맞고, 그 땅 좌표로
   `FindEnemyNear`(평면 80/60cm)를 찾았다 → 발밑은 잡히고 몸통·머리는 빗나감(카메라를 눕힐수록 심함).
   같은 빌드로 한 판은 되고 한 판은 안 된 이유(로그로 확인 — 가리킨 위치 차이).
   고침: `AFMSimManager::FindEnemyOnRay`(신규) — 커서 광선(`DeprojectMousePositionToWorld`)과 적의 발→머리(180cm) 선분 사이 거리.
   미리보기(`PlayerTick`)·확정(`OnLeftReleased`) 반경을 70으로 통일(전엔 80/60이라 빨간 표시가 떠도 떼면 빗나가는 틈이 있었다).
   **같은 날 아군 선택·스킬 대상도 광선 방식으로 통일**(빌드 성공 확인): 공용 `RayToBodyDist`(private) 위에
   `FindUnitOnRay`(진영 무관, `HandleClick(RayOrigin, RayDir)`가 씀) / `FindEnemyOnRay` / `FindUnitOnRayFiltered`
   (스킬 클릭·조준 미리보기). 반경은 전부 70. 옛 땅 좌표판 `FindUnitNear`·`FindUnitNearFiltered`·`FindEnemyNear`는 삭제.
   지점 지정 스킬(`CastSkillAtPoint`)과 이동 목적지는 여전히 땅 좌표 — 그게 맞다.
   ✅ **플레이 확인 완료**(12-17): "잘 된다". 남은 관찰 거리: 앞뒤로 겹쳐 서 있으면 카메라에 가까운 쪽이 아니라
   광선 중심에 가까운 쪽이 잡힌다 — 거슬리면 거리 동률 근처에서 카메라 가까운 쪽 우선을 넣는다.
8. ✅ **휠 클릭 드래그로 시점 이동 — 전투 중에만**(2026-12-18, UE 레이어만). 빌드 성공 확인.
   땅을 잡아끄는 방식(오른쪽으로 끌면 카메라는 왼쪽). XY만 움직이고 높이·각도·줌은 그대로 — `AFM_CameraPawn::DragPanCamera`.
   이동량은 중심점 둘레 땅 1m가 화면에서 몇 픽셀인지 매번 투영해서 구한다(줌·각도·해상도가 다 반영된다. FOV 식을 직접 쓰지 않는다).
   입력은 IMC가 아니라 `BindKey(MiddleMouseButton)` → `OnPanPressed`, 이후 `PlayerTick`의 `UpdateCameraPan`이 키 상태를 직접 본다.
   전투 밖에선 동작하지 않는다(`UpdateCameraPan`이 `IsInCombat()`을 본다) — 탐험·월드맵 카메라는 늘 아바타를 따라간다.
   추적 끊기는 WASD와 같은 `bCamFollowBroken` — 다른 유닛을 고르면 다시 따라간다.
   ⚠️ **플레이 확인 필요**: ① 줌을 바꿔도 잡은 땅이 커서를 따라오는지(화면 위아래 끝은 조금 어긋나는 게 정상)
   ② 링이 떠 있을 때·이동/스킬 조준 중에도 끌리는지 ③ 탐험·월드맵에선 안 끌리고, 끄는 도중 전투가 끝나면 멈추는지 ④ 끄는 방향이 편한지.
9. ✅ **전투 보상 + 결과 창**(2026-12-18, UE 레이어 + `Meta/Player.h` — Sim·서버 무관). **C++ 코드·빌드 성공 확인. WBP는 아직 확인 안 함.**
   - 보상: `FFMEncounterDef`에 `Gold`(기본 50)·`Loot`(아이템/개수/확률) → 이겼을 때만 `UFMGameInstance::GrantReward`가
     `MetaPlayer::gold`와 인벤토리에 넣고 채팅에 "획득 — …"을 남긴다. 확률은 **Sim 밖**(`FMath::FRand`)에서 굴린다(Sim 난수를 쓰면 결정성이 흔들린다).
     에디터에서 고르는 `EFMItem`은 Sim `ItemType`의 사본 — 아이템을 추가하면 **둘 다** 고친다(`static_assert`는 이미 있는 값이 어긋난 것만 잡고, 빠뜨린 새 항목은 못 잡는다).
   - 흐름: `CheckCombatResolution` → `EndEncounter`(로스터 기록) → `FFMBattleResult` 작성 → `OnBattleResult` → 컨트롤러가 창을 띄움 →
     확인 → `ConfirmBattleResult` → 월드맵 복귀. **구독자가 없으면(Battle Result Class 미지정) 예전처럼 `ReturnDelay` 뒤 자동 복귀.**
   - 확인을 기다리는 동안(`IsAwaitingResult`) 심볼은 멈추고, 패배 뒤 재전투 대기(`CooldownLeft`)도 줄지 않는다 — 창을 닫은 뒤부터 센다.
   - 에디터 작업(확인되면 지울 것): ① `Content/UI/WBP_BattleResult`(부모 `FMBattleResultWidget`, `TitleText`/`MercList`/`GoldText`/`RewardList`/`ConfirmButton`)
     ② `BP_TopDownController` → Battle Result Class ③ `Lvl_TopDown` 심볼의 Loot.
   ⚠️ **플레이 확인 필요**: ① 승리·패배 표시와 실제 인벤토리 반영 ② 창이 뜬 동안 WASD·클릭·휠이 막히고 닫으면 풀리는지(모달 경로 첫 실사용)
   ③ 창이 뜬 채 Enter 채팅을 열고 닫아도 계속 막혀 있는지 ④ 확인 → 월드맵 복귀(`Lvl_TopDown` 직접 플레이면 복귀할 맵이 없어 그대로 남는 게 정상)
   ⑤ 마지막 적이 죽자마자 유닛이 사라져 사망 연출이 안 보이는 게 거슬리는지(그러면 창을 한 박자 늦춘다).
   아직 없는 것: 골드 쓸 곳, 저장(게임을 끄면 골드·아이템이 사라진다), 유닛별 준 피해·처치 수(Sim 피해 이벤트에 때린 쪽 id가 필요).

### STEP 2: 전투 시각화 (진행 중 — 가장 큰 '보이는' 구멍)

Sim은 선딜→발사→후딜→사망까지 다 돌고 있는데 **화면이 그걸 안 보여 준다.**

- **`ABP_Unit` 애님 전이** — `Move → Cast` 미구현. 시전이 모션으로 안 나온다. ← **우선순위 1**
  2026-11-28 MCP·화면으로 실측한 Locomotion 전이 지도(`EUnitAnim`: Idle0 Move1 Attack2 Cast3 … Dead7):
  Idle→Move(==1) · Move→Idle(≠Move) · Idle/Move→Attack(==2) · Attack→Idle(≠2) · Idle/Move/Attack→Dead(==7) · **Idle→Cast(==3)** · Cast→Idle(≠3).
  - **Cast는 Idle하고만 연결**돼 있다. `Move→Cast`, `Attack→Cast`가 없다 → 이동·공격 중 스킬은 `Move→Idle→Cast`로 크로스페이드 2회.
    (UE 상태머신은 기본으로 한 프레임에 여러 전이를 타므로 Cast 자체는 도달할 가능성이 높다 — "아예 안 보인다"의 원인이 이것뿐인지는 ⚠️ 미확인.)
  - Cast 스테이트 = `MM_ChargedAttack` 시퀀스. Sim의 스킬은 제자리 시전(접근 이동 없음).
  - **할 일**: 에디터에서 Move→Cast, Attack→Cast 화살표 추가 → 규칙 `CurrentAnim == Cast` → 두 전이의 PriorityOrder를 Move→Idle/Attack→Idle보다 **낮게**(먼저 평가). 
    MCP는 상태머신 그래프에 전이를 못 만든다(`find_node_types`가 "Cannot cast AnimGraphNode_StateMachine to Blueprint"). 화살표만 손으로 그으면 규칙·우선순위는 MCP로 채울 수 있다(전이 그래프 안은 일반 그래프).
  (`Cast → Dead`는 **이제 필요 없다** — 사망이 그래프를 우회하므로. 그래프의 `Dead` 상태도 사실상 사문이다.)
- **`HitMontage` / `SkillMontages`가 비어 있다** — 크리 피격 반응과 스킬 시전 모션이 아무것도 안 나온다. 동작 에셋이 필요한 일.
  `DefaultSlot`은 전신 슬롯이므로 몬타주로 붙이면 된다(§5). 다만 전신 동작은 처음 붙일 때 본 Z로 한 번 확인할 것 — 아직 런타임 미확인이다.
- HP/MP 바를 디버그 드로우에서 제대로 된 위젯으로.
- 피격 반응(히트 플래시), 스킬 이펙트(현재는 디버그 원·구).
  넉백 자체는 **들어갔다**(이동 중 피격, §1·§4) — 다만 ⚠️ 밀리는 동안 애니가 '이동'이라
  달리기 자세로 뒤로 미끄러진다. 거슬리면 짧은 스턴을 같이 걸고 `DrivePushback`의 스턴 가드를 푸는 쪽.

### NPC 대화 (진행 중)

✅ **C++ 쪽은 끝났다(2026-12-04).** 남은 건 **에디터 작업**이다 — 아래 "남은 것".

- **`AFMNpc`**(`FMNpc.h/.cpp`, 신규) — 레벨에 놓는 대화 상대. Sim에 들어가지 않고 싸우지도 않는다
  (그래서 Sim은 NPC의 존재를 모른다). 루트는 클릭이 꽂히는 캡슐(`ECC_Visibility`만 Block),
  외형은 BP 자식에서 `Mesh`에 꽂는다 — **메시가 없어도 말은 걸린다.**
  - `DisplayName` / `Lines`(FText 배열, 클릭할 때마다 한 줄씩 순환) / `TalkRadius` 300 /
    `bGreetOnApproach` / `GreetCooldown` 20초 / `HeadHeight` 195.
  - **말 거는 길 두 가지**: ① 다가가면 반경에 **들어오는 순간** 첫 대사를 말한다(쿨다운으로 떨림 방지)
    ② **클릭하면** 다음 대사. 반경 밖이면 `TryTalk()`이 거절하고 클릭은 평소처럼 '그쪽으로 걸어가기'가 된다.
  - 틱 간격 0.2초(거리만 재는 틱이다). 전투 중엔 말을 걸지 않는다.
- **말하는 주체 등록부**(`UFMChatSubsystem::RegisterSpeaker`/`UnregisterSpeakerActor`/`FindSpeakerHead`) —
  NPC가 `BeginPlay`에서 자기 이름으로 등록하고 `EndPlay`에서 빠진다(약참조. 서브시스템은 GameInstance
  소속이라 레벨보다 오래 산다). 액터로 지우기 때문에 등록 뒤 이름이 바뀌어도 확실히 빠진다.
- **`ResolveSpeaker` 교체 완료** — ① 등록부에서 이름으로 찾고 ② 없으면 내 아바타(위치 권위가 Sim이라
  등록부가 아니라 SimManager에게 직접 묻는다). 이름이 빈 말(시스템·전투 로그)은 풍선을 띄우지 않는다.
  서버가 붙으면 **다른 플레이어의 아바타를 등록부에 넣으면 끝**이고 풍선 쪽은 손댈 필요가 없다.
- **클릭 배선** — `OnClickCommand`의 탐험/월드맵 분기에서 `Cast<AFMNpc>(Hit.GetActor())` → `TryTalk()`.

**남은 것 (에디터)**
- `BP_Npc`(AFMNpc 자식) 생성 → `Mesh`에 마네킹+ABP, 디테일에서 `DisplayName`·`Lines` 입력 →
  `Lvl_WorldVillage`에 배치. ⚠️ 그때까지는 레벨에 NPC가 없어서 동작을 볼 수 없다.
- 말풍선 꼬리(nub)가 네모다 — 삼각형으로. (`NativePaint`에서 커스텀 버텍스를 그려야 한다)
- ✅ 입력 모드 문제는 2026-12-02~03에 정리됐다(§0.5 "입력 모드 소유권"). 대화 UI는 띄울 때 `SetModalUI(위젯)`, 닫을 때 `ClearModalUI()`만 부르면 된다 — 모드를 직접 걸지 말 것.
  ⚠️ 그 경로를 처음 타는 게 대화 UI다. 붙이면서 확인할 것: 대화 중 WASD·클릭이 막히는지, 대화 중 Enter로 채팅이 열려도 게임 조작은 계속 막혀 있는지, 대화창을 닫으면 조작이 돌아오는지, `ClearModalUI`를 일부러 빼먹어도 입력이 안 갇히는지.

### 에셋 (아트 병목 — `art_pipeline.md`)

- **끝까지 눕는 사망 동작** — 구하면 `DeathAnims`에 넣고 `bRagdollOnDeath`를 꺼서 물리 비용을 없앨 수 있다. 방향별(앞/뒤/좌/우)로 있으면 더 좋다. 코드는 양쪽 다 되게 남겨 뒀다.
- **피격 반응 / 스킬 시전 동작** — `HitMontage`, `SkillMontages`가 비어 있다.

### 느낌 튜닝 (쌓아둔 것)

- `RightClickDragThreshold` 14 → 20~25 (궤도 회전이 너무 쉽게 걸림)
- `JumpBufferTime` 0.25 → 0.35
- 미니맵 `YawOffset`, `MeshYawOffset` −90 확인
- `Lvl_World`에 캠프파이어 재배치 (`BP_PROP_campfire_01/02`)

### 나중에

- **Client → SimTesst/Server 동기화** (§2 표). 서버 작업 들어가기 직전에. 지금은 Client가 너무 빨리 움직여서 할 때마다 어긋난다.
- SimTesst를 되살릴지 폐기할지 결정 (5개월 방치).

---

## 4. 🔧 남은 Sim 전투 기능

- **탱커 생존력 보강(선택)** — 방어 태세는 정면 한정이라 협공(암살자 측면 백스탭)에 우회됨. "방어 중 가장 가까운 위협을 바라보기" 등. (현재도 시간 벌어 팀 승리엔 충분)
- **충돌/접촉 규칙**(`combat_class_design.md` §7) — ✅ **거의 완료(2026-12-04)**. Sim 단독 테스트 46개 통과.
  - 전사/탱커 **밀치고 전진** + 방어 태세 적 충돌 시 **반격뎀·스턴 → 명령 해제**. (⚠️ 플레이 확인 미완)
  - 암살자 **회피 후 대기**(막은 적 몸에서 **근접 사거리 밖**(138cm)까지 물러나고 명령 취소) + **백스탭**(정면이면 원을 그려 등 뒤로 돌아가서 찌른다). (⚠️ 플레이 확인 미완)
  - **기습 대응** — 정면은 그 자리에서 즉시, 등 뒤는 한 대 맞고 나서. 자동 반격은 **제자리**(사거리 안만, 마중 안 나감).
    ✅ **플레이 확인 완료(12-04)** — "마중 나오는 느낌"을 잡아 달라는 요청으로 `holdPosition`을 넣은 뒤 **"지금은 이 상태로 좋다"**.
  - ✅ 회피 후 '대기'는 **실제로 유지된다**(12-04): 물러나는 거리를 근접 사거리 밖으로 잡고
    `GuardBrain`도 제자리·사거리 안만 보게 한 뒤로, 브레인을 붙여 둔 채 재교전 0틱을 실측했다.
  - 🔴 남은 것 하나: **"백스탭 후 모든 명령 취소·정지"** — 찌른 직후엔 대상이 사거리 안에 있으므로
    `GuardBrain`이 그대로 계속 때린다. Sim에 넣어도 관측되지 않는다. 선택지 3개를 §7 미정에
    적어 뒀다(적 암살자가 영구 정지하는 문제가 핵심).
  - 정한 수치와 근거는 `combat_class_design.md` §7 "확정(2026-12-04)" 표에.
- **적 전용 Brain 붙이기** — ⏸️ **보류(사용자 결정 2026-12-04)**: "적 Brain은 **내가 설계한 규칙이 잘 다듬어졌다고
  판단될 때부터** 만들어 나갈 것". 그때까지 지금 상태를 유지한다.
  현재 코드 사실: `ChaseAttackBrain`/`KiteBrain`/`MageBrain`/`HealerBrain`/`TankBrain` 클래스는 다 있지만
  **아무도 붙이지 않는다** — `SpawnSimUnit`이 아군·적 모두에게 `GuardBrain` 하나만 준다(`FMSimManager.cpp:288`).
  그래서 지금 적은 '제자리에서 사거리 안의 적에게만 반격하는' 허수아비다. 이건 임시 상태가 아니라 **의도된 현재 상태**다.
- **상태이상 등급 체계** — 짧은 스턴=명령 해제 / 상급=명령 취소. 지금은 **경미 등급만** 있다(`ReleaseCommand` = 현재 명령만 끊고 예약은 남김). 상급(`예약까지 취소`)은 아직.
- **전직 트리 / 강림(메타)** — 전사→양손검사/도끼전사 분기, 2~3차 전직 후 강림.
- 투사체 V2(이동 회피, 포물선 차단 규칙).
- 수치 튜닝: 지휘관 유형, 불복종 확률 곡선.

---

## 5. ⚠️ 환경/함정 (하드-원 교훈)

**빌드**
- **`/utf-8` 프로젝트 전역 필수** — 한글 주석 cp949 오독 → ODR 크래시(한 세션 날림). 서버/클라 vcxproj 모든 구성 `AdditionalOptions`.
- 빌드 명령 (`-Project`는 **지금 체크아웃 경로**로 — PC마다 다르다, §0.5):
  `& "<엔진>\Engine\Build\BatchFiles\Build.bat" --% FabledMercenariesEditor Win64 Development -Project="<체크아웃>\FabledMercenaries.uproject" -WaitMutex`
  - **UE 5.9 (2026-12-17~)**: PC A 엔진 = `C:\Users\CODE16\Epic Games\UE_5.9`. 업그레이드 때 같이 고친 것 —
    `*.Target.cs`의 `IncludeOrderVersion` `Unreal5_7`→`Unreal5_9`(5.7 순서는 5.10에서 지원 끊김),
    MCP ini 섹션 `[/Script/ModelContextProtocolEngine.…]`→`[/Script/ModelContextProtocol.ModelContextProtocolSettings]`.
    `DefaultBuildSettings = V6`은 그대로(최신 V8, 로그에 "requires upgrade to V8" — 5.8 때부터 있던 경고, 올리면 컴파일 기본값이 바뀜).
- **헤더(UFUNCTION/멤버/시그니처/신규 UPROPERTY) 변경 → 에디터 닫고 풀 리빌드.** 본체(.cpp)만이면 Live Coding OK.
- **🔴 Live Coding ↔ 풀 빌드 교착** (2026-11-25에 한 시간 날림)
  - 증상: `Ctrl+Alt+F11`은 "**no code changes detected**", 풀 빌드는 "**Unable to build while Live Coding is active**". 양쪽이 서로를 막고 에디터는 옛 DLL을 계속 쓴다.
  - 원인: 어떤 빌드가 **obj만 만들고 링크를 못 했다.** 그러면 obj가 소스보다 새것이 되어 Live Coding은 "이미 컴파일됨"으로 판단하고, UBT는 에디터가 DLL을 잡고 있어 거부한다.
  - 해결: **에디터를 닫고 풀 빌드.** (급하면 소스 파일 타임스탬프만 현재로 올려 Live Coding을 깨우는 방법도 됨)
  - 확인법: `Binaries/Win64/UnrealEditor-FabledMercenaries.dll`의 수정 시각 vs 소스 수정 시각. DLL이 더 낡으면 안 들어간 것이다.
- **🔴 에디터 로그 시각은 UTC다** (KST−9). `Saved/Logs/FabledMercenaries.log`의 "07:43"은 로컬 **16:43**이다. 이걸 모르고 읽으면 "그건 수정 전 기록"이라고 엉뚱하게 진단한다.
- **신규 `UPROPERTY` 반영 확인법** — CDO(`/Script/FabledMercenaries.Default__클래스명`)에 값이 보이는지 본다. CDO엔 있는데 BP 인스턴스만 None이면 풀 빌드를 안 한 것.

**애님 슬롯 / 동작 에셋**

- **`ABP_Unit`의 `DefaultSlot`은 전신 슬롯이다** (2026-11-28 MCP 실측).
  - AnimGraph는 `Locomotion → Slot 'DefaultSlot' → 출력포즈` **3노드뿐**이다. Layered Blend Per Bone 없음, Slot 노드에 본 필터 없음.
  - `BP_Unit` Mesh의 AnimClass = `ABP_Unit_C`(코드에서 런타임 교체 없음), ABP 부모 = `AnimInstance`, `SKM_Manny_Simple`의 PostProcessAnimBlueprint = None.
  - `ABP_Unit.uasset`은 2026-09-08 이후 변경이 없다 — 11-26에도 그래프는 이미 이랬다.
  - 따라서 **전신 몬타주를 `DefaultSlot`으로 틀어도 된다.** ⚠️ 런타임은 아직 확인 못 했다(MCP에 몬타주 재생+본 측정 수단이 없음) — 실제로 붙일 때 본 Z로 한 번 재 볼 것.
  - `JumpAnim`/`FallAnim`/`WeaponAttackAnims`가 전부 이 슬롯을 쓴다.
- **🔴 동적 몬타주는 "끝나기 `BlendOutTime` 전부터" 빠진다** (2026-12-03). `PlaySlotAnimationAsDynamicMontage`의
  `BlendOutTriggerTime` 기본값이 −1 = `BlendOutTime` 사용이라, 길이를 체공 시간에 맞춰 놔도 **끝 0.15초 동안
  아래 로코모션이 섞여 올라온다** — 점프에서 "아직 80cm 공중인데 달리기가 시작"으로 보였던 원인.
  동작을 끝까지 보여야 하면 `BlendOutTriggerTime`에 **0**을 주고, 실제 끝나는 시점(착지 등)에 `Montage_Stop`으로 끊는다.
- **🔴 `MM_Death_*` 3종은 "선 채로 허리만 꺾인" 자세로 끝난다.** 래그돌로 넘길 전제로 만든 짧은 리액션(0.93~1.13초)이라 **애니메이션만으로는 시체가 눕지 않는다.** 그래서 `bRagdollOnDeath`가 기본 켜짐이다. 끝까지 눕는 동작을 구하면 끄면 된다.
  사망 연출이 `SetAnimationMode(AnimationSingleNode)`로 그래프를 우회하는 건 이 오진 때문에 고른 길이지만, **그 자체로는 멀쩡히 동작하므로 그대로 둔다**(시체는 애님 그래프가 할 일도 없다).
- **🔴 자세는 추측하지 말고 숫자로 확인할 것** — `Mesh->GetBoneTransform(FName("pelvis"/"head"/"foot_l"), RTS_Component)`의 Z를 찍는다.
  서 있음 = 골반 ~95 / 머리 ~165 / 발 ~0. 누움 = 셋 다 20 아래.
  `MM_Death_*`의 끝 자세(선 채로 허리만 꺾임) = **골반 ~88 / 머리 ~85 / 발 ~11**.
- **🔴 측정 두 개를 비교할 땐 변수를 하나만 바꿀 것** (2026-11-26에 이걸 안 해서 이틀 돌아감).
  당시 "슬롯이 상체 전용"이라는 **오진**을 했는데, 근거로 쓴 두 측정이 **동작 에셋과 재생 경로를 동시에 바꾼 것**이었다 —
  몬타주(Front_03, 0.93초) 골반87/발10 vs SingleNode(Front_01, 1.10초) 골반88/발11.
  골반·발이 거의 같다는 게 이미 "슬롯은 전신"이라는 증거였는데(상체 전용이면 다리가 Idle 포즈 골반~95/발~0에서 왔어야 한다),
  머리 15cm 차이를 수정의 효과로 읽었다. **같은 동작으로 양쪽을 쟀으면 그 자리에서 드러났다.**

**Sim (순수 C++)**

- **🔴 Sim은 UE 없이 컴파일·실행해서 검증할 수 있다.** 엔진 비의존이라는 게 그냥 원칙이 아니라 도구다 —
  에디터를 닫고 풀 빌드하는 왕복 없이 규칙이 실제로 발동하는지 그 자리에서 확인된다. 2026-12-04에 접촉 교전을
  이렇게 검증했고(단정 15개 통과), 선결 버그 두 개를 그 과정에서 잡았다. **전투 규칙을 고치면 여기부터 돌릴 것.**
  ```powershell
  .\Source\FabledMercenaries\Sim\Tests\RunSimTests.ps1 -W4
  ```
  - 테스트는 `Sim/Tests/ContactRulesTest.cpp`. 스크립트가 vswhere로 VS를 찾아 빌드·실행하고, 종료 코드 0 = 전부 통과.
  - ⚠️ **`#ifdef FM_SIM_STANDALONE_TEST` 가드 밖에 테스트 코드를 쓰지 말 것.** UBT는 모듈 폴더의 모든 `.cpp`를
    빌드에 넣으므로, UE 빌드에서는 이 파일이 **빈 파일**이어야 한다(안 그러면 `main()`이 둘이 된다).
    가드 없이 컴파일해 빈 오브젝트(521바이트)가 나오는 것까지 확인했다.
  - `Unit`의 `current`/`executing`이 public이라 **게이지·턴테이블을 우회해 명령을 직접 설치**할 수 있다(`ForceMove`/`ForceAttack`).
  - `-W4`를 꼭 켤 것 — 아래 `attackSlow` 버그를 "참조되지 않은 지역 변수" 경고가 찾아 줬다.
    (남아 있는 `AIBrain.cpp`의 C4100 `dt` 6개는 쓰지 않는 가상함수 인자다 — 무해)
- **🔴 '토글' 명령을 AI가 '수행 중인가'로 막으면 매 프레임 뒤집힌다** (2026-12-04에 발견, 그 전까지 쭉 깨져 있었음).
  `Defend`는 `defendStance`를 토글하고 **한 틱에 완료**된다. `TankBrain`은 `!(executing && type==Defend)`로 재발급을
  막았는데, 완료된 다음 틱엔 `executing==false`라 또 보낸다 → **방어 태세가 120틱 중 60틱만 켜져 있었다**(전환 120회).
  구 코드로 돌려 실측해 확인한 수치다. 토글은 **'지금 상태'(`defendStance`)를 보고** 필요할 때만 보내야 한다.
  - 곁딸린 함정: 방어 태세 중엔 Move가 막히므로(`CombatSim`의 Move 케이스) **자리를 옮기기 전에 태세를 먼저 꺼야 한다.**
    안 끄면 영원히 전진하지 못하는 Move를 붙들고 선다. 예전엔 깜빡임이 이걸 우연히 가려 주고 있었다.
- **🔴 계산만 해 두고 안 쓰는 값** — `Attack` 케이스가 `preD`/`postD`(방어 태세 공격 둔화)를 구해 놓고
  비교는 `u.attackPreDelay`로 했다. **`attackSlow = 1.8`이 아무 효과도 없었다.** 2026-12-04에 고쳤고,
  이제 방어 태세 탱커의 선딜이 0.5 → 0.9초로 실측된다. `/W4` C4189 경고가 단서였다.

**MCP로 애님 그래프 읽기** (2026-11-28 확인)
- `read_graph_dsl`은 애님 BP에서 빈 값을 준다(EventGraph 포함). 대신
  `list_graphs`(전 그래프 경로) → `find_nodes(graph, title="")` → `get_node_infos(nodes)`로 노드·핀·연결·값까지 읽힌다.
- 스테이트/전이 노드 자체(`AnimStateNode`)는 `get_node_infos`가 에러 → 그 **안쪽 그래프**(`...AnimStateNode_4.Cast`, `...TransitionNode_0.Transition`)를 읽는다.
- 쓰기(`create_node`/`connect_pins`)는 아직 안 해 봤다. 상태머신 그래프에 **전이를 새로 만들지는 못한다**(`find_node_types`가 "Cannot cast AnimGraphNode_StateMachine to Blueprint").

**에디터**
- **"컴파일" ≠ "저장".** BP는 자동저장 안 됨 → 닫기 전 **모두 저장**. (복구는 `Saved/Autosaves/`)
- **`AFM_CameraPawn`은 BP 서브클래스가 없다** — `BP_TopDownGameMode`의 `DefaultPawnClass`가 C++ 클래스 직접이다. 그래서 `EditAnywhere` 값도 **디테일 패널에서 못 바꾼다**. 숫자 하나 바꾸는 것도 헤더 수정 + 풀 빌드. 튜닝을 자주 할 거면 `BP_CameraPawn`을 만들어 `DefaultPawnClass`를 그쪽으로 돌릴 것.
- **World Partition 레벨은 기존 액터 속성 편집이 디스크에 안 써진다**(MCP로 `save true`를 줘도). 새 액터만 저장된다 — 반영됐는지는 git으로 확인.

**환경**
- **편집기: Rider** (VS 2026 업데이트가 WebView2에서 깨짐). UE5.8용 **.NET 10 런타임 필요**. 프로젝트 재생성: `Build.bat -projectfiles -project=…`.
- **종료 시 D3D11 크래시** (Intel UHD 770 iGPU, SM6 미지원 폴백) — 작업엔 무해, `Close Without Sending`. 근본 해결은 외장 GPU.
- `GroundZ`는 레벨마다 맞춰야 한다 (평면 테스트 맵 ≈ 210, 마을 맵 ≈ 930). 못 맞히면 유닛이 가라앉는다.

---

## 6. ❓ 미해결 설계 결정 (`combat_class_design.md` §8)

교전 결과 모델 세부, 클래스별 수치(방어 확률·크리 배율·선후딜), 백어택 각도·방어무시, MP 수치, Defend 효과, 전직 트리/강림 상세, 지휘관 유형 수치, 불복종 확률 곡선, 충돌 판정 방식 — **P0 재미검증하며 튜닝**.

추가로 쌓인 것:
- 턴테이블 수치(`turnMax` 2.0 / `turnRate` 1.0)가 맞는 템포인가.
- 턴 카메라 연출을 언제 띄울지 — 모든 유닛? 선택 안 한 유닛만? 화면 밖일 때만?
- 시체를 전투 내내 남길 것인가 — 지금은 남는다(래그돌 상태로). 수가 쌓이면 물리 비용과 시야 가림이 문제가 될 수 있다. 일정 시간 뒤 가라앉히기/지우기, 또는 N구 넘으면 오래된 것부터 정리 등.
- 방향별 사망 연출을 할 것인가 — 하려면 Sim의 `OnDeath` 시그니처부터 바꿔야 한다(§1).
