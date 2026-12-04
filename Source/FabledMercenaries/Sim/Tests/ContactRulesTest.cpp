// 접촉 교전 규칙(combat_class_design.md §7) 동작 확인 — Sim만 떼어내 돌린다.
//
// Sim은 엔진 비의존이라 UE 없이 컴파일·실행된다. 에디터를 닫고 풀 빌드하는 왕복 없이
// 전투 규칙이 실제로 발동하는지 그 자리에서 확인할 수 있다 — 그게 이 폴더의 존재 이유다.
// 실행: 같은 폴더의 RunSimTests.ps1
//
// ⚠️ 이 파일은 UE 모듈 안에 있다. UBT는 모듈 폴더의 모든 .cpp를 빌드에 넣으므로,
//    FM_SIM_STANDALONE_TEST가 정의되지 않은 UE 빌드에서는 **파일 전체가 비어 있어야** 한다
//    (안 그러면 main()이 둘이 되고 UE 빌드가 깨진다). 테스트 코드를 이 가드 밖에 쓰지 말 것.
#ifdef FM_SIM_STANDALONE_TEST

#include "../CombatSim.h"
#include "../AIBrain.h"
#include <cstdio>
#include <cmath>
#include <memory>

static int g_fail = 0;
static void Check(bool ok, const char* what)
{
	printf("  [%s] %s\n", ok ? "OK" : "FAIL", what);
	if (!ok) ++g_fail;
}

static constexpr float DT = 1.f / 60.f;

// 게이지·턴테이블을 우회해 명령을 직접 설치한다 (Unit의 current/executing이 public이라 가능).
// 테스트가 지휘관 게이지 충전을 기다리지 않아도 된다.
static void ForceMove(CombatSim& sim, uint64_t id, Vec3 to)
{
	Unit* u = sim.GetUnit(id);
	u->current = Command{};
	u->current.type = CommandType::Move;
	u->current.waypoints.push_back(to);
	u->curWaypoint = 0;
	u->executing = true;
	u->execGauge = 0.f;
}

static void ForceAttack(CombatSim& sim, uint64_t id, uint64_t targetId)
{
	Unit* u = sim.GetUnit(id);
	u->current = Command{};
	u->current.type = CommandType::Attack;
	u->current.targetId = targetId;
	u->executing = true;
	u->execGauge = 0.f;
	u->attackFired = false;
}

// ── T1. 방어 태세 적에게 밀고 들어가면 반격뎀 + 스턴 + 명령 해제 ──
// 전사의 패링(50%)이 반격을 막을 수 있으므로, 수치 검증용으로는 스킬을 비운다.
static void T1_ShieldCounter()
{
	printf("T1 방패 반격\n");
	CombatSim sim;
	sim.AddCommander(1); sim.AddCommander(2);
	sim.AddUnit(10, 1, Faction::Player,  Class::Warrior, Vec3{ 0.f, 0.f, 0.f });
	sim.AddUnit(20, 2, Faction::Hostile, Class::Tanker,  Vec3{ 200.f, 0.f, 0.f });

	Unit* w = sim.GetUnit(10);
	Unit* t = sim.GetUnit(20);
	t->defendStance = true;              // 자리 잡은 탱커
	w->skills.clear();                   // 패링 제거 — 반격이 확정적으로 들어오게

	const float hp0 = w->hp;
	ForceMove(sim, 10, Vec3{ 400.f, 0.f, 0.f });   // 탱커를 관통해 지나가려 한다

	// 반격이 걸리는 '그 틱'의 상태를 잡는다. 뒤에 가서 보면 쿨다운이 이미 녹아 있다.
	float hitHp = -1.f, hitStun = -1.f, hitCd = -1.f, hitAtX = -1.f;
	bool  wasExecuting = true;
	for (int i = 0; i < 120; ++i)
	{
		sim.Tick(DT);
		if (hitCd < 0.f && w->contactCd > 0.f)
		{
			hitHp = w->hp; hitStun = w->stunRemaining; hitCd = w->contactCd;
			hitAtX = w->pos.x; wasExecuting = w->executing;
		}
	}

	Check(hitCd > 0.f, "반격이 발동했다");
	if (hitCd < 0.f) return;

	printf("    접촉 x=%.1f (탱커 200, 반경합 78) / hp %.1f -> %.1f / stun %.2f / cd %.2f\n",
		hitAtX, hp0, hitHp, hitStun, hitCd);

	Check(std::fabs(hitHp - (hp0 - 9.f)) < 0.01f, "반격뎀 = 탱커 공격력 18 x 0.5 = 9");
	Check(std::fabs(hitStun - 0.5f) < 0.02f,      "스턴 0.5초");
	Check(!wasExecuting,                          "이동 명령이 해제됐다");
	Check(hitAtX > 120.f && hitAtX < 135.f,       "몸이 닿는 거리에서 터졌다 (반경합 78)");

	// 쿨다운 안에서는 또 안 맞는다
	const float hpAfter = w->hp;
	w->stunRemaining = 0.f;
	w->contactCd = 0.9f;                                  // 아직 쿨 중 (CONTACT_CD = 1.0)
	ForceMove(sim, 10, Vec3{ 400.f, 0.f, 0.f });
	for (int i = 0; i < 18; ++i) sim.Tick(DT);            // 0.3초
	Check(w->hp == hpAfter, "쿨다운 중엔 반격이 또 들어오지 않는다");
}

