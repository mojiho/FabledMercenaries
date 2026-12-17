#pragma once

#include <cstdint>			// uint32_t, uint64_t
#include <memory>			// std::unique_ptr
#include <unordered_map>	// std::unordered_map
#include <functional>		// std::function
#include <vector>			// std::vector

#include "Vec3.h"
#include "Command.h"
#include "Unit.h"
#include "Commander.h"
#include "Projectile.h"
#include "Item.h"
#include "NavGrid.h"

enum class CommandResult { Accepted, Rejected, Queued, Cancelled, Disobeyed };

class CombatSim
{
public:	// 등록 — brain 기본 null(=사람 조종). AI면 구체 Brain을 move로 넘김.
	Unit& AddUnit(uint64_t id, uint64_t ownerId, Faction faction, Class cls, const Vec3& pos, std::unique_ptr<Brain> brain = nullptr); // 클래스(이속/스킬) 주입. Brain은 move로 소유권 이전.
	Commander& AddCommander(uint64_t playerId, CommanderType type = CommanderType::Command); // Commander id는 외부에서 발급, Sim은 단순 등록만.
	Unit* GetUnit(uint64_t id);		// Unit id로 검색, 없으면 null

	// 유닛 제거 — 전투 종료 시 용병/적을 필드에서 내린다(탐험맵엔 지휘관 아바타만 남음).
	// 지휘관 usedCost를 되돌리고, 이 유닛과 얽힌 발사체를 무효화한다.
	// 주의: Tick() 안에서 호출하지 말 것(_units 순회 중 제거 = 이터레이터 무효화).
	bool RemoveUnit(uint64_t id);

	// 장비 적용 — AddUnit 직후 1회. 공격력/최대체력에 장비 보너스를 더하고 체력도 같이 올린다.
	// (인덱스 = EquipSlot - 1, 0 = 빈 칸)
	void ApplyEquipment(uint64_t id, const uint32_t (&equip)[EQUIP_SLOT_COUNT]);

	//명령
	CommandResult IssueCommand(uint64_t unitId, Command cmd, bool reserve);	// Unit id로 명령 발급. Unit이 없으면 Rejected. Unit이 수행 중이면 Queued. 성공 시 Accepted.
	CommandResult CancelCommand(uint64_t unitId, uint32_t slotId);	// Unit id로 명령 취소. Unit이 없으면 Rejected. slotId가 없으면 Rejected. 성공 시 Cancelled.
	void CancelAllReserved(uint64_t unitId);	// Unit id로 예약 명령 전체 취소. Unit이 없으면 무시.

	void Tick(float dt);	// 시뮬레이션 진행. dt는 초 단위. 모든 Unit의 Brain.Decide 호출, 명령 수행 진행.

	// 상위(UE) 레이어 구독 — Sim은 애니를 모르고 이벤트만 통지
	std::function<void(uint64_t unitId, uint32_t slotId)>           OnCommandComplete; // 명령 완료
	std::function<void(uint64_t unitId)>                            OnAttackFired;     // 휘두름/발사 순간
	// 피격 리액션. damage는 방어/크리 배율이 모두 적용된 '실제로 깎인' 값 — 화면 팝업이 이 숫자를 띄운다
	std::function<void(uint64_t unitId, float damage, bool fromBehind, bool crit)> OnDamaged;
	// 막아냄 (피해 0). 어떤 방식으로 막았는지까지 넘긴다 — 패링/블록/회피를 따로 보여주기 위해
	std::function<void(uint64_t unitId, DefenseKind kind)>           OnDefended;
	std::function<void(uint64_t unitId)>                            OnDeath;           // 사망
	std::function<void(uint64_t unitId, SkillType type)>           OnSkillCast;        // 스킬 시전

	// ---------- 접촉 교전 통지 (§7) ----------
	// 피해·스턴 자체는 OnDamaged/OnStunned로 따로 가고, 이 둘은 '무슨 일이 벌어졌나'를 알린다.
	// 없으면 화면엔 데미지 숫자만 떠서 방패에 막힌 건지 그냥 맞은 건지 구분이 안 된다.

