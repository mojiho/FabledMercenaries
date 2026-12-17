#include "AIBrain.h"
#include "CombatSim.h"

static constexpr float GUARD_AGGRO = 300.f;   // 이 반경 안의 적에게만 자동 반격

void ChaseAttackBrain::Decide(CombatSim& sim, Unit& self, float dt)
{
	Unit* target = sim.FindNearestHostile(self);
	if (!target) return;

	float dist = (target->pos - self.pos).Length();
	// 사거리 안 → 공격
	if (dist <= self.attackRange)
	{
		bool attackingTarget = self.executing
			&& self.current.type == CommandType::Attack
			&& self.current.targetId == target->id;
		if (!attackingTarget)
		{
			Command atk; atk.type = CommandType::Attack; atk.targetId = target->id;
			sim.IssueCommand(self.id, atk, false);
		}
		return;
	}

	// 사거리 밖 — 돌진 시전 중이면 그대로 둠
	if (self.executing && self.current.type == CommandType::Skill) return;

	// 준비된 돌진 스킬(Active/Charge, 쿨0, MP충분) 있나?
	bool hasCharge = false;
	for (const auto& sk : self.skills)
		if (sk.category == SkillCategory::Active && sk.type == SkillType::Charge
			&& sk.cdRemaining <= 0.f && self.mp >= sk.mpCost)
		{
			hasCharge = true;
			break;
		}

	if (hasCharge)
	{
		// 돌진으로 거리 좁히기
		Command ch; ch.type = CommandType::Skill;
		ch.skillId  = (uint32_t)SkillType::Charge;
		ch.targetId = target->id;
		sim.IssueCommand(self.id, ch, false);
	}
	else if (!(self.executing && self.current.type == CommandType::Move))
	{
		// 돌진 못 쓰면 평범하게 접근
		Command mv; mv.type = CommandType::Move;
		mv.waypoints.push_back(target->pos);
		sim.IssueCommand(self.id, mv, false);
	}
}

void KiteBrain::Decide(CombatSim& sim, Unit& self, float dt)
{
	Unit* target = sim.FindNearestHostile(self);
	if (!target) return;

	float dist = (target->pos - self.pos).Length();
	const float kiteMin = 150.f;   // 이보다 가까우면 도망(밴드 하한)

	if (dist < kiteMin)
	{
		// 너무 가까움 → 적 반대 방향으로 도망 (이동 중이 아닐 때만 새로 발행)
		if (!(self.executing && self.current.type == CommandType::Move))
		{
			Vec3 away = (self.pos - target->pos).Normalized();
			Vec3 fleeTo = self.pos + away * 400.f;
			Command mv; mv.type = CommandType::Move; mv.waypoints.push_back(fleeTo);
			sim.IssueCommand(self.id, mv, false);
		}
	}
	else if (dist <= self.attackRange)
	{
		// 적정 거리(밴드 안) → 멈춰서 공격
		bool attackingTarget = self.executing
			&& self.current.type == CommandType::Attack
			&& self.current.targetId == target->id;
		if (!attackingTarget)
		{
			Command atk; atk.type = CommandType::Attack; atk.targetId = target->id;
			sim.IssueCommand(self.id, atk, false);
		}
	}
	else
	{
		// 너무 멀음 → 접근
		if (!(self.executing && self.current.type == CommandType::Move))
		{
			Command mv; mv.type = CommandType::Move; mv.waypoints.push_back(target->pos);
			sim.IssueCommand(self.id, mv, false);
		}
	}
}