// ── T2. 누가 반격 대상인가 ──
static void T2_WhoGetsCountered()
{
	printf("T2 아군·원거리\n");
	auto CounteredBy = [](Faction f, Class pusher) -> bool
	{
		CombatSim sim;
		sim.AddCommander(1); sim.AddCommander(2);
		sim.AddUnit(10, 1, Faction::Player, pusher,        Vec3{ 0.f, 0.f, 0.f });
		sim.AddUnit(20, (f == Faction::Player ? 1 : 2), f, Class::Tanker, Vec3{ 200.f, 0.f, 0.f });
		sim.GetUnit(20)->defendStance = true;
		// 브레인을 떼어 반격 외의 피해원을 없앤다 — hp가 줄었다 = 반격을 맞았다.
		// (contactCd로는 못 본다: 암살자의 회피도 같은 쿨다운을 쓴다)
		sim.GetUnit(20)->brain = nullptr;
		sim.GetUnit(10)->brain = nullptr;
		sim.GetUnit(10)->skills.clear();
		const float hp0 = sim.GetUnit(10)->hp;
		ForceMove(sim, 10, Vec3{ 400.f, 0.f, 0.f });
		for (int i = 0; i < 120; ++i)
		{
			sim.Tick(DT);
			if (sim.GetUnit(10)->hp < hp0) return true;
		}
		return false;
	};

	Check(CounteredBy(Faction::Hostile, Class::Warrior),   "적 방패 → 전사는 반격당한다 (대조군)");
	Check(!CounteredBy(Faction::Player,  Class::Warrior),  "아군 방패에는 반격당하지 않는다");
	Check(!CounteredBy(Faction::Hostile, Class::Archer),   "궁수는 밀치고 전진하지 않으므로 반격 대상이 아니다");
	Check(!CounteredBy(Faction::Hostile, Class::Assassin), "암살자도 아니다 — 밀지 않고 물러난다 (§7)");
}

// ── T3. 밀치고 전진 — 브루저는 겹쳐도 걸음을 거의 그대로 먹는다 ──
// 클래스마다 이속이 달라 전진 거리를 그냥 비교하면 안 된다 → '의도한 한 걸음 중 몇 %를 실제로 갔나'로 본다.
static void T3_PushThrough()
{
	printf("T3 밀치고 전진\n");
	auto StepRatio = [](Class pusher) -> float
	{
		CombatSim sim;
		sim.AddCommander(1); sim.AddCommander(2);
		sim.AddUnit(10, 1, Faction::Player,  pusher,      Vec3{ 0.f, 0.f, 0.f });
		sim.AddUnit(20, 2, Faction::Hostile, Class::Mage, Vec3{ 60.f, 0.f, 0.f });  // 이미 겹친 상태
		const float step = sim.GetUnit(10)->moveSpeed * DT;
		ForceMove(sim, 10, Vec3{ 400.f, 0.f, 0.f });
		sim.Tick(DT);
		return sim.GetUnit(10)->pos.x / step;
	};

	const float warrior = StepRatio(Class::Warrior);
	const float tanker  = StepRatio(Class::Tanker);
	const float archer  = StepRatio(Class::Archer);
	printf("    의도한 한 걸음 중 실제 전진: 전사 %.0f%% / 탱커 %.0f%% / 궁수 %.0f%%\n",
		warrior * 100.f, tanker * 100.f, archer * 100.f);
	Check(warrior > archer, "전사가 궁수보다 덜 밀려 더 전진한다");
	Check(tanker  > archer, "탱커도 마찬가지");
}