	/** 방패에 부딪혀 반격당했다 — blockerId가 밀고 들어온 pusherId를 받아쳤다 */
	std::function<void(uint64_t blockerId, uint64_t pusherId)>      OnContactCounter;

	/** 길이 막혀 물러났다 — unitId가 blockerId에게 막혀 회피했다(암살자) */
	std::function<void(uint64_t unitId, uint64_t blockerId)>        OnEvade;

	/** 행동 불가에 걸렸다(초). 접촉 반격·돌진 충돌 양쪽에서 온다 */
	std::function<void(uint64_t unitId, float seconds)>             OnStunned;

	/**
	 * 이동 중 맞아 밀려났다(§4) — seconds는 밀리는 데 걸리는 시간, bFromBehind는 맞은 방향.
	 *
	 * 화면 쪽은 이걸 받아 **피격 모션**을 재생한다. 애니 상태(`GetActionState`)로는 안 되는데,
	 * 밀리는 동안은 '이동'으로 보고하기 때문이다(암살자 회피와 같은 상태를 쓴다 — 거기선
	 * 물러나는 방향을 보고 달리는 게 맞다). 피격 모션은 슬롯 몬타주로 애님 그래프를 덮는다.
	 */
	std::function<void(uint64_t unitId, float seconds, bool bFromBehind)> OnKnockback;

	// ---------- 지형 ----------

	/**
	 * 장애물 격자 주입. null이면 '장애물 없음'으로 동작한다(격자를 넣기 전과 완전히 같다).
	 * 소유권은 호출자에게 남는다 — 레벨이 살아 있는 동안 격자도 살아 있어야 한다.
	 * 레벨을 넘어갈 때는 반드시 다시 주입하거나 null로 비울 것.
	 */
	void SetNavGrid(const NavGrid* nav) { _nav = nav; }
	const NavGrid* Nav() const { return _nav; }

	/** 사선이 비었는가. 격자가 없으면 항상 true — 공격/스킬이 벽을 통과하지 않게 */
	bool HasLineOfSight(const Vec3& from, const Vec3& to) const;

	/**
	 * self가 target에게 사선을 확보할 수 있는 '가장 가까운 자리'를 찾는다.
	 *
	 * 없으면 false — 호출부는 예전처럼 대상 쪽으로 접근하면 된다.
	 * 이게 없으면 사거리 700짜리 궁수가 벽에 가렸을 때 대상 위치로 직진해서,
	 * 벽을 빙 돌아 적 코앞까지 걸어간 다음 쏜다. 사거리를 통째로 버리는 셈이다.
	 *
	 * 조건: 걸을 수 있는 칸 / 거기서 대상이 사거리 안 / 대상까지 사선이 트임 /
	 *       지금 자리에서 똑바로 걸어갈 수 있음(우회가 필요한 자리는 고르지 않는다 —
	 *       벽 반대편 칸을 골라 놓고 한참 돌아가는 동작을 막는다).
	 */
	bool FindVantagePoint(const Unit& self, const Unit& target, Vec3& out) const;

	// 읽기 전용 (렌더가 pos 등 조회)
	const std::unordered_map<uint64_t, Unit>& Units() const { return _units; }

	Unit* FindNearestHostile(const Unit& self);   // 살아있는 다른 진영 중 최근접 (없으면 nullptr)

	/**
	 * fromPos가 target의 후면인가 — ResolveHit의 후면 크리 판정과 같은 식을 쓴다.
	 * public인 이유: Brain도 '등 뒤에서 걸어온 싸움'을 같은 기준으로 봐야 한다(GuardBrain).
	 */
	static bool IsBehindTarget(const Vec3& fromPos, const Unit& target);

	/** 근접은 어차피 붙어야 한다 — 사거리가 이보다 긴 유닛을 '원거리'로 본다(근접 120 / 힐러 500 / 마법사 600 / 궁수 700) */
	static constexpr float RANGED_MIN_RANGE = 250.f;

