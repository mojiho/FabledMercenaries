#include "CombatSim.h"
#include <algorithm>	// std::min
#include <utility>		// std::move
#include "Class.h"
#include "Item.h"

// ---------- 지형 보조 ----------

bool CombatSim::HasLineOfSight(const Vec3& from, const Vec3& to) const
{
	if (!_nav || !_nav->Valid()) return true; // 격자 없음 = 전부 트임
	return _nav->LineOfSight(from, to);
}

bool CombatSim::FindVantagePoint(const Unit& self, const Unit& target, Vec3& out) const
{
	if (!_nav || !_nav->Valid()) return false;
	if (!self.useNavGrid) return false;

	int cx = 0, cy = 0;
	_nav->WorldToCell(self.pos, cx, cy); // 격자 밖이면 클램프된 칸이 들어온다

	const int w = _nav->Width();
	const int h = _nav->Height();
	const float r2 = self.attackRange * self.attackRange;

	// 가까운 링부터 본다 — 처음 찾은 링이 '가장 가까운 자리'다.
	// 같은 링 안에서는 대상에 가까운 쪽, 그래도 같으면 칸 인덱스가 낮은 쪽을 고른다.
	// 이 타이브레이크가 없으면 같은 입력에서 서버와 다른 자리를 골라 위치가 갈린다.
	for (int ring = 1; ring <= VANTAGE_MAX_RING; ++ring)
	{
		bool bFound = false;
		Vec3 best{};
		float bestD2 = 0.f;
		int32_t bestIdx = 0;

		for (int dy = -ring; dy <= ring; ++dy)
			for (int dx = -ring; dx <= ring; ++dx)
			{
				// 링 테두리만 — 안쪽은 이전 링에서 이미 봤다
				const int ax = dx < 0 ? -dx : dx;
				const int ay = dy < 0 ? -dy : dy;
				if ((ax > ay ? ax : ay) != ring) continue;

				const int nx = cx + dx;
				const int ny = cy + dy;
				if (nx < 0 || ny < 0 || nx >= w || ny >= h) continue; // 격자 밖은 '열린 지형'이라
				if (!_nav->IsWalkable(nx, ny)) continue; // CellToWorld가 의미를 잃는다

				const Vec3 c = _nav->CellToWorld(nx, ny);
				const float ddx = target.pos.x - c.x;
				const float ddy = target.pos.y - c.y;
				const float d2 = ddx * ddx + ddy * ddy;

				if (d2 > r2) continue; // 거기 서도 사거리 밖
				if (!_nav->LineOfSight(c, target.pos)) continue; // 거기서도 가려짐
				if (!_nav->CanWalkStraight(self.pos, c)) continue; // 똑바로 못 가는 자리는 제외

				const int32_t idx = ny * w + nx;
				if (!bFound || d2 < bestD2 || (d2 == bestD2 && idx < bestIdx))
				{
					bFound = true;
					best = c;
					bestD2 = d2;
					bestIdx = idx;
				}
			}

		if (bFound)
		{
			best.z = self.pos.z; // z는 상위 레이어가 지형 높이로 다시 깐다
			out = best;
			return true;
		}
	}
	return false;
}

void CombatSim::ResetNavState(Unit& u)
{
	u.navPath.clear();
	u.navIndex = 0;
	u.repathTimer = 0.f;
	u.hasVantage = false;
	u.vantageTimer = 0.f;
	u.moveStuckTimer = 0.f;
	u.moveProgDist = -1.f; // 새 목표 — 지난 명령의 남은 거리와 비교하면 안 된다
}

void CombatSim::BuildPath(const Unit& u, Command& cmd) const
{
	if (!_nav || !_nav->Valid()) return; // 격자 없음 — 요청 경로를 그대로 쓴다
	if (!u.useNavGrid) return;
	if (cmd.waypoints.empty()) return;

	std::vector<Vec3> routed;
	routed.reserve(cmd.waypoints.size() * 2);

	Vec3 at = u.pos;
	std::vector<Vec3> leg;

	for (const Vec3& wp : cmd.waypoints)
	{
		if (!_nav->FindPath(at, wp, leg))
			break; // 여기부터 길이 없다 — 앞 구간까지만 살린다

		for (const Vec3& p : leg) routed.push_back(p);
		if (!leg.empty()) at = leg.back();
	}

	// 첫 구간부터 실패했으면(갈 수 있는 길이 아예 없는 목표) 요청 좌표를 그대로 둔다.
	// 유닛은 직선으로 밀고 들어가다 ResolveStep에 걸려 벽을 따라 미끄러지며 멈춘다 —
	// 명령을 통째로 버리면 플레이어 입장에선 클릭이 조용히 씹힌 것처럼 느껴진다.
	// (FindPath는 막힌 도착점을 이미 설 수 있는 칸으로 당겨 보므로, 여기까지 오면
	//  '설 수는 있지만 닿을 수 없는' 목표다 — 섬 건너편 같은 경우)
	if (!routed.empty()) cmd.waypoints = std::move(routed);
}

Vec3 CombatSim::ResolveStep(const Unit& u, const Vec3& desired) const
{
	// z는 Sim의 판정에 쓰이지 않는다(상위 레이어가 지형 높이로 다시 깐다) — 그대로 들고 간다
	const Vec3 want{desired.x, desired.y, u.pos.z};

	if (!_nav || !_nav->Valid()) return want;
	if (!u.useNavGrid) return want;
	if (_nav->IsWalkableAt(want)) return want;

	// 벽에 닿았다 — 축을 하나씩 떼어 미끄러진다.
	// 경로가 최신이면 거의 안 타지만, 추격처럼 직선으로 밀고 들어갈 때 벽에 끼는 걸 막아 준다.
	const Vec3 slideX{desired.x, u.pos.y, u.pos.z};
	if (_nav->IsWalkableAt(slideX)) return slideX;

	const Vec3 slideY{u.pos.x, desired.y, u.pos.z};
	if (_nav->IsWalkableAt(slideY)) return slideY;

	return u.pos; // 완전히 막힘 → 제자리
}

Vec3 CombatSim::LastWalkableAlong(const Vec3& from, const Vec3& to) const
{
	if (!_nav || !_nav->Valid()) return to;

	Vec3 d = to - from;
	d.z = 0.f;
	const float len = d.Length();
	if (len <= 0.f) return from;

	const Vec3 dir = d.Normalized();
	const float inc = _nav->CellSize() * 0.5f; // 반 칸씩 — 얇은 벽을 건너뛰지 않을 정도로 촘촘히

	Vec3 best = from;
	for (float t = inc; t <= len; t += inc)
	{
		Vec3 p = from + dir * t;
		p.z = from.z;
		if (!_nav->IsWalkableAt(p)) break;
		best = p;
	}
	return best;
}

void CombatSim::ChaseStep(Unit& u, const Vec3& goal, float dt)
{
	const float step = u.moveSpeed * dt;
	if (step <= 0.f) return;

	u.repathTimer -= dt;

	// 걸어서 똑바로 갈 수 있으면 A*를 돌리지 않는다 — 추격의 대부분이 여기서 끝난다
	const bool bStraight = !_nav || !_nav->Valid() || !u.useNavGrid
		|| _nav->CanWalkStraight(u.pos, goal);
	if (bStraight)
	{
		ResetNavState(u);

		Vec3 to = goal - u.pos;
		to.z = 0.f;
		const float d = to.Length();
		if (d <= 0.f) return;

		const Vec3 dir = to.Normalized();
		u.facing = dir;
		u.pos = ResolveStep(u, u.pos + dir * std::min(step, d));
		return;
	}

	// 우회가 필요하다. 대상이 움직이므로 간격을 두고 경로를 다시 깐다.
	if (u.navPath.empty() || u.navIndex >= (int)u.navPath.size() || u.repathTimer <= 0.f)
	{
		u.repathTimer = REPATH_INTERVAL; // 실패해도 간격은 둔다 — 매 틱 재시도하면 A*가 틱을 먹는다
		if (_nav->FindPath(u.pos, goal, u.navPath))
			u.navIndex = 0;
		else
		{
			u.navPath.clear();
			u.navIndex = 0;
			return; // 갈 길이 없다 — 이번 틱은 제자리
		}
	}

	if (u.navIndex >= (int)u.navPath.size()) return;

	Vec3 to = u.navPath[u.navIndex] - u.pos;
	to.z = 0.f;
	const float d = to.Length();

	if (d <= step)
	{
		u.pos = ResolveStep(u, u.navPath[u.navIndex]);
		u.navIndex++;
	}
	else
	{
		const Vec3 dir = to.Normalized();
		u.facing = dir;
		u.pos = ResolveStep(u, u.pos + dir * step);
	}
}

// ---------- 명령 진행 ----------