// ── T4. 방어 태세 공격 둔화가 실제로 적용되나 (attackSlow 1.8) ──
// 선결 버그: preD/postD를 계산만 해 두고 비교는 u.attackPreDelay로 해서 둔화가 죽어 있었다.
static void T4_StanceAttackSlow()
{
	printf("T4 방어 태세 공격 둔화\n");
	auto FirstSwing = [](bool stance) -> float
	{
		CombatSim sim;
		sim.AddCommander(1); sim.AddCommander(2);
		sim.AddUnit(10, 1, Faction::Player,  Class::Tanker, Vec3{ 0.f, 0.f, 0.f });
		sim.AddUnit(20, 2, Faction::Hostile, Class::Mage,   Vec3{ 100.f, 0.f, 0.f });
		sim.GetUnit(20)->hp = 9999.f;                 // 한 방에 안 죽게
		sim.GetUnit(20)->skills.clear();              // 마법사가 끼어들지 않게
		sim.GetUnit(10)->defendStance = stance;

		bool fired = false;
		sim.OnAttackFired = [&](uint64_t) { fired = true; };

		ForceAttack(sim, 10, 20);
		for (int i = 0; i < 300; ++i)
		{
			sim.Tick(DT);
			if (fired) return (i + 1) * DT;
		}
		return -1.f;
	};

	const float normal = FirstSwing(false);
	const float slowed = FirstSwing(true);
	printf("    선딜: 평소 %.3f초 / 방어 태세 %.3f초 (탱커 기본 0.5초 x attackSlow 1.8 = 0.9초)\n", normal, slowed);
	Check(normal > 0.f && std::fabs(normal - 0.5f) < 0.03f, "평소 선딜 = 0.5초");
	Check(slowed > 0.f && std::fabs(slowed - 0.9f) < 0.03f, "방어 태세 선딜 = 0.9초 (둔화가 적용된다)");
}

// ── T5. TankBrain의 방어 태세가 깜빡이지 않는다 (선결 버그) ──
// Defend는 토글 + 1틱 완료라, '수행 중인가'로 재발급을 막으면 매 프레임 켜고 끄기를 반복했다.
// 구 코드 실측: 120틱 중 ON 60틱 / 전환 120회.
static void T5_StanceNoFlicker()
{
	printf("T5 방어 태세 깜빡임\n");
	CombatSim sim;
	sim.AddCommander(1); sim.AddCommander(2);
	// 탱커 + 보호할 후방 아군(마법사) + 멀리 있는 적 → 탱커는 자리를 잡고 방어 태세로 들어가야 한다
	sim.AddUnit(10, 1, Faction::Player,  Class::Tanker, Vec3{ 150.f, 0.f, 0.f }, std::make_unique<TankBrain>());
	sim.AddUnit(11, 1, Faction::Player,  Class::Mage,   Vec3{ 0.f, 0.f, 0.f });
	sim.AddUnit(20, 2, Faction::Hostile, Class::Archer, Vec3{ 2000.f, 0.f, 0.f });
	sim.GetUnit(20)->brain = nullptr;    // 적은 가만히 있게

	for (int i = 0; i < 300; ++i) sim.Tick(DT);   // 자리 잡을 시간

	int on = 0, flips = 0;
	bool prev = sim.GetUnit(10)->defendStance;
	for (int i = 0; i < 120; ++i)                 // 2초간 관찰
	{
		sim.Tick(DT);
		const bool now = sim.GetUnit(10)->defendStance;
		if (now) ++on;
		if (now != prev) ++flips;
		prev = now;
	}
	printf("    120틱 중 방어 태세 ON %d틱 / 전환 %d회\n", on, flips);
	Check(on >= 115, "방어 태세가 계속 켜져 있다 (예전엔 절반만 켜졌다)");
	Check(flips <= 1, "매 프레임 토글되지 않는다");
}