	/**
	 * '원거리 유닛'인가 — 제자리에서 멀리 때릴 수 있는 쪽.
	 *
	 * ⚠️ `Unit::ranged`(투사체를 날리고 조준이 필요한가)와 **다르다**: 마법사는 `ranged = false`인데
	 * 사거리가 600이고, 힐러도 500이다. 그래서 '원거리냐'를 플래그로 물으면 안 된다.
	 * 자동 반격 금지(`GuardBrain`)와 사격 자리 찾기가 같은 선을 봐야 하므로 정의를 여기 하나로 둔다.
	 */
	static bool IsRangedUnit(const Unit& u) { return u.attackRange >= RANGED_MIN_RANGE; }

	const std::vector<Projectile>& Projectiles() const { return _projectiles; }  // 발사체(화살/투사체) 목록

private:
	uint32_t NewSlot() { return ++_slotGen; }  // slotId 발급기. 0은 예약 안 된 명령용.

	/** 방어 롤(성공 시 쿨다운 시작). @return 막아낸 방식, None이면 못 막음 */
	DefenseKind TryDefend(Unit& defender);
	float    Rand01();                    // 결정적 난수 [0,1)
	uint32_t _rng = 2463534242u;          // 난수 시드(고정 → 재현 가능)

	std::unordered_map<uint64_t, Unit>      _units;       // Unit id → Unit 값 보관(Unit은 이동전용)
	std::unordered_map<uint64_t, Commander> _commanders;  // per-player 게이지
	uint32_t _slotGen = 0;

	bool _aiIssuing = false;   // 브레인 의사결정 중 = AI 명령 → 게이지/불복종 면제(반격은 자원 무소모)

	// 튜닝 상수(1차값 — P0에서 조정)
	static constexpr float ISSUE_COST    = 1.0f;   // 명령 1회 발행 비용
	static constexpr float EXEC_RATE     = 1.0f;   // execGauge 진행/초 (선/후딜 타이머 속도)
	static constexpr float CRIT_MULT     = 2.0f;   // 후면 크리 배율 (암살자는 후속에 더 크게)
	static constexpr float DEFEND_BLOCK_CHANCE = 0.85f; // 방어 태세 시 막을 확률(쿨다운 무시)
	static constexpr float FOCUS_RATE          = 25.f;  // 정신집중 MP 충전/초 (mpMax 100 → 4초)
	static constexpr float CHARGE_STUN = 0.8f;
	std::vector<Projectile> _projectiles;		// 발사체(화살/투사체) 목록
	uint32_t _projGen = 0;	// 발사체 id 발급기
	static constexpr float DISOBEY_SLOPE = 1.0f;   // 코스트 초과비율당 불복종 증가
	static constexpr float DISOBEY_MAX   = 0.75f;  // 불복종 확률 상한

	// ---------- 지형 (내부) ----------
	const NavGrid* _nav = nullptr;                 // 소유하지 않는다. null = 장애물 없음

	static constexpr float REPATH_INTERVAL = 0.4f; // 추격 경로 재탐색 간격(초). 매 틱 A*는 너무 비싸다

	/** Move 명령의 요청 지점들을 격자 경로로 치환. 격자가 없으면 그대로 둔다 */
	void BuildPath(const Unit& u, Command& cmd) const;

	/** 장애물을 고려한 한 걸음의 '도착 위치'. 막히면 벽을 따라 미끄러지고, 완전히 막히면 제자리 */
	Vec3 ResolveStep(const Unit& u, const Vec3& desired) const;

	/** from→to 직선에서 걸어서 갈 수 있는 마지막 지점 (돌진이 벽을 뚫지 않게) */
	Vec3 LastWalkableAlong(const Vec3& from, const Vec3& to) const;

