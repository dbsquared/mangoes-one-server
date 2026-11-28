# mangos-one playerbot 小地图 Ping 走位与命令中断变更说明

- 日期：2026-11-28
- 适用项目：`E:\projects\mangos-one`
- 适用范围：**mangos-one playerbot**
- 说明：本文不涉及 SkyFire / TrinityCore companion bot。

---

## 1. 变更摘要

本次变更为远程 mangos-one 私服的 playerbot 增加三项能力：

1. **主人 Shift + 左键点击小地图后，bot 自动走到 ping 坐标。**
2. **bot 在走向 ping 坐标的途中，收到主人聊天命令时立即中断行进，再执行命令。**
3. **bot 在走向 ping 坐标的途中再次收到 ping 时，立刻改道；连续多个 ping 只去最后一个点。**

第二项覆盖 `~follow`、`~stay`、`~summon` 等所有已授权的 playerbot 聊天命令，不是给单个命令打补丁，而是在命令入口统一处理。

第三项解决两个问题：

- 新 ping 到达时不再等待旧的 `MoveTo` 延迟；
- 连续点击多个点时，不会因为包队列后进先出而跑回较早的点。

当前状态：

| 项 | 状态 |
|---|---|
| 本地源码 | 已修改，尚未 commit |
| 远程编译 | 成功 |
| 远程部署 | 已完成 |
| 远程服务 | `mangos-one-world` active |
| 客户端实测 | 待用户在游戏内验证 |

---

## 2. 背景

游戏客户端原本就支持 Shift + 点击小地图，并在组内广播 `MSG_MINIMAP_PING`。服务端 `WorldSession::HandleMinimapPingOpcode()` 已经会读取包中的世界坐标：

```cpp
float x, y;
recv_data >> x;
recv_data >> y;
```

同时，playerbot 已有“主人入站包转发给 bot”的链路：

```cpp
_player->GetPlayerbotMgr()->HandleMasterIncomingPacket(*packet);
```

因此本次不写客户端 AddOn，而是直接复用服务端已有的小地图 ping 包和 playerbot 包处理链。

---

## 3. 功能行为

### 3.1 小地图 Ping 走位

主人在小地图上 Shift + 左键点击后：

```text
MSG_MINIMAP_PING
  -> PlayerbotAI::HandleMasterIncomingPacket()
  -> "minimap ping" WorldPacketTrigger
  -> WorldPacketHandlerStrategy
  -> "go to ping" Action
  -> GoToPingAction::Execute()
  -> MovementAction::MoveTo()
```

`GoToPingAction` 会：

1. 读取 ping 包中的世界坐标 `x, y`；
2. 使用 bot 当前 map；
3. 用 `UpdateGroundPositionZ()` 和 `Map::GetHeight()` 解析可行走 Z；
4. 拒绝水下或无效地形目标；
5. 执行：

```cpp
ai->Reset();
ai->ChangeStrategy("-follow,-passive,+stay", BOT_STATE_NON_COMBAT);
```

6. 私聊主人：

```text
Moving to ping x,y
```

7. 调用：

```cpp
MoveTo(bot->GetMapId(), x, y, z + 0.5f);
```

注意事项：

- ping 包只有 `x, y`，没有 map id 和 z。
- 走位距离受 `AiPlayerbot.ReactDistance` 限制，默认/配置为 150 码。
- 到达后 bot 会停在原地，因为非战斗策略已切到 `stay`，不会自动恢复 `follow`。
- 目标在水下或高度无效时，bot 会提示无法到达。

### 3.2 命令中断 ping 走位

新增 playerbot AI 状态：

```cpp
bool walkingToPing;
```

`GoToPingAction` 在 `MoveTo()` 成功后置位：

```cpp
bool moved = MoveTo(bot->GetMapId(), x, y, z + 0.5f);
ai->SetWalkingToPing(moved);
```

主人发送聊天命令时，`PlayerbotAI::HandleCommand()` 在权限校验通过后立即调用：

```cpp
InterruptMovingToPing();
```

中断逻辑：

```cpp
walkingToPing = false;
last movement = NULL;
MotionMaster::Clear();
bot->InterruptMoving();
clearUnitState(UNIT_STAT_CHASE);
clearUnitState(UNIT_STAT_FOLLOW);
SetNextCheckDelay(0);
```

效果：