// ── T6. 암살자는 적 몸에 막히면 회피 후 대기한다 — 관통하지 않는다 (§7) ──
static void T6_AssassinEvade()
{
	printf("T6 암살자 회피 후 대기\n");

	// (가) 길을 막은 적(노리던 대상이 아닌 몸)과 닿으면 물러나고 명령을 버린다.
	//      브레인은 떼어 둔다 — 다음 틱에 새 명령을 내리면 '대기'를 볼 수 없다
	//      (실제 전투에서는 GuardBrain이 바로 재교전한다 — §7 미정 항목)
	CombatSim sim;
	sim.AddCommander(1); sim.AddCommander(2);
	sim.AddUnit(10, 1, Faction::Player,  Class::Assassin, Vec3{ 0.f,   0.f, 0.f });
	sim.AddUnit(20, 2, Faction::Hostile, Class::Mage,     Vec3{ 150.f, 0.f, 0.f });
	Unit* a = sim.GetUnit(10);
	Unit* m = sim.GetUnit(20);
	a->brain = nullptr;
	m->brain = nullptr;
	m->skills.clear();

	ForceMove(sim, 10, Vec3{ 400.f, 0.f, 0.f });   // 마법사를 지나 가려 한다
	Command reserve; reserve.type = CommandType::Move;
	reserve.waypoints.push_back(Vec3{ 600.f, 0.f, 0.f });
	a->reserveQueue.push_back(reserve);            // 예약까지 비우는지 보려고 하나 걸어 둔다

	const float want  = a->bodyRadius + m->bodyRadius;
	const float reach = a->attackRange;          // 근접 사거리 120 — 이 밖으로 물러나야 한다
	float  distAt = -1.f;
	bool   stillExec = true;
	size_t reserves  = 99;

	// 물러나기는 '한 틱 순간이동'이 아니라 몇 프레임에 걸친 이동이어야 한다 →
	// 회피가 시작된 뒤의 한 틱 최대 이동량과 걸린 틱 수를 같이 본다
	int   evadeTicks = 0;
	float maxStep    = 0.f;
	Vec3  prev       = a->pos;
	for (int i = 0; i < 300; ++i)
	{
		sim.Tick(DT);
		const float step = (a->pos - prev).Length();
		prev = a->pos;

		if (distAt < 0.f && a->contactCd > 0.f)
		{
			distAt    = (a->pos - m->pos).Length();
			stillExec = a->executing;
			reserves  = a->reserveQueue.size();
		}
		if (distAt > 0.f && a->evadeRemaining > 0.f) { ++evadeTicks; if (step > maxStep) maxStep = step; }
	}
	const float distEnd = (a->pos - m->pos).Length();
	printf("    접촉 순간 거리 %.1f → 물러난 뒤 %.1f (반경합 %.0f / 근접 사거리 %.0f) / 암살자 x=%.1f, 마법사 x=%.1f / executing=%d 예약=%d\n",
		distAt, distEnd, want, reach, a->pos.x, m->pos.x, (int)stillExec, (int)reserves);
	printf("    물러나기: %d틱에 걸침 / 한 틱 최대 %.2fcm (이속 360 x 1.5 x dt = 9.0cm)\n",
		evadeTicks, maxStep);

	Check(distAt > 0.f,            "막힌 몸과 접촉했다 (관통하지 않는다)");
	Check(distEnd > want + 39.f,   "겹침을 풀고 물러났다 (회피)");
	Check(distEnd > reach,         "근접 공격이 닿지 않는 거리까지 물러났다");
	Check(a->pos.x < m->pos.x,     "앞으로 뚫지 않고 뒤로 물러났다");
	Check(!stillExec,              "수행 중인 명령을 버렸다 (대기)");
	Check(reserves == 0,           "예약 명령까지 비웠다 (해제가 아니라 취소)");
	Check(evadeTicks >= 5,         "한 틱에 순간이동하지 않는다 (여러 프레임에 걸쳐 민다)");
	Check(maxStep < 20.f,          "한 틱 이동량이 걸음 수준이다");

	// (나) 대조군 — 전사는 같은 상황에서 밀고 들어간다
	CombatSim sim2;
	sim2.AddCommander(1); sim2.AddCommander(2);
	sim2.AddUnit(10, 1, Faction::Player,  Class::Warrior, Vec3{ 0.f,   0.f, 0.f });
	sim2.AddUnit(20, 2, Faction::Hostile, Class::Mage,    Vec3{ 150.f, 0.f, 0.f });
	sim2.GetUnit(10)->brain = nullptr;
	sim2.GetUnit(20)->brain = nullptr;
	sim2.GetUnit(20)->skills.clear();
	ForceMove(sim2, 10, Vec3{ 400.f, 0.f, 0.f });
	for (int i = 0; i < 300; ++i) sim2.Tick(DT);
	printf("    전사 300틱 후 x=%.1f / 밀려난 마법사 x=%.1f (출발 150)\n",
		sim2.GetUnit(10)->pos.x, sim2.GetUnit(20)->pos.x);
	Check(sim2.GetUnit(10)->pos.x > 300.f, "전사는 몸에 막혀도 밀고 전진한다 (대조군)");
	Check(sim2.GetUnit(20)->pos.x > 200.f, "막은 몸이 앞으로 밀려났다");

	// (다) 노리던 대상 본인과 겹친 건 회피 대상이 아니다 — 물러나면 공격이 성립하지 않는다
	CombatSim sim3;
	sim3.AddCommander(1); sim3.AddCommander(2);
	sim3.AddUnit(10, 1, Faction::Player,  Class::Assassin, Vec3{ 0.f,  0.f, 0.f });
	sim3.AddUnit(20, 2, Faction::Hostile, Class::Mage,     Vec3{ 40.f, 0.f, 0.f });   // 깊이 겹침
	Unit* a3 = sim3.GetUnit(10);
	Unit* m3 = sim3.GetUnit(20);
	a3->brain = nullptr; m3->brain = nullptr;
	m3->hp = 9999.f; m3->skills.clear();
	ForceAttack(sim3, 10, 20);
	bool evadedOwnTarget = false;
	for (int i = 0; i < 30; ++i)
	{
		sim3.Tick(DT);
		if (a3->contactCd > 0.f) evadedOwnTarget = true;
	}
	Check(!evadedOwnTarget, "노리던 대상에게서는 물러나지 않는다");

	// (라) 물러난 자리는 사거리 밖이므로 GuardBrain도 다시 달려들지 않는다 — '대기'가 유지된다.
	//      (가)와 달리 브레인을 그대로 둔다: 실제 전투에서 멈춰 있는지가 이 규칙의 목적이다
	CombatSim sim4;
	sim4.AddCommander(1); sim4.AddCommander(2);
	sim4.AddUnit(10, 1, Faction::Player,  Class::Assassin, Vec3{ 0.f,   0.f, 0.f },
		std::make_unique<GuardBrain>());
	sim4.AddUnit(20, 2, Faction::Hostile, Class::Mage,     Vec3{ 150.f, 0.f, 0.f });
	Unit* a4 = sim4.GetUnit(10);
	Unit* m4 = sim4.GetUnit(20);
	m4->brain = nullptr;                 // 막은 쪽은 가만히 (마법사 사거리 600은 이 규칙 밖이다)
	m4->skills.clear();
	ForceMove(sim4, 10, Vec3{ 400.f, 0.f, 0.f });

	int reengaged = 0;
	bool evaded4 = false;
	for (int i = 0; i < 300; ++i)
	{
		sim4.Tick(DT);
		if (!evaded4 && a4->contactCd > 0.f) { evaded4 = true; continue; }
		if (evaded4 && a4->executing) ++reengaged;   // 회피 뒤에 다시 명령을 들었다 = 재교전
	}
	const float d4 = (a4->pos - m4->pos).Length();
	printf("    브레인 그대로: 회피 %d / 회피 후 재교전 %d틱 / 최종 거리 %.1f\n",
		(int)evaded4, reengaged, d4);
	Check(evaded4,          "브레인이 붙어 있어도 회피한다");
	Check(reengaged == 0,   "물러난 자리가 사거리 밖이라 다시 달려들지 않는다 (대기 유지)");
}