	/** 움직이는 목표를 향해 한 걸음. 직선이 막혔으면 우회 경로를 깔아 따라간다 */
	void ChaseStep(Unit& u, const Vec3& goal, float dt);

	/** 새 명령을 설치할 때 지난 명령의 이동 흔적(우회 경로·끼임 타이머)을 지운다 */
	static void ResetNavState(Unit& u);

	// ---------- 몸 겹침 ----------

	/**
	 * 겹친 유닛을 서로 밀어낸다. 명령 수행이 '끝난 뒤' 한 번 돈다.
	 *
	 * 결정성을 위해 두 가지를 지킨다:
	 *  - id 순으로 순회한다 (_units는 unordered_map이라 순회 순서가 보장되지 않는다)
	 *  - 밀림량을 전부 모은 뒤 한 번에 적용한다 (먼저 처리된 쪽이 유리해지지 않게)
	 * 둘 중 하나라도 빠지면 같은 입력에서 서버와 클라의 좌표가 갈린다.
	 */
	void SeparateUnits(float dt);

	// ---------- 접촉 교전 (combat_class_design.md §7) ----------

	/**
	 * 접촉 교전 규칙 — '밀치고 전진' 중인 근접 브루저가 **방어 태세인 적**과 몸이 닿으면
	 * 반격 데미지 + 짧은 스턴 → 현재 명령 해제. (방패에 부딪힌 셈)
	 *
	 * 겹침 해소(SeparateUnits) **전에** 돈다 — 막 부딪힌 순간의 겹침을 봐야 한다.
	 * 뒤에 두면 이미 떼어 놓은 좌표를 보게 되어 접촉을 놓친다.
	 */
	void ResolveContacts(float dt);

	/** pusher가 blocker의 방패에 부딪혔을 때. 조건이 안 맞으면 아무 일도 하지 않는다 */
	void TryShieldCounter(Unit& pusher, Unit& blocker);

	/**
	 * 지금 '밀치고 전진' 중인가 — 근접 브루저(전사/탱커)가 이동/접근 명령을 수행 중일 때.
	 * 밀어내기 질량 배수(SeparateUnits)와 반격 판정(ResolveContacts)이 같은 기준을 쓴다.
	 */
	static bool IsPushingThrough(const Unit& u);

	/**
	 * 암살자가 접근(이동/접근공격) 중인가 — 접촉 시 '회피 후 대기' 규칙의 대상(§7).
	 * 멈춰 있을 때의 접촉은 그냥 밀어내기로 푼다(가만히 선 유닛이 저절로 물러나면 안 된다).
	 */
	static bool IsAssassinOnApproach(const Unit& u);

	/**
	 * 암살자가 앞을 막은 적과 닿았을 때 — **물러나고(회피) 대기 상태가 된다**(§7).
	 * 전사/탱커처럼 밀고 들어가지도, 몸을 통과하지도 않는다: 진형에 막히면 다음 지시를 기다린다.
	 * 노리던 대상 본인과의 접촉은 제외한다(찌르려던 상대에게서 물러날 이유가 없다).
	 */
	void TryAssassinEvade(Unit& assassin, Unit& blocker);

	/** 예약까지 비우고 선다 — '명령 취소'(§7 상급). 해제(ReleaseCommand)와 달리 큐를 남기지 않는다 */
	static void CancelAndStop(Unit& u);

	// 후면 접근 지점 = 대상 등 뒤로 '사거리 × 이 값'. 사거리(암살자 120) 안쪽이어야 도착 즉시 찌른다
	static constexpr float BACKSTAB_APPROACH = 0.7f;

	// 등 뒤로 돌 때 한 틱에 앞서 찍는 각도(라디안, 60°). 몸을 직선으로 지나갈 수 없으니
	// 반경 BACKSTAB_APPROACH×사거리 원을 따라 돈다. 크면 성급히 파고들고, 작으면 느릿하게 돈다
	static constexpr float BACKSTAB_ARC = 1.0471976f;