- bot 立刻停止当前 `MovePoint` 行进；
- 不会继续走完旧 ping 坐标；
- 旧的 last movement 被清掉，避免后续策略误判；
- 下一次 AI tick 立即执行新命令，不等待旧的 `WaitForReach` 计时；
- `~follow`、`~stay`、`~summon` 都会自动受益。

### 3.3 新 ping 即时改道 + 最新点优先

收到新的 `MSG_MINIMAP_PING` 时，`PlayerbotAI::HandleMasterIncomingPacket()` 会：

```cpp
masterIncomingPacketHandlers.AddPacket(packet);

if (packet.GetOpcode() == MSG_MINIMAP_PING)
{
    SetNextCheckDelay(0);
}
```

这样 bot 不必等旧的 `WaitForReach` 延迟到期，下一次世界 tick 就会处理新 ping。

同时，`PacketHandlingHelper::AddPacket()` 对 `MSG_MINIMAP_PING` 做去重：

```cpp
if (packet.GetOpcode() == MSG_MINIMAP_PING)
{
    // 丢弃队列中已有的 ping 包，只保留最新一个
}
queue.push(WorldPacket(packet));
```

效果：

- bot 正在走向第一个 ping 点时，点击第二个点会立刻改道；
- 如果连续快速点击多个点，只保留最后一个 ping；
- 不会被旧队列里的较早 ping 覆盖；
- 其他 opcode 的包队列行为不变。

---

## 4. 文件级变更

| 文件 | 类型 | 说明 |
|---|---|---|
| `src/modules/Bots/CMakeLists.txt` | 修改 | 把 `GoToPingAction.cpp/.h` 加入 bot 源码列表 |
| `src/modules/Bots/playerbot/PlayerbotAI.cpp` | 修改 | 注册 `MSG_MINIMAP_PING`；新增 ping 走位状态维护；新增 `InterruptMovingToPing()`；命令入口统一中断；新 ping 立即唤醒 AI；ping 包队列只保留最新点 |
| `src/modules/Bots/playerbot/PlayerbotAI.h` | 修改 | 增加 `walkingToPing` 字段和相关接口 |
| `src/modules/Bots/playerbot/strategy/triggers/WorldPacketTriggerContext.h` | 修改 | 注册 `"minimap ping"` trigger |
| `src/modules/Bots/playerbot/strategy/generic/WorldPacketHandlerStrategy.cpp` | 修改 | 把 `"minimap ping"` 映射到 `"go to ping"` action |
| `src/modules/Bots/playerbot/strategy/actions/ActionContext.h` | 修改 | 注册 `"go to ping"` action |
| `src/modules/Bots/playerbot/strategy/actions/GoToPingAction.cpp` | 新增 | 解析 ping 坐标、选择 Z、切换策略、执行 MoveTo、标记走位状态 |
| `src/modules/Bots/playerbot/strategy/actions/GoToPingAction.h` | 新增 | `GoToPingAction` 类声明 |
| `doc/Playerbot_MinimapPingMove_ChangeNote.md` | 新增 | 本文档 |

Git 状态：

```text
 M src/modules/Bots/CMakeLists.txt
 M src/modules/Bots/playerbot/PlayerbotAI.cpp
 M src/modules/Bots/playerbot/PlayerbotAI.h
 M src/modules/Bots/playerbot/strategy/actions/ActionContext.h
 M src/modules/Bots/playerbot/strategy/generic/WorldPacketHandlerStrategy.cpp
 M src/modules/Bots/playerbot/strategy/triggers/WorldPacketTriggerContext.h
?? doc/Playerbot_MinimapPingMove_ChangeNote.md
?? src/modules/Bots/playerbot/strategy/actions/GoToPingAction.cpp
?? src/modules/Bots/playerbot/strategy/actions/GoToPingAction.h
```

已跟踪源码文件统计：

```text
6 files changed, 96 insertions(+), 4 deletions(-)
```

新增文件未计入上述统计。

---

## 5. 部署与验证

### 5.1 远程路径

| 项 | 路径 |
|---|---|
| 远程源码根 | `/opt/mangos/one/src/server` |
| 构建目录 | `/opt/mangos/one/src/server/build` |
| 构建产物 | `/opt/mangos/one/src/server/build/src/mangosd/mangosd` |
| 安装二进制 | `/opt/mangos/one/install/bin/mangosd` |

### 5.2 备份