// 명령 완료/해제 공통 뒤처리. 한 곳에 모아 둬야 '완료'와 '해제'의 뒤처리가 갈리지 않는다
void CombatSim::AdvanceCommand(Unit& u)
{
	if (!u.reserveQueue.empty()) // 예약 승격
	{
		u.current = std::move(u.reserveQueue.front());
		u.reserveQueue.pop_front();
		u.execGauge = 0.f;
		u.curWaypoint = 0;
		u.executing = true;
		u.attackFired = false;
		ResetNavState(u);
	}
	else
	{
		u.executing = false; // Idle
	}
}

void CombatSim::ReleaseCommand(Unit& u)
{
	if (!u.executing) return;

	// OnCommandComplete는 부르지 않는다 — 완료가 아니라 끊긴 것이다.
	// (지금 UE 레이어는 이 이벤트를 무시하지만, 나중에 '완료' UI가 붙으면 거짓 신호가 된다)
	u.execGauge = 0.f;
	u.attackFired = false;
	AdvanceCommand(u);
}

// ---------- 접촉 교전 (combat_class_design.md §7) ----------

bool CombatSim::IsPushingThrough(const Unit& u)
{
	if (!u.alive || !u.executing) return false;
	if (u.stunRemaining > 0.f) return false;
	if (u.defendStance) return false; // 버티는 중 — 전진이 아니다

	// 근접 브루저만. 암살자는 막히면 물러나고(TryAssassinEvade, §7),
	// 원거리는 애초에 비집고 들어갈 일이 없다
	if (u.unitClass != Class::Warrior && u.unitClass != Class::Tanker) return false;

	// 대상에게 접근하는 중일 때만 — 제자리 시전/방어/정지는 전진이 아니다
	return u.current.type == CommandType::Move || u.current.type == CommandType::Attack;
}

bool CombatSim::IsAssassinOnApproach(const Unit& u)
{
	if (u.unitClass != Class::Assassin) return false;
	if (!u.alive || !u.executing) return false;
	if (u.stunRemaining > 0.f) return false;
	return u.current.type == CommandType::Move || u.current.type == CommandType::Attack;
}

void CombatSim::CancelAndStop(Unit& u)
{
	u.executing = false;
	u.execGauge = 0.f;
	u.attackFired = false;
	u.reserveQueue.clear(); // 예약까지 비운다 — 이게 '해제'와 '취소'의 차이다
	ResetNavState(u);
}

void CombatSim::TryAssassinEvade(Unit& assassin, Unit& blocker)
{
	if (!IsAssassinOnApproach(assassin)) return;
	if (!blocker.alive) return; // 반격에 죽었다 — 시체는 길을 막지 않는다
	if (assassin.pushRemaining > 0.f) return; // 이미 물러나는 중
	if (assassin.contactCd > 0.f) return; // 방금 회피했다 — 매 틱 튀지 않게

	// 노리던 대상 본인과 닿은 건 회피 대상이 아니다. 찌르려던 상대에게서 물러날 이유가 없고,
	// 물러나면 공격이 영원히 성립하지 않는다.
	// (보통은 사거리 120에서 때리므로 몸 반경(60)까지 붙지 않지만, 밀려서 겹칠 수 있다)
	if (assassin.current.type == CommandType::Attack
		&& assassin.current.targetId == blocker.id)
		return;

	assassin.contactCd = CONTACT_CD;

	// 물러날 목표 거리 — '근접 공격이 닿지 않는 자리'. 겹침만 푸는 정도로는 사거리 안이라
	// 그 자리에서 바로 다시 맞붙는다(= 물러난 의미가 없다).
	const float dx = assassin.pos.x - blocker.pos.x;
	const float dy = assassin.pos.y - blocker.pos.y;
	const float d = sqrtf(dx * dx + dy * dy);

	const float want = assassin.bodyRadius + blocker.bodyRadius;
	const float goalDist = std::max(want + EVADE_CLEARANCE, assassin.attackRange * EVADE_RANGE_MARGIN);

	// 여기서 옮기지 않고 '밀리는 중' 상태만 심는다 — 실제 이동은 DrivePushback이
	// 몇 프레임에 걸쳐 민다. 한 틱에 138cm를 옮기면 순간이동으로 보인다.
	// 회피는 제 발로 물러나는 것이므로 **가는 쪽을 보고** 달린다(넉백과 다른 점).
	StartPushback(assassin, AwayDir(assassin, blocker.pos, blocker.id), blocker.pos,
	              std::max(goalDist - d, 0.f), assassin.moveSpeed * EVADE_SPEED_MULT, /*bLookWhilePushed*/ true);

	if (OnEvade) OnEvade(assassin.id, blocker.id);

	// ── 대기 ── 진형에 막혔다 = 파고들기 실패. 예약까지 비우고 다음 지시를 기다린다
	CancelAndStop(assassin);
}

bool CombatSim::IsBehindTarget(const Vec3& fromPos, const Unit& target)
{
	return (fromPos - target.pos).Normalized().Dot(target.facing) < 0.f;
}

const Skill* CombatSim::ActiveDefense(const Unit& u)
{
	for (const auto& s : u.skills)
		if (s.category == SkillCategory::Active && s.type == SkillType::Defense)
			return &s;
	return nullptr;
}

void CombatSim::TryShieldCounter(Unit& pusher, Unit& blocker)
{
	if (!IsPushingThrough(pusher)) return;
	if (pusher.contactCd > 0.f) return; // 방금 받아쳤다 — 갈아버리지 않게
	if (!blocker.defendStance) return;
	if (!ActiveDefense(blocker)) return; // 방어 태세라도 막을 스킬이 없으면 방패가 아니다

	pusher.contactCd = CONTACT_CD;

	// 피해보다 먼저 알린다 — 화면·로그가 "방패! → 9 피해" 순서로 읽히게.
	// (반격이 패링으로 막혀도 '방패에 부딪혔다'는 사실은 그대로다)
	if (OnContactCounter) OnContactCounter(blocker.id, pusher.id);

	// 반격은 방어자의 공격력에서 파생한다 — 상수로 박으면 장비/클래스 변화를 안 따라간다.
	// 일반 피격과 같은 길(ResolveHit)로 보낸다: 밀고 들어온 쪽은 방패를 보고 있으므로 정면이고,
	// 전사라면 패링으로 받아칠 수 있다. 후면 크리·사망 처리도 공짜로 따라온다.
	const float dmg = blocker.attackDamage * CONTACT_COUNTER_MULT;
	if (ResolveHit(pusher, blocker.pos, dmg)) return; // 반격에 죽었다 — 스턴·해제는 의미 없음

	// 넉백
	// 예약은 남긴다 — 전부 버리는 '취소'는 상태이상 등급 체계가 생길 때 상급 쪽에서.
	pusher.stunRemaining = std::max(pusher.stunRemaining, CONTACT_STUN);
	if (OnStunned) OnStunned(pusher.id, CONTACT_STUN);
	ReleaseCommand(pusher);
}

Vec3 CombatSim::AwayDir(const Unit& u, const Vec3& fromPos, uint64_t saltId)
{
	const float dx = u.pos.x - fromPos.x;
	const float dy = u.pos.y - fromPos.y;
	const float d = sqrtf(dx * dx + dy * dy);
	if (d > 1e-4f) return Vec3{dx / d, dy / d, 0.f};

	// 좌표가 완전히 같다 — 방향을 뽑을 수 없다. id로 각도를 정해 고정적으로 흩는다
	const uint32_t h = (uint32_t)(u.id * 2654435761u) ^ (uint32_t)(saltId * 40503u);
	const float ang = (float)(h % 3600u) * 0.0017453293f;
	return Vec3{cosf(ang), sinf(ang), 0.f};
}

void CombatSim::PlanKnockback(const Unit& target, const Unit* attacker, const Vec3& fromPos,
                              uint64_t attackerId, Vec3& outDir, float& outDist) const
{
	outDist = KNOCKBACK_DIST;
	// 기본 방향 — **때린 놈이 휘두른 방향**(Unit::swingDir, 선딜 시작 때 겨눈 쪽).
	// 판정 호(SWING_ARC_COS) 안에서만 맞으므로 대상은 항상 이 방향의 앞쪽에 있다 →
	// 정면으로 달려들다 맞으면 뒤로, 도망치다 등을 맞으면 앞으로 밀린다(어느 쪽이든 때린 놈에서 멀어진다).
	// swingDir이 없으면(이론상 없음 — 방어용) 때린 놈에서 멀어지는 쪽
	outDir = (attacker && attacker->swingDir.Length() > 1e-4f)
		? attacker->swingDir
		: AwayDir(target, fromPos, attackerId);
	if (!attacker) return;      // 때린 놈을 모르면 보정 없이 고정 거리로 민다

	// ② 사거리 밖 보장 — 끝 자리가 R 밖이 되는 최소 거리 t를 구한다.
	//    |f + t·d| = R  →  t² + 2(f·d)t + (|f|² - R²) = 0, f = 내 위치 - 때린 놈 위치.
	//    타격 시점엔 |f| ≤ 사거리 ≤ R이므로 판별식은 항상 0 이상이고 양의 해가 하나 나온다.
	const float R = attacker->attackRange * KNOCKBACK_RANGE_MARGIN;
	const float fx = target.pos.x - attacker->pos.x;
	const float fy = target.pos.y - attacker->pos.y;
	const float fd = fx * outDir.x + fy * outDir.y;
	const float disc = fd * fd - (fx * fx + fy * fy - R * R);
	if (disc > 0.f)
	{
		const float need = -fd + sqrtf(disc);
		outDist = std::min(std::max(outDist, need), KNOCKBACK_DIST * 2.f);
	}
}