	/**
	 * 회피로 물러설 거리 = 자기 근접 사거리 × 이 배수 → **근접 공격이 닿지 않는 자리**.
	 *
	 * 겹침만 푸는 정도(반경합 60 + 여유 40 = 100cm)로는 근접 사거리(120) 안이라, 물러난 그 자리에서
	 * 바로 다시 맞붙는다 — 물러난 의미가 없다(2026-12-04 플레이 판단). 사거리에서 파생시키는 이유는
	 * 클래스 수치를 고쳐도 따라오게 하려는 것. 근접 사거리는 전사·탱커·암살자가 모두 120이라
	 * '내 사거리 밖'이 곧 '상대 근접도 못 닿는 거리'다(원거리는 당연히 계속 쏠 수 있다).
	 */
	static constexpr float EVADE_RANGE_MARGIN = 1.15f;

	// 위 거리의 하한 — 사거리가 아무리 짧아도 최소 이만큼은 몸에서 떨어진다(cm 단위, 반경합에 더한다)
	static constexpr float EVADE_CLEARANCE = 40.f;

	// 물러나는 속도 = 이속 × 이 배수. 암살자(360)면 540cm/s → 138cm를 0.26초(약 15프레임)에.
	// 올리면 튕기듯 빠지고, 1보다 낮추면 평소 달리기보다 느려 '물러난다'로 안 읽힌다
	static constexpr float EVADE_SPEED_MULT = 1.5f;

	// 이동 중 피격 넉백 — 밀리는 거리(cm)와 속도(cm/s).
	// 사거리에서 파생시키지 않는다: 궁수(700)에게 맞을 때 700cm를 날아가게 된다.
	// 거리는 몸 반경합(전사끼리 68)보다 충분히 커야 '맞고 튕겨 나갔다'로 읽히고,
	// 속도는 회피(이속×1.5 = 540)보다 빨라야 맞은 느낌이 난다 — 둘을 같이 보고 조절할 것.
	// 2026-12-07 플레이 판단으로 100 → **200**(한 걸음은 너무 짧았다). 900이면 60프레임에서
	// 한 틱 15cm, 200cm를 13프레임(0.22초)에 간다 — 근접 사거리 120보다 멀리 떨어진다.
	static constexpr float KNOCKBACK_DIST  = 200.f;
	static constexpr float KNOCKBACK_SPEED = 900.f;

	/**
	 * 넉백 끝 자리는 때린 놈의 `attackRange × 이 배수` 밖이어야 한다(암살자 회피의
	 * `EVADE_RANGE_MARGIN`과 같은 역할 — 경계에 딱 서면 한 걸음에 다시 사거리 안이다).
	 * 고정 거리(200)로 모자랄 때만 거리를 늘리며, 최대 `KNOCKBACK_DIST × 2`까지만 늘린다 —
	 * 사거리가 긴 근접 유닛이 생기면 한 대에 화면 밖으로 날아가지 않게.
	 */
	static constexpr float KNOCKBACK_RANGE_MARGIN = 1.15f;

	/**
	 * 경직(`Unit::staggerRemaining`) — 이동 중 피격/막아냄 뒤 짧게 명령 수행·Brain 판단을 멈춘다.
	 * 없으면 막아낸 경우(피해·넉백 없음) 그대로 달려 저지선을 뚫고, 넉백 도중 다시 클릭하면 밀림이 사라진다.
	 */
	static constexpr float STAGGER_ON_HIT   = 0.40f;  // 이동 중 피격 → 경직(넉백 0.22초 + 휘청)
	static constexpr float STAGGER_ON_BLOCK = 0.25f;  // 이동 중 막아냄 → 경직(피해·넉백은 없다)
	
	/**
	 * 근접 평타 판정 호 — 휘두르는 순간 대상이 swingDir 기준 이 각도 안에 있어야 맞는다.
	 * cos 0.5 = 좌우 60°(전체 120°). 선딜 동안 옆을 지나쳐 호 밖으로 나가면 헛친다.
	 */
	static constexpr float SWING_ARC_COS = 0.5f;
	