远程源码和二进制备份均已按用户要求删除，不保留回滚点。

如需回滚，只能按第 4 节列出的源码变更手工反向还原后重新编译部署。

### 5.3 编译

首次编译遇到：

```text
fatal error: opening dependency file GoToPingAction.cpp.o.d: Permission denied
```

原因：旧 build 产物属 `root:root`，编译用户为 `opc`。

修复：

```bash
sudo chown -R opc:opc /opt/mangos/one/src/server/build
```

两轮编译均成功：

```text
[100%] Built target game
[100%] Built target mangosd
BUILD_EXIT:0
```

编译日志：

```text
/tmp/mangosd_build_interrupt2.log
/tmp/mangosd_build_immediate.log
```

### 5.4 部署验证

| 检查项 | 结果 |
|---|---|
| 服务状态 | `mangos-one-world` active |
| 新进程 PID | `3477999` |
| 启动命令 | `/opt/mangos/one/install/bin/mangosd -c /etc/opt/mangos/one/install/mangosd.conf` |
| 安装二进制 MD5 | `22e17d600e1c0db0367ed52b957822c2` |
| 构建产物 MD5 | `22e17d600e1c0db0367ed52b957822c2` |
| 启动日志 | `PlayerBots : Enabled` |
| bot 注册数 | `character1.ai_playerbot_random_bots` 中 `event='add'` 为 225 |

服务重启时在线玩家会被踢下线一次。

---

## 6. 用户验证步骤

### 6.1 命令中断

1. 登录角色；
2. 带一个 bot 进队；
3. Shift + 左键点击小地图，目标是 150 码内的可行走地面；
4. 确认 bot 私聊提示：

```text
Moving to ping x,y
```

5. bot 开始走后，立即发送：

```text
~follow
```

或：

```text
~stay
```

或：

```text
~summon
```

预期结果：

- bot 立刻停止前往 ping 点；
- 不再继续走完旧目标；
- 执行新命令；
- 收到对应回复，例如 `Following`、`Staying`、`Hello!` 等。

### 6.2 连续 ping 改道

1. Shift + 左键点击一个较远的 ping 点 A；
2. bot 开始走后，马上点击另一个合法点 B；
3. 预期 bot 立即改道去 B；
4. 快速连续点击 B、C、D；
5. 预期 bot 最终去 D，不会被较早的 B/C 覆盖。

---

## 7. 已知限制

| 限制 | 说明 |
|---|---|
| 客户端实测未完成 | 编译、部署、服务状态已验证；游戏内点击行为仍需用户实测 |
| 距离限制 | `MoveTo()` 受 `AiPlayerbot.ReactDistance` 限制，默认/配置为 150 码 |
| 不自动恢复跟随 | ping 走位会切换为 `+stay`，走完不会自动 `+follow` |
| 无效第二点 | 若第二个 ping 在水下或高度无效，bot 不会改道，会继续原路线；若地形合法但超过 150 码，bot 会先停止，然后无法到达第二个点 |
| 同 tick 极端情况 | `UpdateAIInternal()` 当前先处理聊天命令，再处理网络包；如果命令和新 ping 在同一 AI tick 到达，新 ping 仍可能覆盖命令效果 |
| 代码未提交 | 所有改动仍在工作区，尚未 commit |

---

## 8. 回滚方式

当前未保留远程二进制或源码备份。若要回滚，需要：

1. 按第 4 节文件清单反向还原源码；
2. 删除新增的 `GoToPingAction.cpp/.h`；
3. 重新编译：

```bash
cd /opt/mangos/one/src/server/build
make mangosd -j1
```

4. 部署并重启：

```bash
sudo install -o root -g root -m 755 \
  /opt/mangos/one/src/server/build/src/mangosd/mangosd \
  /opt/mangos/one/install/bin/mangosd
sudo systemctl restart mangos-one-world
```

---

## 9. 待办

- [ ] 游戏内实测小地图 ping 走位。
- [ ] 游戏内实测走位途中 `~follow` / `~stay` / `~summon` 中断。
- [ ] 游戏内实测第二个 ping 即时改道。
- [ ] 游戏内实测连续多个 ping 只去最后一个点。
- [ ] 根据实测结果决定是否放宽 150 码限制。
- [ ] 根据实测结果决定是否走完后恢复 `follow`。
- [ ] 将本次改动整理为 Git commit。