void CombatSim::StartPushback(Unit& u, const Vec3& dir, const Vec3& lookPos,
                              float dist, float speed, bool bLookWhilePushed)
{
	if (dist <= 0.f || speed <= 0.f) return;

	Vec3 d{dir.x, dir.y, 0.f};
	const float len = d.Length();
	if (len <= 1e-4f) return; // 방향이 없으면 밀지 않는다 — 호출부가 대체 방향을 준다

	u.pushDir = Vec3{d.x / len, d.y / len, 0.f};
	u.pushRemaining = dist;
	u.pushSpeed = speed;
	u.pushLookDir = bLookWhilePushed;

	// 다 밀린 뒤엔 때린 놈 / 막은 놈을 본다. 밀 방향의 반대가 아니라 **그 지점을 향해** 잡는다 —
	// 넉백은 밀 방향을 이동 방향에서 뽑으므로 둘이 더 이상 같은 선이 아니다
	Vec3 look{lookPos.x - u.pos.x, lookPos.y - u.pos.y, 0.f};
	const float lookLen = look.Length();
	u.pushFaceAfter = (lookLen > 1e-4f)
		                  ? Vec3{look.x / lookLen, look.y / lookLen, 0.f}
		                  : (u.pushDir * -1.f);
}

void CombatSim::DrivePushback(float dt)
{
	if (dt <= 0.f) return;

	// 유닛끼리 간섭하지 않는 패스다(각자 자기 방향으로만 움직이고 서로를 읽지 않는다) →
	// 순회 순서가 결과를 바꾸지 않으므로 id 정렬이 필요 없다. 겹침은 뒤의 SeparateUnits가 푼다.
	for (auto& [id, u] : _units)
	{
		if (u.pushRemaining <= 0.f) continue;

		// 죽거나 스턴에 걸리면 밀리기를 버린다 — 스턴 중에 미끄러지면 안 된다
		if (!u.alive || u.stunRemaining > 0.f)
		{
			u.pushRemaining = 0.f;
			continue;
		}

		// 새 명령이 들어왔으면 명령이 이긴다 — 플레이어가 다시 보낸 걸 밀기가 덮으면 안 된다.
		// 🔴 그래서 '밀고 멈추는' 쪽은 ReleaseCommand가 아니라 CancelAndStop을 써야 한다:
		//    ReleaseCommand는 안에서 AdvanceCommand를 부르고, 예약이 있으면 그 자리에서
		//    승격시켜 executing=true로 만든다 → 여기서 밀기가 즉시 0이 되어 한 프레임도 안 보인다.
		//    단, 경직 중엔 새 명령이 어차피 수행되지 않으므로 밀림을 끝까지 보여 준다 —
		//    안 그러면 넉백 0.22초 사이 다시 클릭하는 순간 밀림이 사라지고 그 자리에 선다.
		if (u.executing && u.staggerRemaining <= 0.f)
		{
			u.pushRemaining = 0.f;
			continue;
		}

		const float step = std::min(u.pushRemaining, u.pushSpeed * dt);
		const Vec3 before = u.pos;

		u.pos = ResolveStep(u, u.pos + u.pushDir * step);

		// 회피는 가는 쪽을 보고 달린다(이동 명령과 같은 규칙). 넉백은 자세를 그대로 둔다 —
		// 돌려 버리면 때린 놈을 등지고 돌아서서 날아가고, 피격 모션도 방향이 어긋난다
		if (u.pushLookDir) u.facing = u.pushDir;

		// 벽에 막혀 더 못 가면 거기서 끝낸다 — 안 그러면 벽에 비비며 남은 거리를 영원히 못 쓴다
		const float moved = (u.pos - before).Length();
		u.pushRemaining = (moved < step * 0.5f) ? 0.f : (u.pushRemaining - step);

		if (u.pushRemaining <= 0.f)
		{
			u.pushRemaining = 0.f;
			u.facing = u.pushFaceAfter; // 다 밀렸으면 때린 놈 / 막은 놈 쪽으로 돌아선다
		}
	}
}

void CombatSim::ResolveContacts(float dt)
{
	if (dt <= 0.f) return;

	// id 순으로 돈다. 반격이 방어 롤(Rand01)을 굴리므로 순회 순서가 결과를 바꾼다 —
	// _units는 unordered_map이라 순서 보장이 없고, 그대로 두면 서버와 좌표/판정이 갈린다.
	_pushList.clear();
	for (auto& [id, u] : _units)
		if (u.alive && u.bodyRadius > 0.f)
			_pushList.push_back(&u);

	if (_pushList.size() < 2) return;

	std::sort(_pushList.begin(), _pushList.end(),
	          [](const Unit* a, const Unit* b) { return a->id < b->id; });

	const size_t n = _pushList.size();
	for (size_t i = 0; i + 1 < n; ++i)
	{
		for (size_t j = i + 1; j < n; ++j)
		{
			Unit& a = *_pushList[i];
			Unit& b = *_pushList[j];

			if (!a.alive || !b.alive) continue; // 이 패스 안에서 반격에 죽을 수 있다
			if (a.faction == b.faction) continue; // 반격·회피는 적에게만 (아군 사이는 그냥 밀린다)

			const float want = a.bodyRadius + b.bodyRadius;
			const float dx = b.pos.x - a.pos.x;
			const float dy = b.pos.y - a.pos.y;
			if (dx * dx + dy * dy >= want * want) continue; // 안 닿음

			// 양쪽 다 본다 — 서로 방어 태세일 수도, 서로 밀고 들어올 수도 있다
			TryShieldCounter(a, b);
			TryShieldCounter(b, a);

			// 반격 '뒤에' 본다 — 반격으로 스턴/사망한 유닛은 회피하지 않는다(맞고 굳는 게 맞다).
			// (암살자는 IsPushingThrough가 아니라 반격 대상이 아니지만, 순서는 그대로 지킨다)
			TryAssassinEvade(a, b);
			TryAssassinEvade(b, a);
		}
	}
}

// ---------- 몸 겹침 ----------