	/**
	 * 방어 태세의 근거가 되는 액티브 방어 스킬. 없으면 null.
	 *
	 * `defendStance`는 Defend 명령으로 누구나 켤 수 있지만, 막아낼 스킬이 없으면
	 * TryDefend도 아무것도 막지 못한다 — 반격도 같은 기준이어야 한다(= 방패가 없다).
	 * 클래스를 직접 비교하지 않는 이유: 방어기는 ClassStats가 아니라 Skill로 관리한다(§3).
	 */
	static const Skill* ActiveDefense(const Unit& u);

	/** 현재 명령을 '완료'가 아닌 사유로 끊는다(스턴 등). 예약은 남겨 둔다 */
	void ReleaseCommand(Unit& u);

	/** 완료/해제 공통 뒤처리 — 예약이 있으면 승격, 없으면 Idle. 양쪽이 갈리지 않게 한 곳에 */
	static void AdvanceCommand(Unit& u);

	static constexpr float PUSH_THROUGH_MASS    = 4.0f;  // 밀치고 전진 중의 질량 배수(진형을 비집고 들어간다)
	static constexpr float CONTACT_COUNTER_MULT = 0.5f;  // 반격 데미지 = 방어자 공격력 × 이 값 (휘두름이 아니라 방패 충돌)
	static constexpr float CONTACT_STUN         = 0.5f;  // 반격 스턴(초) — 설계 문서 §7의 "약 0.5초"
	static constexpr float CONTACT_CD           = 1.0f;  // 같은 유닛이 또 반격당하기까지(초)

	static constexpr float PUSH_RATE      = 0.6f;   // 겹친 양의 몇 할을 이번 틱에 떼어낼지 (1=즉시, 떨림)
	static constexpr float STUCK_GIVEUP   = 1.2f;   // 이 시간 동안 나아가지 못하면 이동 포기(초)
	static constexpr float STUCK_PROGRESS = 0.3f;   // 한 걸음의 이 비율도 못 줄였으면 '못 나아갔다'
	static constexpr float PROJ_HIT_MIN   = 30.f;   // 발사체 피격 반경의 하한 (몸이 얇아도 이만큼은 맞는다)

	static constexpr float VANTAGE_INTERVAL  = 0.4f;  // 사격 자리 재탐색 간격(초)
	static constexpr int   VANTAGE_MAX_RING  = 10;    // 자기 칸에서 이 칸 수까지만 (10칸 = 500cm)

	// 밀어내기용 스크래치 — 매 틱 할당하지 않게 멤버로 들고 있는다
	std::vector<Unit*> _pushList;
	std::vector<Vec3>  _pushDelta;

	/**
	 * 피격 처리 — 방어/크리 판정, HP 감소, 사망 처리. @return **true면 이 피격으로 죽었다**.
	 *
	 * @param bMovingHitRule '이동 중 피격' 규칙(§4)을 적용할지 — 크리 배율 **과** 넉백·정지가
	 *        이 한 플래그에 같이 묶인다(사용자 규칙이 "크리 맞고 밀리고 멈춘다" 한 덩어리다).
	 *        기본값 false — 근접 평타만 true로 부른다:
	 *        - 투사체·범위 피해까지 켜면 화살 한 발, 메테오 한 방에 진형 전체의 이동이 끊긴다.
	 *        - 방패 반격은 **밀고 들어온 쪽이 정의상 이동 중**이라, 켜면 반격이 항상 크리가 되어
	 *          §7에서 튜닝한 0.5배(9)가 조용히 18로 둔갑한다. 넉백도 안 건다(스턴·해제가 이미 걸린다).
	 * @param attackerId 때린 유닛의 id(모르면 0 — 투사체·범위 피해). **안전장치**: 맞은 쪽이
	 *        지금 이 공격자를 노리고 있으면(`current.targetId == attackerId`) 이동 중 피격 규칙을
	 *        적용하지 않는다 — 치려던 상대에게 밀려나면 교전이 영원히 성립하지 않는다
	 *        (암살자 회피의 '노리던 대상 예외'(§7)와 같은 취지).
	 */
	bool ResolveHit(Unit& target, const Vec3& fromPos, float damage,
		bool bMovingHitRule = false, uint64_t attackerId = 0);
	