void MageBrain::Decide(CombatSim& sim, Unit& self, float dt)
{
	Unit* target = sim.FindNearestHostile(self);
	if (!target) return;

	// 내 MagicBolt 스킬 찾기
	const Skill* bolt = nullptr;
	for (const auto& sk : self.skills)
		if (sk.category == SkillCategory::Active && sk.type == SkillType::MagicBolt) { bolt = &sk; break; }
	if (!bolt) return;

	// 시전/충전 중이면 그대로 유지
	if (self.executing && (self.current.type == CommandType::Skill || self.current.type == CommandType::Focus))
		return;

	// 벽에 가려 있으면 쏴도 마법탄이 벽에 박힌다 — 쿨과 MP만 버리므로 먼저 시야를 확보한다
	if (!sim.HasLineOfSight(self.pos, target->pos))
	{
		if (!(self.executing && self.current.type == CommandType::Move))
		{
			// 목적은 '시야 확보'지 '접근'이 아니다 — 대상 위치로 걸어가면 사거리 600을
			// 버리고 코앞까지 간다. 쏠 수 있는 가장 가까운 자리로 비켜선다.
			Vec3 spot;
			const bool bHasSpot = sim.FindVantagePoint(self, *target, spot);

			Command mv; mv.type = CommandType::Move;
			mv.waypoints.push_back(bHasSpot ? spot : target->pos);
			sim.IssueCommand(self.id, mv, false);
		}
		return;
	}

	if (bolt->cdRemaining <= 0.f && self.mp >= bolt->mpCost)
	{
		// 쿨 차고 MP 충분 → 마법탄
		Command c; c.type = CommandType::Skill;
		c.skillId = (uint32_t)SkillType::MagicBolt;
		c.targetId = target->id;
		sim.IssueCommand(self.id, c, false);
	}
	else if (self.mp < bolt->mpCost)
	{
		// MP 부족 → 정신집중(충전)
		Command f; f.type = CommandType::Focus;
		sim.IssueCommand(self.id, f, false);
	}
	// 쿨 도는 중(MP는 충분) → 대기
}


void HealerBrain::Decide(CombatSim& sim, Unit& self, float dt)
{
	// 내 Heal 스킬 찾기
	const Skill* heal = nullptr;
	for (const auto& sk : self.skills)
		if (sk.category == SkillCategory::Active && sk.type == SkillType::Heal) { heal = &sk; break; }
	if (!heal) return;

	// 시전/충전 중이면 유지
	if (self.executing && (self.current.type == CommandType::Skill || self.current.type == CommandType::Focus))
		return;

	// 가장 다친 아군(같은 진영, 살아있음, hp<maxHp) — 자신 포함, HP 비율 최저
	const Unit* patient = nullptr;
	float worst = 1.f;
	for (const auto& [id, u] : sim.Units())
	{
		if (!u.alive) continue;
		if (u.faction != self.faction) continue;
		if (u.hp >= u.maxHp) continue;
		float ratio = u.hp / u.maxHp;
		if (ratio < worst) { worst = ratio; patient = &u; }
	}

	if (patient && heal->cdRemaining <= 0.f && self.mp >= heal->mpCost)
	{
		Command c; c.type = CommandType::Skill;
		c.skillId = (uint32_t)SkillType::Heal;
		c.targetId = patient->id;
		sim.IssueCommand(self.id, c, false);     // 회복 시전
	}
	else if (self.mp < heal->mpCost)
	{
		Command f; f.type = CommandType::Focus;
		sim.IssueCommand(self.id, f, false);     // MP 부족 → 정신집중
	}
	// 다친 아군 없음 / 쿨 중 → 대기(후방 위치 유지)
}