void CombatSim::SeparateUnits(float dt)
{
	if (dt <= 0.f) return;

	// 시체는 자리를 차지하지 않는다 — 시신 위로 걸어간다.
	// 포인터를 들고 도는 게 안전한 이유: _units는 노드 기반(unordered_map)이라
	// 이 패스 안에서 삽입/삭제가 없으면 주소가 움직이지 않는다.
	_pushList.clear();
	for (auto& [id, u] : _units)
		if (u.alive && u.bodyRadius > 0.f)
			_pushList.push_back(&u);

	if (_pushList.size() < 2) return;

	std::sort(_pushList.begin(), _pushList.end(),
	          [](const Unit* a, const Unit* b) { return a->id < b->id; });

	const size_t n = _pushList.size();
	_pushDelta.assign(n, Vec3{0.f, 0.f, 0.f});

	// 전부 대 전부. 전장 유닛이 수십 명 규모라 이걸로 충분하다 —
	// 수백 명이 되면 격자 버킷으로 바꿀 자리가 여기다.
	for (size_t i = 0; i + 1 < n; ++i)
	{
		Unit& a = *_pushList[i];
		for (size_t j = i + 1; j < n; ++j)
		{
			Unit& b = *_pushList[j];

			const float want = a.bodyRadius + b.bodyRadius;
			const float dx = b.pos.x - a.pos.x;
			const float dy = b.pos.y - a.pos.y;
			const float d2 = dx * dx + dy * dy;
			if (d2 >= want * want) continue; // 안 겹침

			Vec3 dir;
			float d = sqrtf(d2);
			if (d > 1e-4f)
			{
				dir = Vec3{dx / d, dy / d, 0.f};
			}
			else
			{
				// 좌표가 완전히 같다 — 밀어낼 방향을 뽑을 수 없다.
				// id로 각도를 정해 고정적으로 흩는다. 난수를 쓰면 _rng가 돌아가
				// 같은 입력에서 전투 판정(방어/불복종)까지 달라진다.
				const uint32_t h = (uint32_t)(a.id * 2654435761u) ^ (uint32_t)(b.id * 40503u);
				const float ang = (float)(h % 3600u) * 0.0017453293f; // 0.1도 단위
				dir = Vec3{cosf(ang), sinf(ang), 0.f};
				d = 0.f;
			}

			// 질량 = 반경². 큰 쪽이 덜 밀린다(탱커가 버티는 느낌).
			// '밀치고 전진' 중인 근접 브루저는 질량 배수를 받아 거의 밀리지 않는다 —
			// 진형을 비집고 들어가는 느낌이 여기서 나온다(§7). 둘 다 밀고 들어오면 배수가 상쇄돼 예전과 같다.
			const float ma = a.bodyRadius * a.bodyRadius * (IsPushingThrough(a) ? PUSH_THROUGH_MASS : 1.f);
			const float mb = b.bodyRadius * b.bodyRadius * (IsPushingThrough(b) ? PUSH_THROUGH_MASS : 1.f);
			const float sum = ma + mb;
			const float shareA = (sum > 0.f) ? (mb / sum) : 0.5f; // a가 받는 몫

			const float push = (want - d) * PUSH_RATE;
			_pushDelta[i] = _pushDelta[i] - dir * (push * shareA);
			_pushDelta[j] = _pushDelta[j] + dir * (push * (1.f - shareA));
		}
	}

	for (size_t i = 0; i < n; ++i)
	{
		Unit& u = *_pushList[i];

		Vec3 delta = _pushDelta[i];
		delta.z = 0.f;
		const float len = delta.Length();
		if (len <= 1e-4f) continue;

		// 걷는 속도보다 빨리 밀려나면 얼음판에서 미끄러지는 것처럼 보인다.
		// 여러 명에게 동시에 끼인 유닛이 튀어나가는 것도 이 상한이 막는다.
		const float cap = u.moveSpeed * dt;
		if (cap > 0.f && len > cap) delta = delta * (cap / len);

		// 벽 안쪽으로 밀려들어가면 갇힌다 — 이동과 같은 길로 해소한다
		u.pos = ResolveStep(u, u.pos + delta);
	}
}

// <summary>
// 등록: Unit. id는 외부에서 발급, Sim은 단순 등록만. Brain은 move로 소유권 이전.
// </summary>
Unit& CombatSim::AddUnit(uint64_t id, uint64_t ownerId, Faction faction, Class cls, const Vec3& pos,
                         std::unique_ptr<Brain> brain)
{
	Unit u;
	u.id = id;
	u.ownerId = ownerId;
	u.faction = faction;
	u.unitClass = cls;

	ClassStats st = GetClassStats(cls); // ★ 주입은 emplace(이동) '전에' 해야 저장 유닛에 반영됨
	u.moveSpeed = st.moveSpeed;
	u.attackRange = st.attackRange;
	u.ranged = st.ranged;
	u.attackPreDelay = st.attackPreDelay;
	u.attackPostDelay = st.attackPostDelay;
	u.attackDamage = st.attackDamage;
	u.maxHp = st.maxHp;
	u.hp = st.maxHp; // 시작 체력 = 최대
	u.bodyRadius = st.bodyRadius;
	u.skills = GetClassSkills(cls);
	u.cost = st.cost;
	u.turnGauge = u.turnMax; // 턴테이블을 채워 시작 — 전투 시작 직후 첫 명령이 바로 먹힌다
	if (auto cit = _commanders.find(ownerId); cit != _commanders.end())
		cit->second.usedCost += u.cost; // 지휘관 소속이면 코스트 합산 (★ emplace 전에!)

	u.pos = pos;
	u.brain = std::move(brain); // 소유권 이전

	auto [it, ok] = _units.emplace(id, std::move(u)); // Unit은 이동전용 → move
	return it->second;
}

// <summary>
// 장비 적용: 보너스만큼 공격력·최대체력을 올리고, 체력도 같은 양만큼 채운다(풀피 유지).
// 이후 호출부가 지난 전투 체력으로 hp를 덮어쓰는 건 자유.
// </summary>
void CombatSim::ApplyEquipment(uint64_t id, const uint32_t (&equip)[EQUIP_SLOT_COUNT])
{
	Unit* u = GetUnit(id);
	if (!u) return;
	const EquipBonus b = SumEquipBonus(equip);
	u->attackDamage += b.atk;
	u->maxHp += b.hp;
	u->hp += b.hp;
}

// <summary>
// 등록: Commander. playerId는 외부에서 발급, Sim은 단순 등록만.
// </summary>
bool CombatSim::RemoveUnit(uint64_t id)
{
	auto it = _units.find(id);
	if (it == _units.end()) return false;

	// 지휘관 코스트 환원 (0 밑으로 내려가지 않게)
	if (auto cit = _commanders.find(it->second.ownerId); cit != _commanders.end())
	{
		cit->second.usedCost -= it->second.cost;
		if (cit->second.usedCost < 0.f) cit->second.usedCost = 0.f;
	}

	_units.erase(it);

	// 이 유닛이 쏜/이 유닛을 노리던 발사체는 무효화 — 사라진 id를 계속 추적하면 안 된다
	for (Projectile& p : _projectiles)
		if (p.ownerId == id || p.targetId == id)
			p.alive = false;

	// 이 유닛을 대상으로 하던 남의 명령은 GetUnit()이 null을 돌려줘 자동으로 완료 처리된다.
	return true;
}

Commander& CombatSim::AddCommander(uint64_t playerId, CommanderType type)
{
	Commander c = MakeCommander(playerId, type);
	auto [it, ok] = _commanders.emplace(playerId, c);
	return it->second;
}

// <summary>
// 검색: Unit. id로 검색, 없으면 null
// </summary>
Unit* CombatSim::GetUnit(uint64_t id)
{
	auto it = _units.find(id);
	return it == _units.end() ? nullptr : &it->second;
}

// 결정적 난수 [0,1) — xorshift32 (std::rand 대신 → 나중에 서버/클라 동일 결과)
float CombatSim::Rand01()
{
	_rng ^= _rng << 13;
	_rng ^= _rng >> 17;
	_rng ^= _rng << 5;
	return (_rng & 0xFFFFFFu) / 16777216.f;
}

// 피격 시 방어 패시브 롤. 쿨 찬 방어 스킬이 성공하면 쿨다운 시작 후 true.
DefenseKind CombatSim::TryDefend(Unit& defender)
{
	// 방어 태세: 액티브 Defense 스킬의 차단 확률로 막음(쿨 무시, 정면 한정은 ResolveHit에서)
	if (defender.defendStance)
	{
		for (auto& s : defender.skills)
			if (s.category == SkillCategory::Active && s.type == SkillType::Defense)
				return (Rand01() < s.chance) ? s.defenseKind : DefenseKind::None;
		return DefenseKind::None;
	}

	for (auto& s : defender.skills)
	{
		if (s.category != SkillCategory::Passive) continue;
		if (s.type != SkillType::Defense) continue;
		if (s.cdRemaining > 0.f) continue; // 쿨다운 중 → 방어 불가
		if (Rand01() < s.chance)
		{
			s.cdRemaining = s.cooldown; // 방어 성공 → 쿨다운 시작
			return s.defenseKind;
		}
	}
	return DefenseKind::None;
}

// <summary>
// 명령 발급: Unit id로 명령 발급. Unit이 없으면 Rejected. Unit이 수행 중이면 Queued. 성공 시 Accepted.
// </summary>
CommandResult CombatSim::IssueCommand(uint64_t unitId, Command cmd, bool reserve)
{
	Unit* u = GetUnit(unitId);
	if (!u) return CommandResult::Rejected;

	// 플레이어 명령만 지휘관 게이지·불복종 적용. AI(브레인) 반격은 자원 무소모 → 항상 발동.
	// (덕분에 반격이 플레이어 게이지를 갉아먹지 못해, 플레이어 명령이 언제나 우선)
	if (!_aiIssuing)
	{
		// 이 유닛의 턴테이블이 돌아야 명령을 받는다. 수행 중인지는 보지 않는다 — 인터럽트는 허용.
		if (!u->TurnReady()) return CommandResult::Rejected;

		auto cit = _commanders.find(u->ownerId);
		if (cit == _commanders.end() || cit->second.cmdGauge < ISSUE_COST)
			return CommandResult::Rejected;
		cit->second.cmdGauge -= ISSUE_COST;
		u->turnGauge = 0.f; // 턴 소모 — 아래 불복종으로 날아가도 소모된 것으로 친다

		// Cost 초과 -> 용병 불복종 (게이지는 이미 소모됨)
		Commander& cm = cit->second;
		float over = cm.usedCost - cm.costBudget;
		if (over > 0.f)
		{
			float disobey = std::min(DISOBEY_MAX, (over / cm.costBudget) * DISOBEY_SLOPE);
			if (Rand01() < disobey) return CommandResult::Disobeyed; // 용병이 명령 무시
		}
	}

	cmd.slotId = NewSlot();

	// 장애물을 피하는 실제 경로로 바꿔 끼운다. 예약 명령도 여기서 미리 깔아 둔다 —
	// 예약은 '나중에' 수행되므로 그때 지형이 달라질 수 있지만, 지금 이 게임의 지형은 정적이다.
	// (파괴 가능한 벽이 생기면 승격 시점에 다시 깔아야 한다)
	if (cmd.type == CommandType::Move)
		BuildPath(*u, cmd);

	if (reserve)
	{
		u->reserveQueue.push_back(std::move(cmd)); // 명시적 예약만 큐 적재
		return CommandResult::Queued;
	}

	u->current = std::move(cmd); // 즉시 대체(인터럽트)
	u->executing = true;
	u->execGauge = 0.f;
	u->curWaypoint = 0;
	u->attackFired = false;
	ResetNavState(*u); // 지난 명령의 우회 경로를 물고 가지 않게
	// 정책(확정): 기존 예약 큐는 유지(리셋 안 함)
	return CommandResult::Accepted;
}