	/**
	* 밀려나는 중인 유닛을 **몇 프레임에 걸쳐** 민다(`Unit::pushRemaining`).
	* 심는 쪽은 방향·거리·속도만 두고, 실제 이동은 여기서 나눠 한다 — 한 틱에 옮기면 순간이동으로 보인다.
	* 벽에 막히면 그 자리에서 끝내고, 새 명령이 들어오면 명령이 이긴다.
	*/
	void DrivePushback(float dt);

	/**
	 * 밀려나는 상태를 심는다 — `dir`(정규화) 쪽으로 dist만큼 speed로 민다.
	 *
	 * @param lookPos 다 밀린 뒤 바라볼 지점(막은 놈 / 때린 놈의 위치).
	 * @param bLookWhilePushed 밀리는 동안에도 가는 방향을 볼지 — 회피는 true, 넉백은 false.
	 */
	void StartPushback(Unit& u, const Vec3& dir, const Vec3& lookPos,
		float dist, float speed, bool bLookWhilePushed);

	/**
	 * `fromPos`에서 멀어지는 방향(정규화).
	 *
	 * 좌표가 완전히 겹쳐 방향을 못 뽑으면 id로 고정 각도를 만든다 — 난수를 쓰면 `_rng`가 돌아가
	 * 같은 입력에서 서버와 전투 판정(방어/불복종)까지 갈린다. @param saltId 섞을 상대 id(없으면 0).
	 */
	static Vec3 AwayDir(const Unit& u, const Vec3& fromPos, uint64_t saltId);

	/**
	 * 넉백 방향·거리를 정한다. 방향은 **때린 놈이 휘두른 방향**(`Unit::swingDir` — 선딜 시작 때 겨눈 쪽,
	 * 2026-12-15 플레이 판단 "넉백은 상대가 때리는 방향")이다.
	 *
	 *  - 맞는 순간의 `내 위치 - 때린 놈 위치`로 뽑으면 안 된다: 선딜 동안 달려온 유닛은 이미 지나쳐 있어
	 *    앞쪽이 나온다. 판정 호(`SWING_ARC_COS`) 안에서만 맞으므로 대상은 항상 swingDir 앞쪽에 있다 →
	 *    정면으로 달려들다 맞으면 뒤로, 도망치다 등을 맞으면 앞으로(어느 쪽이든 때린 놈에서 멀어진다).
	 *  - **사거리 밖 보장**: 끝 자리가 그 적의 `attackRange × KNOCKBACK_RANGE_MARGIN` 밖이 되도록
	 *    거리를 늘린다. 고정 거리만 쓰면 몸이 겹칠 만큼 깊이 파고든 상태에서 맞았을 때 다 밀린 뒤에도
	 *    여전히 사거리 안이라 그 자리에서 또 맞는다(암살자 회피가 같은 이유로 사거리에서 파생한다).
	 *
	 * @param attacker 때린 유닛(모르면 null — 그때는 고정 거리만 쓴다).
	 */
	void PlanKnockback(const Unit& target, const Unit* attacker, const Vec3& fromPos,
		uint64_t attackerId, Vec3& outDir, float& outDist) const;
	
	void ApplyAreaDamage(const Unit& caster, const Vec3& center, float radius, float damage);	// 범위 피해. center 반경 안의 '적'만, 거리는 평면(XY)으로 잰다
	void SpawnProjectile(Unit& owner, Unit& tartget, float damage, bool arc);						// 발사체 생성. owner=발사자, target=목표. Projectile 목록에 추가
	void UpdateProjectiles(float dt);								// 발사체 이동, 충돌 처리, 사망 처리


};
