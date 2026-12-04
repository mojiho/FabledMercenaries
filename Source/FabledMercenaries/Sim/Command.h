#pragma once

#include <vector>
#include <cstdint>
#include "Vec3.h"

//<summary>
// 명령 종류. enum class = 타입 안전 + 이름 충돌 방지.
// : uint16_t = 바이트 크기 고정(나중에 패킷으로 보낼 때 중요).
//</summary>
enum class CommandType : uint16_t
{
    None,
    Move,
    Attack,
    Skill,
    Defend,
    Focus,
    Stop,
    Item
};

struct Command
{
    uint32_t slotId = 0;    // 취소/완료 식별 키 (Sim이 발급)
    CommandType type = CommandType::None;
    std::vector<Vec3> waypoints;    // Move: 이동 경로(여러 지점)
    uint64_t targetId = 0; // 공격/스킬 대상의 ID (Unit.id와 동일 타입)
    uint32_t skillId = 0;  // 스킬 ID
    uint32_t itemId = 0;   // 아이템 ID (Item 명령, ItemType 값)
    uint32_t issueSeq = 0; // 발급 순서 번호 (순서 구분용)
    Vec3 arriveFacing = {1.f, 0.f , 0.f};
    bool hasArriveFacing = false;
    Vec3 targetPos;
    bool hasTargetPos = false;

    /**
     * 제자리에서만 수행 — 대상에게 **접근하지 않는다**.
     *
     * 자동 반격(`GuardBrain`)이 이걸 켜고 쓴다. 안 켜면 어그로 반경 안의 적을 향해 걸어 나가
     * '마중 나오는' 모양이 된다 — 진형을 깨고 붙는 건 **플레이어 명령으로만** 하게 하려는 규칙이다.
     * 사거리를 벗어나거나 사선이 막히면 접근하는 대신 명령을 놓는다(ReleaseCommand).
     */
    bool holdPosition = false;
};