CommandResult CombatSim::CancelCommand(uint64_t unitId, uint32_t slotId)
{
	Unit* u = GetUnit(unitId);
	if (!u) return CommandResult::Rejected;

	for (auto it = u->reserveQueue.begin(); it != u->reserveQueue.end(); ++it)
	{
		if (it->slotId == slotId)
		{
			u->reserveQueue.erase(it);
			return CommandResult::Cancelled; // 예약 슬롯 제거
		}
	}
	return CommandResult::Rejected; // 이미 수행 중(current) → 취소 불가
}

void CombatSim::CancelAllReserved(uint64_t unitId)
{
	if (Unit* u = GetUnit(unitId))
		u->reserveQueue.clear();
}

// ---------- 틱 루프 ----------
void CombatSim::Tick(float dt)
{
	// 1) 지휘관 게이지 충전 (플레이어 단위)
	for (auto& [pid, c] : _commanders)
		c.cmdGauge = std::min(c.cmdMax, c.cmdGauge + c.cmdRate * dt);

	// 1.5) 스킬 쿨다운 감소 (모든 유닛의 모든 스킬, 행동 여부 무관)
	for (auto& [id, u] : _units)
		for (auto& s : u.skills)
			if (s.cdRemaining > 0.f)
				s.cdRemaining = std::max(0.f, s.cdRemaining - dt);

	// 1.6) 스턴·접촉 반격 쿨다운 감소
	for (auto& [id, u] : _units)
	{
		if (u.stunRemaining > 0.f)
			u.stunRemaining = std::max(0.f, u.stunRemaining - dt);
		if (u.staggerRemaining > 0.f)
			u.staggerRemaining = std::max(0.f, u.staggerRemaining - dt);
		if (u.contactCd > 0.f)
			u.contactCd = std::max(0.f, u.contactCd - dt);
	}

	// 1.7) 턴테이블 충전 — 명령 수행 중인지와 무관하게 돈다.
	// 수행 중에도 새 명령으로 끊을 수 있어야 하므로 게이지를 수행 상태에 묶지 않는다.
	// 죽은 유닛은 돌리지 않는다(시체에 '명령 가능' 테두리가 뜨면 안 된다).
	for (auto& [id, u] : _units)
		u.turnGauge = u.alive ? std::min(u.turnMax, u.turnGauge + u.turnRate * dt) : 0.f;

	// 2) 의사결정 — brain 있는 유닛만(AI). 사람 조종은 brain==null → 건너뜀.
	_aiIssuing = true; // 이 구간의 IssueCommand는 AI 명령 → 게이지 무소모
	for (auto& [id, u] : _units)
		if (u.brain && u.alive) // 사망자는 판단하지 않는다 (죽은 채 스폰된 용병 포함)
			u.brain->Decide(*this, u, dt);
	_aiIssuing = false;

	// 3) 명령 수행
	for (auto& [id, u] : _units)
	{
		if (!u.alive)
		{
			u.executing = false;
			continue;
		} // 사망 → 행동 정지
		if (u.stunRemaining > 0.f || u.staggerRemaining > 0.f) continue; // 스턴·경직 중 행동 불가
		if (!u.executing) continue;
		u.execGauge += EXEC_RATE * dt;

		bool done = false;
		switch (u.current.type)
		{
		case CommandType::Move:
			{
				if (u.defendStance) break; // 방어 태세 중엔 이동 불가

				// 경로를 다 걸었나. 빈 경로로 들어온 명령도 여기서 걸러진다 —
				// 예전엔 이 검사 뒤에 break가 없어서 빈 vector를 인덱싱했다.
				if (u.curWaypoint >= (int)u.current.waypoints.size())
				{
					done = true; // 경로 끝
					if (u.current.hasArriveFacing) // 도착 방향 지정됐으면 그쪽 봄
						u.facing = u.current.arriveFacing;
					break;
				}

				const Vec3 target = u.current.waypoints[u.curWaypoint];
				Vec3 to = target - u.pos;
				to.z = 0.f; // 거리는 평면으로 잰다 (지형 높이차에 속도가 흔들리지 않게)
				const float dist = to.Length();
				const float step = u.moveSpeed * dt;

				// 한 틱 전보다 실제로 가까워졌는지 본다. '걸은 양'이 아니라 '줄어든 거리'를 보는
				// 이유: 밀어내기가 명령 수행 뒤에 돌기 때문에, 한 걸음 걷고 그만큼 밀려나면
				// 걸음 자체는 정상이어도 제자리다. 몸이 생기면서 처음 생긴 상황이다.
				if (u.moveProgDist >= 0.f && dist > u.moveProgDist - step * STUCK_PROGRESS)
					u.moveStuckTimer += dt;
				else
					u.moveStuckTimer = 0.f;
				u.moveProgDist = dist;

				if (u.moveStuckTimer >= STUCK_GIVEUP)
				{
					// 더는 못 간다 — 그 자리를 남이 차지했거나, 벽 반대편이 목표다.
					// 명령을 붙들고 영원히 비비는 쪽이 더 나쁘다.
					// 도착 방향은 주지 않는다 — 도착한 게 아니다.
					done = true;
					break;
				}

				// 마지막 지점만 몸 반경만큼 느슨하게 본다. 한 좌표에 설 수 있는 건 한 명이라,
				// 정확한 점을 요구하면 둘째부터는 영원히 도착하지 못한다.
				const bool bFinal = (u.curWaypoint + 1 >= (int)u.current.waypoints.size());
				const float reach = bFinal ? std::max(step, u.bodyRadius) : step;

				if (dist <= reach) // 웨이포인트 도달
				{
					// 느슨한 판정으로 끊었으면 좌표를 당기지 않는다 — 몸 반경만큼 순간이동해 버린다
					if (dist <= step) u.pos = ResolveStep(u, target);

					u.curWaypoint++;
					u.moveProgDist = -1.f; // 목표가 바뀌었다 — 지난 거리와 비교 금지
					if (u.curWaypoint >= (int)u.current.waypoints.size())
					{
						done = true; // 경로 끝
						if (u.current.hasArriveFacing) // 도착 방향 지정됐으면 그쪽 봄
							u.facing = u.current.arriveFacing;
					}
				}
				else
				{
					const Vec3 dir = to.Normalized();
					u.pos = ResolveStep(u, u.pos + dir * step);
					u.facing = dir; // 이동 방향 바라봄(백어택 판정용)
				}
				break;
			}
		case CommandType::Attack:
			{
				Unit* target = GetUnit(u.current.targetId);
				if (!target || !target->alive)
				{
					done = true;
					break;
				} // 대상 소멸

				// 방어 태세 중엔 공격이 느려진다(액티브 방어 스킬의 attackSlow). 아래 선/후딜 판정은
				// 반드시 이 preD/postD를 써야 한다 — 예전엔 계산만 해 두고 u.attackPreDelay를 그대로 봐서
				// attackSlow가 아무 효과도 없었다(2026-12-04에 /W4 "참조되지 않음" 경고로 발견).
				float slow = 1.f;
				if (const Skill* d = ActiveDefense(u))
					if (u.defendStance) slow = d->attackSlow;
				const float preD = u.attackPreDelay * slow;
				const float postD = u.attackPostDelay * slow;

				Vec3 toTarget = target->pos - u.pos;
				float dist = toTarget.Length();
				// 근접은 선딜이 시작되면 겨눈 방향으로 굳는다 — 대상을 따라 돌면 '지나쳐도 맞는' 판정이 된다.
				// 게이지는 이 switch 앞('3) 명령 수행' 루프 머리의 execGauge +=)에서 이미 한 틱만큼 올라 있으므로, 'EXEC_RATE*dt 초과' = 선딜 2틱째 이후.
				// 원거리는 조준 중에도 대상을 따라 돈다(투사체가 판정하므로 무관)
				const bool bWindingUp = !u.ranged && !u.attackFired && u.execGauge > EXEC_RATE * dt + 1e-4f;
				if (dist > 0.f && !bWindingUp) u.facing = toTarget.Normalized(); // 공격 중엔 대상을 바라봄(후면 판정 정상화)

				// 벽에 가리면 사거리 안이어도 못 때린다 — 엄폐가 작동하는 지점이다.
				// 근접도 같이 막는다: 얇은 벽을 사이에 두고 사거리가 겹치면 벽을 때려 관통하게 된다.
				const bool bBlocked = u.useNavGrid && !HasLineOfSight(u.pos, target->pos);
				if (!bBlocked) u.hasVantage = false; // 트였다 — 들고 있던 사격 자리는 버린다

				// 암살자는 등 뒤로 돌아가 찌른다(백스탭, §7). 사거리에 들어와도 정면이면 더 돌아간다 —
				// 후면 크리(CRIT_MULT)가 보편 규칙이므로 '뒤를 잡는다'가 그대로 암살자의 화력이 된다.
				//
				// 예외: 대상이 '나를' 공격 중이면 계속 나를 바라보며 돌기 때문에 영원히 뒤를 못 잡는다.
				// 그때는 정면으로 찌른다 — 안 그러면 둘이 끝없이 맴돈다.
				// (대상이 '다른 놈'을 공격 중이거나 이동 중이면 그쪽을 보고 있으니 뒤가 잡힌다)
				bool bNeedFlank = false;
				if (u.unitClass == Class::Assassin && !IsBehindTarget(u.pos, *target))
				{
					const bool bTargetFacingMe = target->executing
						&& target->current.type == CommandType::Attack
						&& target->current.targetId == u.id;
					bNeedFlank = !bTargetFacingMe;
				}

				// 제자리 명령(자동 반격)은 한 걸음도 움직이지 않는다 — 사거리를 벗어나거나 사선이
				// 막히면 접근하는 대신 명령을 놓는다. 다음 틱에 Brain이 '지금 때릴 수 있는 적'을
				// 다시 고른다. 등 뒤로 돌아가는 것(백스탭)도 이동이므로 제자리에선 포기하고 정면으로 찌른다.
				if (u.current.holdPosition)
				{
					if (dist > u.attackRange || bBlocked)
					{
						ReleaseCommand(u);
						break;
					}
					bNeedFlank = false;
				}

				if (dist > u.attackRange || bBlocked || bNeedFlank) // 사거리 밖·가려짐·측후면 선점 → 접근
				{
					Vec3 goal = target->pos;

					// 사거리는 닿는데 사선만 막힌 경우, 대상에게 걸어가는 건 사거리를 버리는 짓이다.
					// 궁수/마법사는 '쏠 수 있는 가장 가까운 자리'로 비켜선다. 근접은 어차피 붙어야 하므로 제외.
					if (bBlocked && IsRangedUnit(u))
					{
						u.vantageTimer -= dt;
						if (!u.hasVantage || u.vantageTimer <= 0.f)
						{
							u.vantageTimer = VANTAGE_INTERVAL; // 못 찾아도 간격은 둔다 — 매 틱 격자를 훑으면 안 된다
							u.hasVantage = FindVantagePoint(u, *target, u.vantagePos);
						}
						if (u.hasVantage) goal = u.vantagePos; // 못 찾았으면 예전처럼 대상 쪽으로
					}

					// 백스탭 접근 지점은 마지막에 덮는다 — 사격 자리(원거리 전용)와 겹칠 일은 없지만,
					// 암살자에게는 '등 뒤'가 다른 어떤 목표보다 우선이다.
					//
					// 🔴 등 뒤 지점을 '직선으로' 찍으면 대상의 몸을 지나가야 한다. 암살자도 몸을
					//    관통하지 않으므로(§7) 그러면 정면에서 대상을 영원히 밀기만 한다.
					//    그래서 몸을 피해 **원을 그리며 돈다**: 매 틱 대상 중심 반경 R 원 위에서
					//    뒤쪽으로 가까운 방향으로 BACKSTAB_ARC만큼 앞선 점을 찍는다.
					//    R(사거리의 70%)은 몸 반경합보다 크므로 도는 동안 몸이 닿지 않는다.
					if (bNeedFlank)
					{
						const float R = u.attackRange * BACKSTAB_APPROACH;
						const Vec3 f = target->facing.Normalized();

						// 대상 → 나 방향 = 원 위의 현재 각도
						Vec3 radial = u.pos - target->pos;
						float len = std::sqrt(radial.x * radial.x + radial.y * radial.y);
						if (len < 1e-3f)
						{
							radial = f;
							len = 1.f;
						} // 완전히 겹침 — 정면에서 출발한 셈으로
						radial = Vec3{radial.x / len, radial.y / len, 0.f};

						// 어느 쪽으로 도는 게 뒤(-f)에 가까운가 — 외적 부호로 고른다(난수 없이 결정적)
						const float cross = f.x * radial.y - f.y * radial.x;
						const float s = (cross >= 0.f) ? 1.f : -1.f;
						const float c = std::cos(BACKSTAB_ARC);
						const float sn = std::sin(BACKSTAB_ARC) * s;

						const Vec3 next{radial.x * c - radial.y * sn, radial.x * sn + radial.y * c, 0.f};
						goal = target->pos + next * R;
					}

					ChaseStep(u, goal, dt);
					u.execGauge = 0.f;
					u.attackFired = false;
					break;
				}

				// 선딜 시작 틱(게이지가 막 0에서 출발)에만 겨눈 방향을 고정한다 — 위의 bWindingUp 줄에서 이 틱의 facing이
				// 대상 쪽으로 맞춰진 직후다. 선딜 도중엔 bWindingUp이라 facing도 swingDir도 안 바뀐다
				if (!u.attackFired && !bWindingUp) u.swingDir = u.facing;
				
				// 선딜 완료 순간 1회 발사
				if (!u.attackFired && u.execGauge >= preD)
				{
					u.attackFired = true;
					if (OnAttackFired) OnAttackFired(u.id); // 휘두름/발사

					if (u.ranged)
						SpawnProjectile(u, *target, u.attackDamage, true); // 원거리: 투사체 발사(도달 시 판정)
					else if (dist > 0.f && toTarget.Normalized().Dot(u.swingDir) >= SWING_ARC_COS)
						// 근접: 즉시 판정 — 단, 휘두르는 순간 대상이 겨눈 호 안에 있을 때만.
						// 선딜 동안 옆을 지나쳐 호 밖으로 나갔으면 헛친다(휘두름 자체는 OnAttackFired로 보인다).
						// '이동 중 피격' 규칙(크리+넉백)은 여기만 켠다 — 투사체·범위 피해까지 켜면
						// 화살 한 발, 메테오 한 방에 진형 전체의 이동이 끊긴다
						ResolveHit(*target, u.pos, u.attackDamage, /*bMovingHitRule*/ true, /*attackerId*/ u.id);
				}

				// 선딜+후딜 끝 → 사이클 반복(연속 공격)
				if (u.execGauge >= preD + postD)
				{
					u.execGauge = 0.f;
					u.attackFired = false;
				}
				break;
			}
		case CommandType::Skill:
			{
				SkillType want = (SkillType)u.current.skillId; // 명령이 지정한 스킬 종류
				Skill* sk = nullptr;
				for (auto& s : u.skills)
					if (s.category == SkillCategory::Active && s.type == want)
					{
						sk = &s;
						break;
					}
				if (!sk)
				{
					done = true;
					break;
				} // 그런 액티브 스킬 없음

				// 바닥을 지정하는 스킬은 시전하는 내내 그 지점을 본다
				if (u.current.hasTargetPos)
				{
					Vec3 toPoint = u.current.targetPos - u.pos;
					toPoint.z = 0.f;
					if (toPoint.Length() > 0.f) u.facing = toPoint.Normalized();
				}

				// 선딜 완료 순간 1회 발동
				if (!u.attackFired && u.execGauge >= sk->preDelay)
				{
					u.attackFired = true;

					if (sk->cdRemaining > 0.f || u.mp < sk->mpCost)
					{
						done = true;
						break;
					} // 쿨/마나 부족 → 취소
					sk->cdRemaining = sk->cooldown;
					u.mp -= sk->mpCost;
					if (OnSkillCast) OnSkillCast(u.id, sk->type); // 시전 이벤트

					if (sk->type == SkillType::Charge)
					{
						if (Unit* target = GetUnit(u.current.targetId))
						{
							Vec3 toT = target->pos - u.pos;
							float d = toT.Length();
							if (d > u.attackRange)
							{
								Vec3 dir = toT.Normalized();
								Vec3 land = u.pos + dir * (d - u.attackRange); // 근접 사거리 앞까지

								// 벽을 뚫고 돌진하지 않는다 — 막히면 갈 수 있는 데까지만 밀고 들어간다
								if (_nav && _nav->Valid() && u.useNavGrid && !_nav->CanWalkStraight(u.pos, land))
									land = LastWalkableAlong(u.pos, land);

								land.z = u.pos.z;
								u.pos = land;
								u.facing = dir;
							}

							// 돌진이 벽에 끊겼으면 충돌이 없었던 것 — 스턴도 없다
							Vec3 gap = target->pos - u.pos;
							gap.z = 0.f;
							if (gap.Length() <= u.attackRange * 1.25f)
							{
								target->stunRemaining = CHARGE_STUN; // ★ 돌진 충돌 → 짧은 스턴(즉시 도망 방지)
								if (OnStunned) OnStunned(target->id, CHARGE_STUN);
							}
						}
					}
					else if (sk->type == SkillType::MagicBolt)
					{
						if (Unit* target = GetUnit(u.current.targetId))
							SpawnProjectile(u, *target, sk->damage, false); // 마법탄(직선), 데미지=스킬값
					}
					else if (sk->type == SkillType::Meteor)
					{
						// 지정한 바닥을 중심으로 터진다. 지정이 없으면(대상 없이 들어온 명령) 아무 일도 안 일어난다
						if (u.current.hasTargetPos)
							ApplyAreaDamage(u, u.current.targetPos, sk->radius, sk->damage);
					}
					else if (sk->type == SkillType::Defense)
					{
						u.defendStance = !u.defendStance; // 방어 태세 토글(플레이어 시전 경로)
					}
					else if (sk->type == SkillType::Heal)
					{
						Unit* ally = u.current.targetId ? GetUnit(u.current.targetId) : &u;
						if (ally && ally->alive)
							ally->hp = std::min(ally->maxHp, ally->hp + sk->damage);
					}
				}

				// 후딜까지 끝 → 완료
				if (u.execGauge >= sk->preDelay + sk->postDelay)
					done = true;
				break;
			}
		case CommandType::Item:
			{
				const ItemType it = (ItemType)u.current.itemId;
				const ItemDef def = GetItemDef(u.current.itemId);
				if (it == ItemType::None)
				{
					done = true;
					break;
				} // 모르는 아이템

				// 선딜 완료 순간 1회 발동 (스킬과 동일한 사이클)
				if (!u.attackFired && u.execGauge >= def.preDelay)
				{
					u.attackFired = true;

					if (it == ItemType::HealPotion)
					{
						// targetId 0 = 자신에게 사용
						Unit* t = u.current.targetId ? GetUnit(u.current.targetId) : &u;
						if (t && t->alive)
							t->hp = std::min(t->maxHp, t->hp + def.amount);
					}
				}

				// 후딜까지 끝 → 완료
				if (u.execGauge >= def.preDelay + def.postDelay)
					done = true;
				break;
			}

		case CommandType::Defend:
			u.defendStance = !u.defendStance; // (호환) 방어 태세 토글
			done = true;
			break;

		case CommandType::Focus:
			u.mp += FOCUS_RATE * dt; // MP 충전 (제자리, 무방비)
			if (u.mp >= u.mpMax)
			{
				u.mp = u.mpMax;
				done = true;
			} // 가득 차면 완료
			break;

		default:
			done = true; // None 등 → 완료 처리
			break;
		}

		if (done)
		{
			if (OnCommandComplete)
				OnCommandComplete(u.id, u.current.slotId);
			AdvanceCommand(u);
		}
	}

	// 3.3) 밀려나는 중인 유닛을 민다(회피·넉백) — 접촉 판정 '전에' 돈다.
	// 뒤에 두면 밀리기 시작한 프레임에만 제자리에 있어, 그 틱의 접촉 판정이 또 걸린다.
	DrivePushback(dt);

	// 3.5) 접촉 교전 — 겹침을 떼어내기 '전에' 본다. 뒤에 두면 이미 벌어진 좌표를 보게 돼 접촉을 놓친다
	ResolveContacts(dt);

	// 4) 몸 겹침 해소 — 수행이 끝난 뒤 한 번.
	// 수행 중간에 끼우면 명령을 먼저 처리한 유닛이 자리를 먼저 차지해 순회 순서가 결과를 바꾼다.
	SeparateUnits(dt);

	// 5) 발사체 — 밀어내기가 끝난 좌표로 충돌을 본다(한 프레임 전 위치에 맞는 일이 없게)
	UpdateProjectiles(dt);
}