// ── T7. 암살자는 등 뒤로 돌아가 찌른다 (백스탭) ──
static void T7_Backstab()
{
	printf("T7 백스탭\n");
	// 대상은 +X를 보고 있고, 암살자는 그 정면(+X쪽)에서 출발한다 → 돌아가야 후면이 된다
	auto FirstHit = [](Class attacker, bool* outCrit, float* outTime)
	{
		CombatSim sim;
		sim.AddCommander(1); sim.AddCommander(2);
		sim.AddUnit(10, 1, Faction::Player,  attacker,    Vec3{ 300.f, 0.f, 0.f });
		sim.AddUnit(20, 2, Faction::Hostile, Class::Mage, Vec3{ 0.f, 0.f, 0.f });
		Unit* t = sim.GetUnit(20);
		t->hp = 9999.f;                      // 한 방에 안 죽게
		t->skills.clear();                   // 회피/반격 없이
		t->facing = Vec3{ 1.f, 0.f, 0.f };   // +X(암살자 쪽)를 본다
		t->brain = nullptr;                  // 가만히 있게 — facing이 흔들리면 판정이 흐려진다

		bool crit = false; float when = -1.f;
		sim.OnDamaged = [&](uint64_t, float, bool fromBehind, bool)
		{
			if (when < 0.f) { crit = fromBehind; }
		};

		ForceAttack(sim, 10, 20);
		for (int i = 0; i < 600; ++i)
		{
			sim.Tick(DT);
			if (when < 0.f && t->hp < 9999.f) { when = (i + 1) * DT; break; }
		}
		*outCrit = crit; *outTime = when;
	};

	bool wCrit = false, aCrit = false; float wT = -1.f, aT = -1.f;
	FirstHit(Class::Warrior,  &wCrit, &wT);
	FirstHit(Class::Assassin, &aCrit, &aT);
	printf("    첫 타격: 전사 %.2f초 후면=%d / 암살자 %.2f초 후면=%d\n", wT, (int)wCrit, aT, (int)aCrit);

	Check(wT > 0.f && !wCrit, "전사는 정면으로 그냥 찌른다 (대조군)");
	Check(aT > 0.f && aCrit,  "암살자의 첫 타격은 후면이다 (백스탭)");
	Check(aT > wT,            "뒤로 돌아가는 시간을 쓴다");
}