void TankBrain::Decide(CombatSim& sim, Unit& self, float dt)
{
	Unit* enemy = sim.FindNearestHostile(self);
	if (!enemy) return;

	// 보호 대상: 같은 편 후방 직업(마법사/궁수/힐러) 중 적에게 가장 가까운(가장 위험한) 아군
	const Unit* protectee = nullptr;
	float nearestToEnemy = 0.f;
	for (const auto& [id, u] : sim.Units())
	{
		if (u.id == self.id)            continue;
		if (!u.alive)                   continue;
		if (u.faction != self.faction)  continue;
		if (u.unitClass != Class::Mage && u.unitClass != Class::Archer && u.unitClass != Class::Healer)
			continue;
		float d = (u.pos - enemy->pos).Length();
		if (!protectee || d < nearestToEnemy) { protectee = &u; nearestToEnemy = d; }
	}

	float distToEnemy = (enemy->pos - self.pos).Length();

	// 🔴 Defend는 '토글' 명령이고 한 틱에 완료된다(CombatSim). 그래서 '수행 중인가'로 재발급을 막으면
	//    다음 틱엔 이미 executing=false라 또 보내게 되고, 매 프레임 켜고 끄기를 반복한다
	//    (= 방어가 절반의 프레임만 걸린다). 반드시 '지금 켜져 있나'를 보고 필요할 때만 보낸다.
	//    또 방어 태세 중엔 Move가 막히므로(CombatSim의 Move 케이스) 자리를 옮기기 전에 먼저 꺼야 한다 —
	//    안 끄면 영원히 전진하지 못하는 Move 명령을 붙들고 선다.
	//    @return 이번 틱을 전환에 썼다(= 다른 명령은 다음 틱에)
	auto SetStance = [&](bool bOn) -> bool
	{
		if (self.defendStance == bOn) return false;
		Command d; d.type = CommandType::Defend;
		sim.IssueCommand(self.id, d, false);
		return true;
	};

	// (A) 후방 아군 없음 → 평범하게 돌격 공격
	if (!protectee)
	{
		if (distToEnemy <= self.attackRange)
		{
			bool atking = self.executing && self.current.type == CommandType::Attack
				&& self.current.targetId == enemy->id;
			if (!atking) { Command a; a.type = CommandType::Attack; a.targetId = enemy->id; sim.IssueCommand(self.id, a, false); }
		}
		else
		{
			// 보호 대상이 죽어 여기로 떨어졌을 수 있다 — 방어 태세가 남아 있으면 이동이 막힌다
			if (SetStance(false)) return;
			if (!(self.executing && self.current.type == CommandType::Move))
			{
				Command m; m.type = CommandType::Move; m.waypoints.push_back(enemy->pos);
				sim.IssueCommand(self.id, m, false);
			}
		}
		return;
	}

	// (B) 후방 아군 있음 → 그 앞(적 방향)을 막아선다
	const float GUARD_DIST = 150.f;   // 보호 대상에서 적 쪽으로 이만큼 앞에 선다
	Vec3 toEnemy = (enemy->pos - protectee->pos).Normalized();
	Vec3 guardPos = protectee->pos + toEnemy * GUARD_DIST;
	float distToGuard = (guardPos - self.pos).Length();

	if (distToEnemy <= self.attackRange)
	{
		// 적이 코앞 → 때려서 피킹(다이브 차단)
		bool atking = self.executing && self.current.type == CommandType::Attack
			&& self.current.targetId == enemy->id;
		if (!atking) { Command a; a.type = CommandType::Attack; a.targetId = enemy->id; sim.IssueCommand(self.id, a, false); }
	}
	else if (distToGuard > 40.f)
	{
		// 자리 이탈 → 보호 위치로 이동(투사체 몸빵 라인 형성). 태세를 먼저 푼다
		if (SetStance(false)) return;
		if (!(self.executing && self.current.type == CommandType::Move))
		{
			Command m; m.type = CommandType::Move; m.waypoints.push_back(guardPos);
			sim.IssueCommand(self.id, m, false);
		}
	}
	else
	{
		// 자리 잡음 → 방어 태세 유지(투사체/돌진/평타 흡수 + 밀고 들어온 적에게 반격)
		SetStance(true);
	}
}