Unit* CombatSim::FindNearestHostile(const Unit& self)
{
	Unit* best = nullptr;
	float bestDist = 0.f;
	for (auto& [id, u] : _units)
	{
		if (u.id == self.id) continue;
		if (!u.alive) continue;
		if (u.faction == self.faction) continue; // 같은 진영 제외
		float d = (u.pos - self.pos).Length();
		if (!best || d < bestDist)
		{
			best = &u;
			bestDist = d;
		}
	}
	return best;
}

bool CombatSim::ResolveHit(Unit& target, const Vec3& fromPos, float damage,
                           bool bMovingHitRule, uint64_t attackerId)
{
	if (!target.alive) return false;

	// 🔴 '이동 중 피격'이었나를 맨 위에서 잡아 둔다 — 아래에서 명령을 끊으면 executing이 false가 되어
	//    판정을 잃는다. 크리 배율(아래)과 넉백(맨 끝)이 같은 값을 봐야 하므로 하나로 묶는다.
	//
	// ── 안전장치 세 겹 ──
	//  ① '접근 중'일 때만 — Move 명령이거나, Attack 명령이지만 내 목표가 아직 사거리 밖이라 달려가는 중.
	//     목표가 사거리 안(교전 중)이거나 스킬 수행 중엔 걸리지 않는다 —
	//     내가 치려는 놈에게 밀려나면 붙었다 떨어졌다를 반복하며 교전이 영원히 성립하지 않는다.
	//     🔴 예전엔 type==Move만 봤다 → 다른 적을 치러 가는 길(Attack)에 이 적 옆을 지나가면
	//        맞아도 넉백이 빠져 그대로 통과했다(실측: 300조합 중 33건).
	//  ② 때린 놈이 **내가 노리던 대상 본인**이면 제외. ①로 이미 걸러지지만, 대상을 들고 움직이는
	//     명령(돌진 등)이 나중에 Move로 들어오면 ①이 뚫린다 → 암살자 회피의 '노리던 대상 예외'(§7)와
	//     같은 안전장치를 명시적으로 한 겹 더 둔다.
	//  ③ 호출부가 켜 줘야 한다(bMovingHitRule) — 근접 평타 1곳만. 방패 반격·투사체·범위는 끈다.
	const bool bHitByOwnTarget = (attackerId != 0 && target.current.targetId == attackerId);
	bool bAdvancing = false;
	if (target.executing && !bHitByOwnTarget)
	{
		if (target.current.type == CommandType::Move)
			bAdvancing = true;
		else if (target.current.type == CommandType::Attack)
		{
			const Unit* own = GetUnit(target.current.targetId);
			bAdvancing = own && own->alive
				&& (own->pos - target.pos).Length() > target.attackRange;
		}
	}
	const bool bMovingHit = bMovingHitRule && bAdvancing;

	bool fromBehind = (fromPos - target.pos).Normalized().Dot(target.facing) < 0.f;

	// 후면은 못 막음(방어 무시). 정면일 때만 방어 롤.
	// ⚠️ '달리는 중엔 못 막는다'로 가려면 아래를 (fromBehind || bMovingHit)로 바꾼다. 안 바꿨다:
	//    암살자 회피(50%)·전사 패링(50%)이 이동 중 전부 무력화되고, TryDefend 호출 횟수가 바뀌어
	//    _rng 진행이 달라진다(= 서버 사본과 같이 반영하지 않으면 판정이 갈린다).
	const DefenseKind defended = fromBehind ? DefenseKind::None : TryDefend(target);
	if (defended != DefenseKind::None)
	{
		if (OnDefended) OnDefended(target.id, defended);

		// 막아냈어도 달리던 발은 멈춘다 — 피해·크리·넉백은 없지만 그대로 뚫고 지나가게 두면
		// 패링 50%·블록 70%·회피 40~50% 확률로 저지선이 통째로 무시된다(실측: 300조합 중 14건).
		// TryDefend 호출 횟수는 그대로다 → _rng 진행 불변
		if (bMovingHit)
		{
			CancelAndStop(target);
			target.staggerRemaining = std::max(target.staggerRemaining, STAGGER_ON_BLOCK);
		}
		return false; // 막아냈다 → 크리도 넉백도 없다
	}

	// 이동 중 피격도 크리다 — 달리는 중엔 몸을 못 사린다(§4 후면 크리와 같은 취지).
	// 크리와 넉백은 같은 조건(bMovingHit)을 본다 — 규칙이 "크리 맞고 밀리고 멈춘다" 한 덩어리라
	// 둘을 따로 두면 한쪽만 걸리는 상태가 생긴다.
	const bool bCrit = fromBehind || bMovingHit;

	float dmg = damage * (bCrit ? CRIT_MULT : 1.f);
	target.hp -= dmg;
	// 3·4번째 인자는 '후면인가'와 '크리인가'로 따로다 — 전엔 fromBehind를 두 번 넘겼다.
	// 이동 크리는 후면이 아니므로 팝업은 크게 뜨고 로그의 "(후면)"은 붙지 않아야 한다.
	if (OnDamaged) OnDamaged(target.id, dmg, fromBehind, bCrit);

	// 맞았으면 싸움을 알아챈다 — 등 뒤에서 걸어온 싸움에 '한 대 맞고 나서' 대응하게 하는 스위치.
	// GuardBrain이 이걸 본다. 아래 facing 뒤집기만으로는 부족하다: 명령 수행 중에 등을 맞으면
	// 몸을 돌리지 않으므로, 명령이 끝난 뒤에도 뒤의 적을 계속 못 본 채로 서 있게 된다.
	target.alerted = true;

	// 원거리 조준 중 피격 → 조준 풀림
	if (target.ranged && target.executing && target.current.type == CommandType::Attack && !target.attackFired)
	{
		target.execGauge = 0.f; // 원거리 조준 중 피격 → 조준 풀림
	}

	if (!target.executing)
	{
		Vec3 toAttacker = fromPos - target.pos;
		toAttacker.z = 0.f;
		if (toAttacker.Length() > 0.f)
			target.facing = toAttacker.Normalized();
	}

	if (target.hp <= 0.f)
	{
		target.hp = 0.f;
		target.alive = false;
		if (OnDeath) OnDeath(target.id);
		return true; // 사망
	}

	// ── 이동 중 피격 → 넉백 + 정지 ──
	// 위치가 중요하다: facing 뒤집기 블록과 사망 처리 '뒤'다.
	//  - 먼저 명령을 끊으면 executing이 false가 되어 위 블록이 같이 걸려 방향이 엉킨다.
	//  - 죽은 유닛을 밀어도 의미가 없다(사망은 이미 위에서 return 했다).
	// CancelAndStop(해제가 아니라 '취소')인 이유는 DrivePushback의 주석 그대로다 —
	// ReleaseCommand는 예약을 승격시켜 executing을 되살리고, 그러면 넉백이 한 프레임도 안 보인다.
	// ⚠️ 쌓아 둔 경유지(Ctrl+클릭)가 한 대에 날아간다 = §7 상태이상 '상급'의 첫 사례다.
	if (bMovingHit)
	{
		// 🔴 **때린 놈이 휘두른 방향(swingDir)**으로 민다 — 맞는 순간의 위치에서 뽑으면 안 된다:
		//    선딜 동안 달려온 유닛은 이미 지나쳐 있어 '앞쪽'이 나온다. 판정 호 안에서만 맞으므로
		//    대상은 항상 swingDir의 앞쪽에 있다. 사거리 밖 보장은 PlanKnockback이 같이 본다.
		Vec3 back = Vec3{0.f, 0.f, 0.f};
		float dist = KNOCKBACK_DIST;
		PlanKnockback(target, GetUnit(attackerId), fromPos, attackerId, back, dist);
		StartPushback(target, back, fromPos, dist, KNOCKBACK_SPEED, /*bLookWhilePushed*/ false);
		CancelAndStop(target);
		target.staggerRemaining = std::max(target.staggerRemaining, STAGGER_ON_HIT); // 밀리는 동안 + 조금 더 휘청

		// 화면 쪽이 피격 모션을 재생한다 — 밀리는 시간을 같이 넘긴다(모션 길이를 맞출 수 있게).
		// 애니 상태로는 못 보내는 이유는 OnKnockback 선언의 주석에 적어 뒀다.
		if (OnKnockback) OnKnockback(target.id, KNOCKBACK_DIST / KNOCKBACK_SPEED, fromBehind);
	}

	return false;
}