// ── T8. 대상이 나를 공격 중이면 정면이라도 찌른다 (무한 선회 방지) ──
static void T8_NoEndlessCircling()
{
	printf("T8 무한 선회 방지\n");
	CombatSim sim;
	sim.AddCommander(1); sim.AddCommander(2);
	sim.AddUnit(10, 1, Faction::Player,  Class::Assassin, Vec3{ 100.f, 0.f, 0.f });
	sim.AddUnit(20, 2, Faction::Hostile, Class::Warrior,  Vec3{ 0.f, 0.f, 0.f });
	Unit* a = sim.GetUnit(10);
	Unit* t = sim.GetUnit(20);
	t->hp = 9999.f; t->skills.clear(); t->brain = nullptr;
	a->skills.clear();

	ForceAttack(sim, 10, 20);
	ForceAttack(sim, 20, 10);            // 서로 공격 — 대상이 계속 나를 바라본다

	float when = -1.f;
	for (int i = 0; i < 600; ++i)
	{
		sim.Tick(DT);
		if (t->hp < 9999.f) { when = (i + 1) * DT; break; }
	}
	printf("    첫 타격 %.2f초 (암살자 선딜 0.3초)\n", when);
	Check(when > 0.f && when < 1.0f, "맴돌지 않고 바로 찌른다");
}