void GuardBrain::Decide(CombatSim& sim, Unit& self, float dt)
{
	if (self.executing) return;                 // 플레이어 명령 수행 중 → 개입 안 함

	// 🔴 회피·넉백으로 밀려나는 중에는 끼어들지 않는다(§7·§4). 안 그러면 밀리기 시작한 다음 틱에
	//    브레인이 공격 명령을 내리고, 그 명령이 물러나기를 덮어서 **제자리에서 다시 맞붙는다**
	//    (실측: 재교전 78틱, 최종 거리 60cm). 다 빠진 뒤에 다시 판단한다 —
	//    그때는 사거리 밖이라 자동 반격 대상이 아니다. 플레이어 명령은 여전히 물러나기를 끊는다.
	if (self.pushRemaining > 0.f) return;

	// 맞고 휘청이는 중(경직)·스턴 중엔 판단하지 않는다 — 명령을 걸어도 수행은 안 되지만,
	// 걸리는 순간 DrivePushback이 '새 명령'으로 보고 밀림을 끊을 수 있다.
	if (self.staggerRemaining > 0.f || self.stunRemaining > 0.f) return;

	// 🔴 **원거리는 명령 없이 쏘지 않는다**(2026-12-07 플레이 판단). 자동 반격은 '몸이 닿는
	//    거리에서 어쩔 수 없이 받아치는 것'이고, 사거리 500~700짜리 유닛에겐 그 전제가 없다.
	//    넉백으로 서로 떨어져도 여전히 사거리 안에 담고 있어서 전장 전체가 저절로 교전 상태가 됐다.
	//    누구를 쏠지가 원거리의 전술 그 자체이므로 대상 지정(플레이어 명령)을 요구한다.
	//    ⚠️ `self.ranged`로 물으면 안 된다 — 마법사는 ranged=false인데 사거리가 600이다.
	if (CombatSim::IsRangedUnit(self)) return;

	// '지금 이 자리에서 때릴 수 있는 적'을 고른다 — 자동 반격은 **한 걸음도 움직이지 않는다**.
	// 전에는 어그로 반경(300) 안이면 걸어가서 붙었는데, 그러면 전투가 시작될 때 양쪽이 알아서
	// 마중 나와 뒤엉킨다. 붙어서 싸우는 건 플레이어 명령으로만 하게 한다(2026-12-04 플레이 판단).
	// 그래서 사거리(근접 120 / 궁수 700) **와** 어그로 반경을 모두 넘지 않아야 한다 —
	// 사거리만 보면 궁수·마법사가 전투 시작 직후 저 멀리서 알아서 쏘기 시작한다.
	//
	// 🔴 등 뒤의 적은 **보이지 않는다**: 아직 한 대도 안 맞았으면(alerted=false) 후방의 적은
	//    아예 세지 않는다 — 그래서 기습이 성립한다(정면이면 그 자리에서 즉시 대응, 후면이면
	//    한 대 맞고 나서 대응). 맞는 순간 ResolveHit이 alerted를 켜고 몸도 공격자 쪽으로 돌린다.
	//    최근접만 보면 안 된다: 뒤의 적이 더 가깝다는 이유로 앞의 적까지 무시하면
	//    둘러싸인 유닛이 가만히 서서 맞는다. 그래서 FindNearestHostile 대신 직접 훑는다.
	const Unit* pick = nullptr;
	float bestDist = 0.f;
	for (const auto& [id, u] : sim.Units())
	{
		if (u.id == self.id || !u.alive || u.faction == self.faction) continue;

		const float d = (u.pos - self.pos).Length();
		if (d > GUARD_AGGRO)     continue;                                 // 멀리 안 쫓아감
		if (d > self.attackRange) continue;                                // 걸어가지 않는다 — 제자리 사거리만
		if (!self.alerted && CombatSim::IsBehindTarget(u.pos, self)) continue;   // 등 뒤 — 못 봤다

		// 최근접, 같은 거리면 id 낮은 쪽. _units는 unordered_map이라 순회 순서가 보장되지
		// 않으므로 동률을 id로 끊어야 서버와 같은 대상을 고른다
		if (!pick || d < bestDist || (d == bestDist && u.id < pick->id)) { pick = &u; bestDist = d; }
	}
	if (!pick) return;

	Command atk;
	atk.type         = CommandType::Attack;
	atk.targetId     = pick->id;
	atk.holdPosition = true;                    // 제자리 — 사거리를 벗어나면 Sim이 명령을 놓는다
	sim.IssueCommand(self.id, atk, false);      // 사거리 안의 적에게 반격
}