void CombatSim::ApplyAreaDamage(const Unit& caster, const Vec3& center, float radius, float damage)
{
	if (radius <= 0.f) return;

	const float r2 = radius * radius;
	for (auto& [id, t] : _units)
	{
		if (!t.alive) continue;
		if (t.faction == caster.faction) continue; // 아군 오사는 없다

		// 높이는 보지 않는다 — Sim은 평면이고 z는 포물선 연출용이다
		const float dx = t.pos.x - center.x;
		const float dy = t.pos.y - center.y;
		if (dx * dx + dy * dy > r2) continue;

		// 떨어진 자리에서 맞은 것으로 처리 — 방어/후면 판정은 일반 피격과 같은 길을 탄다
		ResolveHit(t, center, damage);
	}
}

void CombatSim::SpawnProjectile(Unit& owner, Unit& target, float damage, bool arc)
{
	Projectile p;
	p.id = ++_projGen;
	p.ownerId = owner.id;
	p.targetId = target.id;
	p.damage = damage;
	p.pos = owner.pos;
	p.start = owner.pos;
	p.startDist = (target.pos - owner.pos).Length();
	p.arc = arc;
	p.arcHeight = arc ? p.startDist * 0.25f : 0.f;
	p.ownerFaction = owner.faction;
	_projectiles.push_back(p);
}