// ── T9. 기습 — 정면은 그 자리에서 즉시 대응, 등 뒤는 한 대 맞고 대응 ──
static void T9_AmbushResponse()
{
	printf("T9 기습 대응\n");

	// 방어자는 +X를 보고 가만히 선다(GuardBrain). 공격자를 앞/뒤에 놓고 '대응 시점'과
	// '제자리를 지키는가'(마중 나가지 않는가)를 본다.
	auto Run = [](float attackerX, int* outRespond, int* outHit, float* outMoved)
	{
		CombatSim sim;
		sim.AddCommander(1); sim.AddCommander(2);
		sim.AddUnit(10, 1, Faction::Player,  Class::Warrior, Vec3{ 0.f, 0.f, 0.f },
			std::make_unique<GuardBrain>());
		sim.AddUnit(20, 2, Faction::Hostile, Class::Warrior, Vec3{ attackerX, 0.f, 0.f });
		Unit* d = sim.GetUnit(10);
		d->facing = Vec3{ 1.f, 0.f, 0.f };   // +X를 본다
		d->skills.clear();                   // 패링으로 한 방이 사라지면 '맞은 시점'이 흐려진다
		d->hp = 9999.f;                      // 끝까지 살아 있게
		sim.GetUnit(20)->brain = nullptr;    // 공격자는 명령만 수행(사람이 조종하는 셈)
		ForceAttack(sim, 20, 10);

		const float hp0  = d->hp;
		const Vec3  pos0 = d->pos;
		*outRespond = -1; *outHit = -1; *outMoved = 0.f;
		for (int i = 1; i <= 600; ++i)
		{
			sim.Tick(DT);
			const float moved = (d->pos - pos0).Length();
			if (moved > *outMoved) *outMoved = moved;             // 제자리를 벗어난 최대 거리
			if (*outHit     < 0 && d->hp < hp0)  *outHit     = i;
			if (*outRespond < 0 && d->executing) *outRespond = i;
			if (*outHit > 0 && *outRespond > 0) break;
		}
	};

	int   fRespond = -1, fHit = -1, bRespond = -1, bHit = -1;
	float fMoved = 0.f, bMoved = 0.f;
	Run( 200.f, &fRespond, &fHit, &fMoved);   // 정면(+X)에서 걸어온다 (사거리 120 밖에서 출발)
	Run(-200.f, &bRespond, &bHit, &bMoved);   // 등 뒤(-X)에서 걸어온다
	printf("    정면: 대응 %d틱 / 피격 %d틱 / 움직인 거리 %.2fcm    등 뒤: 대응 %d틱 / 피격 %d틱 / 움직인 거리 %.2fcm\n",
		fRespond, fHit, fMoved, bRespond, bHit, bMoved);

	Check(fRespond > 0,             "정면의 적이 사거리에 들어오면 대응한다");
	Check(fHit > fRespond,          "정면은 맞기 전에 이미 대응을 시작했다");
	Check(fMoved < 0.01f,           "정면 — 마중 나가지 않는다 (제자리)");
	Check(bRespond > 0 && bHit > 0, "등 뒤에서도 결국 대응한다");
	Check(bRespond > bHit,          "등 뒤는 한 대 맞은 뒤에야 대응한다");
	Check(bMoved < 0.01f,           "등 뒤 — 맞고 나서도 제자리에서 대응한다");

	// 앞뒤로 둘러싸였을 때 — 뒤의 적이 더 가깝다는 이유로 '보이는' 앞의 적까지 무시하면 안 된다
	CombatSim sim;
	sim.AddCommander(1); sim.AddCommander(2);
	sim.AddUnit(10, 1, Faction::Player,  Class::Warrior, Vec3{ 0.f, 0.f, 0.f },
		std::make_unique<GuardBrain>());
	sim.AddUnit(20, 2, Faction::Hostile, Class::Warrior, Vec3{ -80.f, 0.f, 0.f });   // 등 뒤, 가깝다
	sim.AddUnit(30, 2, Faction::Hostile, Class::Warrior, Vec3{ 100.f, 0.f, 0.f });   // 정면, 멀다
	Unit* d = sim.GetUnit(10);
	d->facing = Vec3{ 1.f, 0.f, 0.f };
	sim.GetUnit(20)->brain = nullptr;
	sim.GetUnit(30)->brain = nullptr;
	sim.Tick(DT);
	printf("    앞뒤 포위 → 고른 대상 #%d (등 뒤 #20 80cm / 정면 #30 100cm, 둘 다 사거리 120 안)\n",
		(int)d->current.targetId);
	Check(d->executing && d->current.targetId == 30, "뒤가 더 가까워도 보이는 정면의 적에게 대응한다");
}