void CombatSim::UpdateProjectiles(float dt)
{
	for (auto& p : _projectiles)
	{
		if (!p.alive) continue;

		// 경로상 '소유자와 다른 진영' 유닛 중 가장 가까운 것에 충돌 (아군은 관통 → 몸빵 가능).
		// 판정 거리는 유닛마다 다르다 — 덩치 큰 쪽이 더 잘 맞는다. 몸이 얇아도 PROJ_HIT_MIN은
		// 보장해, 반경을 줄인 유닛이 화살을 공짜로 피하지 않게 한다.
		Unit* hit = nullptr;
		float best = 0.f; // '얼마나 깊이 들어왔나'로 비교한다
		for (auto& [id, u] : _units)
		{
			if (!u.alive) continue;
			if (u.faction == p.ownerFaction) continue; // 같은 편 관통

			const float reach = std::max(PROJ_HIT_MIN, u.bodyRadius);
			Vec3 d = u.pos - p.pos;
			d.z = 0.f;
			const float dd = d.Length();
			if (dd > reach) continue;

			// 반경이 섞여 있으니 '남은 거리'로 비교하면 큰 몸이 항상 이긴다.
			// 파고든 깊이로 비교해, 작은 유닛을 스치고 큰 유닛을 맞추는 일이 없게 한다.
			// 동점은 id가 낮은 쪽. _units 순회 순서(해시)에 결과를 맡기면 서버와 갈린다
			const float depth = reach - dd;
			if (!hit || depth > best || (depth == best && u.id < hit->id))
			{
				best = depth;
				hit = &u;
			}
		}
		if (hit)
		{
			ResolveHit(*hit, p.pos, p.damage); // 가로챈 유닛(또는 목표)이 맞음 — 방어/크리는 ResolveHit에서
			p.alive = false;
			continue;
		}

		// 아직 안 맞았으면 목표 쪽으로 비행
		Unit* target = GetUnit(p.targetId);
		if (!target || !target->alive)
		{
			p.alive = false;
			continue;
		}
		Vec3 to = target->pos - p.pos;
		to.z = 0.f;

		const Vec3 prev = p.pos;
		p.pos = p.pos + to.Normalized() * (p.speed * dt);

		// 벽에 박히면 소멸 — 엄폐물 뒤로 숨으면 화살이 안 들어온다.
		// 격자에 높이 개념이 없으니 포물선 화살도 똑같이 막힌다(낮은 엄폐물을 넘기는 건 아직 못 한다).
		if (_nav && _nav->Valid() && !_nav->LineOfSight(prev, p.pos))
		{
			p.alive = false;
			continue;
		}

		// 포물선 높이(궤적용 z)
		if (p.arc && p.startDist > 0.f)
		{
			float prog = (p.pos - p.start).Length() / p.startDist;
			if (prog > 1.f) prog = 1.f;
			p.pos.z = p.arcHeight * 4.f * prog * (1.f - prog);
		}
	}
	_projectiles.erase(std::remove_if(_projectiles.begin(), _projectiles.end(),
	                                  [](const Projectile& p) { return !p.alive; }), _projectiles.end());
}