// ── T10. 접촉 교전 통지 — 화면·로그가 쓸 콜백이 실제로 한 번씩 온다 ──
static void T10_ContactCallbacks()
{
	printf("T10 접촉 통지\n");

	// (가) 방패 반격 — 받아친 쪽/밀고 들어온 쪽 id가 그대로 오고, 스턴 통지도 같이 온다
	{
		CombatSim sim;
		sim.AddCommander(1); sim.AddCommander(2);
		sim.AddUnit(10, 1, Faction::Player,  Class::Warrior, Vec3{ 0.f, 0.f, 0.f });
		sim.AddUnit(20, 2, Faction::Hostile, Class::Tanker,  Vec3{ 200.f, 0.f, 0.f });
		Unit* w = sim.GetUnit(10);
		Unit* t = sim.GetUnit(20);
		t->defendStance = true;
		t->brain = nullptr;
		w->brain = nullptr;      // 반격 뒤에 다시 달려들지 않게 — 통지 횟수를 세는 테스트다
		w->skills.clear();       // 패링으로 반격이 지워지면 스턴 통지까지 안 온다

		int counters = 0, stuns = 0;
		uint64_t blocker = 0, pusher = 0, stunned = 0;
		float stunSec = 0.f;
		sim.OnContactCounter = [&](uint64_t b, uint64_t p) { ++counters; blocker = b; pusher = p; };
		sim.OnStunned        = [&](uint64_t id, float s)   { ++stuns; stunned = id; stunSec = s; };

		ForceMove(sim, 10, Vec3{ 400.f, 0.f, 0.f });
		for (int i = 0; i < 120; ++i) sim.Tick(DT);

		printf("    반격 통지 %d회 (받아친 #%d ← 밀고 들어온 #%d) / 스턴 통지 %d회 (#%d, %.2f초)\n",
			counters, (int)blocker, (int)pusher, stuns, (int)stunned, stunSec);
		Check(counters == 1,                        "반격 통지가 한 번 온다");
		Check(blocker == 20 && pusher == 10,        "받아친 쪽·밀고 들어온 쪽 id가 맞다");
		Check(stuns == 1 && stunned == 10,          "스턴 통지가 밀고 들어온 쪽에 온다");
		Check(stunSec > 0.49f && stunSec < 0.51f,   "스턴 시간(0.5초)도 같이 온다");
	}

	// (나) 암살자 회피 — 물러난 쪽/막은 쪽 id
	{
		CombatSim sim;
		sim.AddCommander(1); sim.AddCommander(2);
		sim.AddUnit(10, 1, Faction::Player,  Class::Assassin, Vec3{ 0.f,   0.f, 0.f });
		sim.AddUnit(20, 2, Faction::Hostile, Class::Mage,     Vec3{ 150.f, 0.f, 0.f });
		sim.GetUnit(10)->brain = nullptr;
		sim.GetUnit(20)->brain = nullptr;
		sim.GetUnit(20)->skills.clear();

		int evades = 0;
		uint64_t who = 0, blk = 0;
		sim.OnEvade = [&](uint64_t id, uint64_t b) { ++evades; who = id; blk = b; };

		ForceMove(sim, 10, Vec3{ 400.f, 0.f, 0.f });
		for (int i = 0; i < 300; ++i) sim.Tick(DT);

		printf("    회피 통지 %d회 (물러난 #%d ← 막은 #%d)\n", evades, (int)who, (int)blk);
		Check(evades == 1,                 "회피 통지가 한 번 온다");
		Check(who == 10 && blk == 20,      "물러난 쪽·막은 쪽 id가 맞다");
	}
}

int main()
{
	T1_ShieldCounter();
	T2_WhoGetsCountered();
	T3_PushThrough();
	T4_StanceAttackSlow();
	T5_StanceNoFlicker();
	T6_AssassinEvade();
	T7_Backstab();
	T8_NoEndlessCircling();
	T9_AmbushResponse();
	T10_ContactCallbacks();
	printf("\n%s (실패 %d개)\n", g_fail ? "실패 있음" : "전부 통과", g_fail);
	return g_fail ? 1 : 0;
}

#endif // FM_SIM_STANDALONE_TEST
