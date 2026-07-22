# OCS Gy/Ro 测试手册

Open5GS OCS Gy 数据计费、Ro IMS 语音计费、Ro SMS 事件计费测试流程。

---

## 环境信息

```text
OCS Diameter: 10.10.0.139:3892
OCS Metrics:  127.0.0.17:9090
OCS 日志:     /usr/local/src/open5gs/install/var/log/open5gs/ocs.log
MongoDB:      open5gs
测试 IMSI:    417010000000003
默认套餐:     plan_default_10gb
```

---

## 1. OCS 基础启动检查

```bash
# 检查进程
ps aux | grep ocsd | grep -v grep

# 检查端口监听
ss -lntup | grep -E "3892|9090"

# 健康检查
curl -s http://127.0.0.17:9090/ocs-info | jq .
```

预期：`status=ok`, `mongodb=connected`

---

## 2. Diameter Peer 检查

```bash
# 检查日志中的 CONNECTED 信息
grep "CONNECTED TO" /usr/local/src/open5gs/install/var/log/open5gs/ocs.log | tail -5
```

预期：

```text
CONNECTED TO 'smf.epc.mnc001.mcc417.3gppnetwork.org'
CONNECTED TO 'scscf.ims.mnc001.mcc417.3gppnetwork.org'
```

如有 `UNKNOWN_PEER` 或 `NO_COMMON_APPLICATION`，检查 freeDiameter 配置。

---

## 3. 余额初始化

```bash
# 使用 seed 工具初始化
mongosh open5gs misc/tools/ocs-seed-subscriber.js

# 或手动恢复余额
mongosh open5gs --eval '
db.ocs_balances.updateOne(
  {imsi:"417010000000003"},
  {$set:{
    data_total:NumberLong("10737418240"),
    data_used:NumberLong("0"),
    data_reserved:NumberLong("0"),
    data_available:NumberLong("10737418240"),
    voice_total:NumberLong("3600"),
    voice_used:NumberLong("0"),
    voice_reserved:NumberLong("0"),
    voice_available:NumberLong("3600"),
    sms_total:NumberLong("100"),
    sms_used:NumberLong("0"),
    sms_available:NumberLong("100"),
    updated_at:new Date()
  }}
)'

# 清理旧 session/reservation
mongosh open5gs --eval '
db.ocs_sessions.updateMany({imsi:"417010000000003", state:"active"}, {$set:{state:"closed", closed_at:new Date()}});
db.ocs_reservations.updateMany({imsi:"417010000000003", state:"active"}, {$set:{state:"closed", closed_at:new Date()}});
'

# 验证
curl -s "http://127.0.0.17:9090/balance-info?imsi=417010000000003" | jq .
curl -s "http://127.0.0.17:9090/billing-check?imsi=417010000000003" | jq .
```

预期：`data_available=10737418240`, `voice_available=3600`, `sms_available=100`, `invariant_ok=true`, `billing ok=true`

---

## 4. Gy 数据计费测试

### 4.1 正常 internet APN 扣费测试

```bash
# 触发 UE attach（internet APN），等待 PGW-C 发送 CCR-I
# 观察日志
tail -f /usr/local/src/open5gs/install/var/log/open5gs/ocs.log | grep -E "CCR-I|CCA-I|CCR-U|CCA-U|CCR-T|CCA-T|reserve|settle"

# 查看 Ro metrics
curl -s http://127.0.0.17:9090/metrics | grep '^ocs_ccr_'
```

预期日志：

```text
CCR-I imsi=417010000000003 apn=internet plan_id=plan_default_10gb charging_type=data_volume data_available=... quota_per_grant=10485760 granted=10485760
CCA-I imsi=417010000000003 apn=internet granted=10485760 validity=300 final_unit=false
```

验证 MongoDB：

```bash
# 查看余额变化
mongosh open5gs --eval 'db.ocs_balances.find({imsi:"417010000000003"}).pretty()'

# 查看 session
curl -s "http://127.0.0.17:9090/session-info?imsi=417010000000003&state=active" | jq .

# 查看 reservation
curl -s "http://127.0.0.17:9090/reservation-info?imsi=417010000000003&state=active" | jq .
```

预期：`data_reserved=10485760`, `data_available` 减少

### 4.2 Gy ims APN free 测试

ims APN 使用 `free` charging_type，不创建 reservation。

```bash
# 查看 ims APN session
curl -s "http://127.0.0.17:9090/session-info?imsi=417010000000003&apn=ims" | jq .
```

预期：`charged=false`, `charging_type=free`

### 4.3 Gy 低余额 FUI 测试

```bash
# 设置余额为 5MB（低于单次授权 10MB）
mongosh open5gs --eval '
db.ocs_balances.updateOne(
  {imsi:"417010000000003"},
  {$set:{data_available:NumberLong("5242880"), data_total:NumberLong("5242880"), data_used:NumberLong("0"), data_reserved:NumberLong("0"), updated_at:new Date()}}
)'

# 触发 UE attach，观察 CCA-I
grep -i "final_unit\|FUI\|TERMINATE" /usr/local/src/open5gs/install/var/log/open5gs/ocs.log | tail -5
```

预期：`final_unit=true`, `final_unit_action=TERMINATE`, `granted=5242880`

---

## 5. Ro IMS 语音计费测试

### 5.1 正常 IMS 通话测试

```bash
# 确认 IMS 注册在线
# 发起 IMS 通话，保持 75~90 秒，挂断

# 观察 Ro 日志
grep -i "Ro CCR\|Ro CCA\|voice" /usr/local/src/open5gs/install/var/log/open5gs/ocs.log | tail -20
```

预期日志：

```text
Ro CCR-I imsi=417010000000003 ... calling=sip:963932000003@... called=sip:963932000002@... rating_group=100
Ro CCA-I imsi=417010000000003 ... granted_seconds=60 validity=60 final_unit=false
Ro CCR-U imsi=417010000000003 ... used_seconds=55
Ro CCA-U imsi=417010000000003 ... granted_seconds=60
Ro CCR-T imsi=417010000000003 ... used_seconds=13 state=closed
Ro CCA-T imsi=417010000000003 ... state=closed result_code=2001
```

### 5.2 验证 voice balance 扣减

```bash
# 查看余额
curl -s "http://127.0.0.17:9090/balance-info?imsi=417010000000003" | jq '.balance_info[0] | {voice_used, voice_reserved, voice_available, invariant_ok}'
```

预期：`voice_used` 增加, `voice_reserved=0`, `voice_available=3600-voice_used`, `invariant_ok=true`

### 5.3 验证 Ro session/usage

```bash
# Ro session
curl -s "http://127.0.0.17:9090/session-info?interface_type=ro" | jq '.session_info[-1]'

# Ro usage records
curl -s "http://127.0.0.17:9090/usage-info?interface_type=ro" | jq '.usage_records[] | {cc_request_type, used_seconds, created_at}'

# Ro UPDATE usage
curl -s "http://127.0.0.17:9090/usage-info?interface_type=ro&cc_request_type=UPDATE" | jq '.total_count'
```

预期：session 包含 `calling_party`, `called_party`, `granted_seconds`, `used_seconds`

### 5.4 Ro 低余额 FUI 测试

```bash
# 设置 voice_available=30
mongosh open5gs --eval '
db.ocs_balances.updateOne(
  {imsi:"417010000000003"},
  {$set:{
    voice_total:NumberLong("3600"),
    voice_used:NumberLong("3570"),
    voice_reserved:NumberLong("0"),
    voice_available:NumberLong("30"),
    updated_at:new Date()
  }}
)'

# 发起 IMS 通话

# 检查日志
grep -i "FUI\|final_unit\|TERMINATE\|grant_seconds=30" /usr/local/src/open5gs/install/var/log/open5gs/ocs.log | tail -5
```

预期：

```text
Ro CCR-I ... low voice balance, enabling FUI TERMINATE: voice_available=30 grant=30
Ro CCA-I ... granted_seconds=30 final_unit=true final_unit_action=TERMINATE
```

### 5.5 Ro 0 秒余额拒绝测试

```bash
# 设置 voice_available=0
mongosh open5gs --eval '
db.ocs_balances.updateOne(
  {imsi:"417010000000003"},
  {$set:{
    voice_total:NumberLong("3600"),
    voice_used:NumberLong("3600"),
    voice_reserved:NumberLong("0"),
    voice_available:NumberLong("0"),
    updated_at:new Date()
  }}
)'

# 尝试发起 IMS 通话

# 检查日志
grep -i "CREDIT_LIMIT\|no voice balance\|reject" /usr/local/src/open5gs/install/var/log/open5gs/ocs.log | tail -5
```

预期：

```text
Ro CCR-I no voice balance: imsi=417010000000003 voice_available=0
```

通话被拒绝，S-CSCF 返回 402 Payment Required。

---

## 6. Ro SMS Event Charging 测试

### 6.1 正常 SMS 扣费测试

```bash
# 确认 SMS 余额充足
curl -s "http://127.0.0.17:9090/balance-info?imsi=417010000000003" | jq '.balance_info[0] | {sms_total, sms_used, sms_available}'

# 从手机发送 1 条短信

# 观察 OCS 日志
grep -i "CCR-E\|EVENT_REQUEST\|sms_event\|sms_rg4001" /usr/local/src/open5gs/install/var/log/open5gs/ocs.log | tail -10

# 查看 SMS 余额变化
curl -s "http://127.0.0.17:9090/balance-info?imsi=417010000000003" | jq '.balance_info[0] | {sms_used, sms_available, invariant_ok}'
```

预期：

```text
sms_used: 0 → 1
sms_available: 100 → 99
invariant_ok: true
```

验证 SMS usage record：

```bash
# 查询 SMS usage
curl -s "http://127.0.0.17:9090/usage-info?interface_type=ro&charging_type=sms_event" | jq '.usage_info[-1]'

# MongoDB 直接查询
mongosh open5gs --eval 'db.ocs_usage_records.find({charging_type:"sms_event"}).sort({created_at:-1}).limit(1).pretty()'
```

预期字段：

```text
cc_request_type: "EVENT"
charging_type: "sms_event"
tariff_rule_id: "sms_rg4001_si1"
used_events: 1
granted_events: 1
result_code: 2001
charged: true
```

### 6.2 SMS 0 余额拒绝测试

```bash
# 设置 SMS 余额为 0
mongosh open5gs --eval '
db.ocs_balances.updateOne(
  {imsi:"417010000000003"},
  {$set:{
    sms_total:NumberLong("100"),
    sms_used:NumberLong("100"),
    sms_available:NumberLong("0"),
    updated_at:new Date()
  }}
)'

# 验证 billing-check
mongosh open5gs misc/tools/ocs-check-billing.js

# 从手机发送 1 条短信（预期发送失败）

# 检查 OCS 日志
grep -i "4012\|CREDIT_LIMIT\|sms_available=0" /usr/local/src/open5gs/install/var/log/open5gs/ocs.log | tail -5
```

预期：

```text
OCS 返回 DIAMETER_CREDIT_LIMIT_REACHED (4012)
S-CSCF 返回 402 Payment Required
手机短信发送失败
sms_used 不增加（仍为 100）
sms_available 不为负（仍为 0）
```

### 6.3 恢复 SMS 余额

```bash
# 恢复 SMS 余额
mongosh open5gs --eval '
db.ocs_balances.updateOne(
  {imsi:"417010000000003"},
  {$set:{
    sms_total:NumberLong("100"),
    sms_used:NumberLong("0"),
    sms_available:NumberLong("100"),
    updated_at:new Date()
  }}
)'

# 验证
mongosh open5gs misc/tools/ocs-check-billing.js
```

---

## 7. Metrics 验证

```bash
# 全部 Ro metrics
curl -s http://127.0.0.17:9090/metrics | grep '^ocs_ro_'

# 全部 Gy metrics
curl -s http://127.0.0.17:9090/metrics | grep '^ocs_' | grep -v '^ocs_ro_'
```

Ro metrics 列表：

| 指标 | 类型 | 说明 |
|------|------|------|
| `ocs_ro_ccr_initial_total` | counter | Ro CCR-I 总数 |
| `ocs_ro_ccr_update_total` | counter | Ro CCR-U 总数 |
| `ocs_ro_ccr_terminate_total` | counter | Ro CCR-T 总数 |
| `ocs_ro_fui_returned_total` | counter | Ro FUI TERMINATE 返回总数 |
| `ocs_ro_credit_limit_reached_total` | counter | Ro 0 余额拒绝总数 |
| `ocs_ro_voice_seconds_granted_total` | counter | 授权语音秒数累计 |
| `ocs_ro_voice_seconds_used_total` | counter | 使用语音秒数累计 |
| `ocs_ro_sessions_active` | gauge | 活跃 Ro session 数 |
| `ocs_ro_reservations_active` | gauge | 活跃 Ro reservation 数 |
| `ocs_ro_voice_available` | gauge | 所有用户 voice_available 总和 |
| `ocs_ro_voice_reserved` | gauge | 所有用户 voice_reserved 总和 |

Ro SMS metrics 列表：

| 指标 | 类型 | 说明 |
|------|------|------|
| `ocs_ro_sms_ccr_event_total` | counter | 收到 SMS CCR-E 请求总数 |
| `ocs_ro_sms_events_charged_total` | counter | 成功扣费 SMS 事件总数 |
| `ocs_ro_sms_credit_limit_reached_total` | counter | SMS 余额不足拒绝总数 |
| `ocs_ro_sms_idempotent_replay_total` | counter | SMS 幂等重放总数 |
| `ocs_ro_sms_available` | gauge | 所有用户 sms_available 总和 |
| `ocs_ro_sms_used` | gauge | 所有用户 sms_used 总和 |

**SMS Metrics 说明**：SMS event charging 已纳入 usage/billing/balance/tariff endpoint 和 Prometheus metrics。Counter 为进程生命周期累计值（重启归零），Gauge 由 MongoDB 周期同步（每 10 秒）。SMS 扣费数据可通过以下方式查询：
- `/metrics` → `ocs_ro_sms_*` 指标
- `/balance-info` → `sms_total/sms_used/sms_available`
- `/usage-info?charging_type=sms_event` → SMS usage records
- `/billing-check` → sms invariant 检查

Gy metrics 列表：

| 指标 | 类型 | 说明 |
|------|------|------|
| `ocs_sessions_active` | gauge | 活跃 Gy session 数 |
| `ocs_reservations_active` | gauge | 活跃 Gy reservation 数 |
| `ocs_subscribers_active` | gauge | 活跃签约用户数 |
| `ocs_ccr_initial_total` | counter | Gy CCR-I 总数 |
| `ocs_ccr_update_total` | counter | Gy CCR-U 总数 |
| `ocs_ccr_terminate_total` | counter | Gy CCR-T 总数 |
| `ocs_fui_returned_total` | counter | Gy FUI 返回总数 |
| `ocs_idempotent_replay_total` | counter | Gy 幂等重放总数 |
| `ocs_gy_lifecycle_safe_total` | counter | lifecycle 扫描 safe session 总数 |
| `ocs_gy_lifecycle_session_only_total` | counter | lifecycle 扫描仅 session 无 reservation 总数 |
| `ocs_gy_lifecycle_blocked_total` | counter | lifecycle 扫描 BLOCKED session 总数 |
| `ocs_gy_lifecycle_candidates` | gauge | lifecycle 可清理候选 session 数 |

---

## 8. Endpoint 验证

### 健康检查

```bash
curl -s http://127.0.0.17:9090/ocs-info | jq .
```

### Billing Check

```bash
curl -s "http://127.0.0.17:9090/billing-check?imsi=417010000000003" | jq .
```

检查项：balance_invariant, subscriber_balance, active_reservation_session, reservation_sum, usage_idempotency, reservation_idempotency, ims_apn_free

### Tariff Check

```bash
curl -s "http://127.0.0.17:9090/tariff-check?plan_id=plan_default_10gb" | jq .
```

检查项：plan_exists, rule_id_unique, charging_type_valid, default_internet_rule, default_ims_rule

### Balance Info

```bash
curl -s "http://127.0.0.17:9090/balance-info?imsi=417010000000003" | jq .
```

### Session Info

```bash
# 所有 session
curl -s "http://127.0.0.17:9090/session-info?imsi=417010000000003" | jq .

# 仅 Ro session
curl -s "http://127.0.0.17:9090/session-info?interface_type=ro" | jq .

# 仅 active session
curl -s "http://127.0.0.17:9090/session-info?state=active" | jq .
```

### Usage Info

```bash
# 所有 usage
curl -s "http://127.0.0.17:9090/usage-info?imsi=417010000000003" | jq .

# 仅 Ro usage
curl -s "http://127.0.0.17:9090/usage-info?interface_type=ro" | jq .

# Ro UPDATE usage
curl -s "http://127.0.0.17:9090/usage-info?interface_type=ro&cc_request_type=UPDATE" | jq .

# 已扣费 usage
curl -s "http://127.0.0.17:9090/usage-info?charged=true" | jq .
```

---

## 9. MongoDB 常用查询

```bash
# 查看余额
mongosh open5gs --eval 'db.ocs_balances.find({imsi:"417010000000003"}).pretty()'

# 查看 active session
mongosh open5gs --eval 'db.ocs_sessions.find({imsi:"417010000000003", state:"active"}).pretty()'

# 查看 Ro session
mongosh open5gs --eval 'db.ocs_sessions.find({interface_type:"ro"}).sort({created_at:-1}).limit(5).pretty()'

# 查看 Ro usage
mongosh open5gs --eval 'db.ocs_usage_records.find({interface_type:"ro"}).sort({created_at:-1}).limit(10).pretty()'

# 查看 active reservation
mongosh open5gs --eval 'db.ocs_reservations.find({imsi:"417010000000003", state:"active"}).pretty()'

# 查看 tariff plan
mongosh open5gs --eval 'db.ocs_tariff_plans.find({plan_id:"plan_default_10gb"}).pretty()'

# 查看审计事件
mongosh open5gs --eval 'db.ocs_events.find({imsi:"417010000000003"}).sort({created_at:-1}).limit(10).pretty()'
```

---

## 10. 余额恢复命令

测试后恢复余额到初始状态：

```bash
mongosh open5gs --eval '
db.ocs_balances.updateOne(
  {imsi:"417010000000003"},
  {$set:{
    data_total:NumberLong("10737418240"),
    data_used:NumberLong("0"),
    data_reserved:NumberLong("0"),
    data_available:NumberLong("10737418240"),
    voice_total:NumberLong("3600"),
    voice_used:NumberLong("0"),
    voice_reserved:NumberLong("0"),
    voice_available:NumberLong("3600"),
    sms_total:NumberLong("100"),
    sms_used:NumberLong("0"),
    sms_available:NumberLong("100"),
    updated_at:new Date()
  }}
)'

# 清理 stale session/reservation
mongosh open5gs --eval '
db.ocs_sessions.updateMany({imsi:"417010000000003", state:"active"}, {$set:{state:"closed", closed_at:new Date()}});
db.ocs_reservations.updateMany({imsi:"417010000000003", state:"active"}, {$set:{state:"closed", closed_at:new Date()}});
'

# 验证
mongosh open5gs misc/tools/ocs-check-billing.js
```

---

## 11. Session Lifecycle Scanner 验证

### 11.1 检查扫描结果

```bash
# 查看 session lifecycle 扫描结果
curl -s http://127.0.0.17:9090/session-lifecycle-info | jq .
```

预期输出：

```json
{
  "session_lifecycle": {
    "enabled": true,
    "dry_run": true,
    "startup_scan": true,
    "periodic_scan": false,
    "last_scan_at": "...",
    "sessions_scanned": 0,
    "reservations_scanned": 0,
    "safe_total": 0,
    "session_only_total": 0,
    "blocked_total": 0,
    "candidates": 0
  }
}
```

### 11.2 验证 Lifecycle Metrics

```bash
# 查看 4 个 lifecycle metrics
curl -s http://127.0.0.17:9090/metrics | grep 'ocs_gy_lifecycle_'
```

预期指标：

| 指标 | 类型 | 说明 |
|------|------|------|
| `ocs_gy_lifecycle_safe_total` | counter | 扫描结果为 safe 的 session 总数 |
| `ocs_gy_lifecycle_session_only_total` | counter | 仅有 session 无 reservation 的计数 |
| `ocs_gy_lifecycle_blocked_total` | counter | 被 BLOCKED 的 session 总数 |
| `ocs_gy_lifecycle_candidates` | gauge | 当前可清理的候选 session 数 |

### 11.3 验证 Dry-Run 不修改 MongoDB

```bash
# 记录扫描前的 session 数量
mongosh open5gs --eval 'db.ocs_sessions.countDocuments({state:"active"})'

# 重启 OCS（触发 startup_scan）
# ...

# 再次检查 session 数量（应不变）
mongosh open5gs --eval 'db.ocs_sessions.countDocuments({state:"active"})'
```

预期：dry_run=true 时，active session 数量不变，scanner 不写入任何数据。

### 11.4 对比 JS 审计工具

```bash
# 使用 JS 审计工具扫描 stale sessions（只读）
OCS_STALE_AFTER_SECONDS=3600 mongosh open5gs misc/tools/ocs-audit-stale-sessions.js
```

比较 JS 工具输出与 `/session-lifecycle-info` 的结果，确认一致性。

---

## 12. 手动单 Session 清理测试（ocs-session-cleanup.js）

### 12.1 Plan 模式测试

```bash
# 获取一个 active session_id
mongosh open5gs --eval 'db.ocs_sessions.findOne({state:"active"}, {session_id:1})'

# Plan 模式（只读，不修改数据库）
OCS_SESSION_ID="<session_id>" OCS_PLAN=1 OCS_ALLOW_MANUAL_OVERRIDE=1 \
  mongosh open5gs misc/tools/ocs-session-cleanup.js
```

预期输出：session 状态、balance 快照、reservation 列表、清理步骤预览。Plan 有效期 60 秒。

### 12.2 Apply 模式测试

```bash
# 使用 plan 输出的 session_id 执行清理
OCS_SESSION_ID="<session_id>" OCS_APPLY=1 OCS_CONFIRM_SESSION_ID="<session_id>" OCS_ALLOW_MANUAL_OVERRIDE=1 \
  mongosh open5gs misc/tools/ocs-session-cleanup.js
```

预期：
- session state: active -> closing -> closed
- reservation state: active -> closed
- balance invariant 保持成立
- ocs_events 写入 `session_lifecycle_close` 事件

### 12.3 幂等测试

```bash
# 对已 closed 的 session 重复执行 apply
OCS_SESSION_ID="<session_id>" OCS_APPLY=1 OCS_CONFIRM_SESSION_ID="<session_id>" OCS_ALLOW_MANUAL_OVERRIDE=1 \
  mongosh open5gs misc/tools/ocs-session-cleanup.js
```

预期：输出 `ALREADY_CLOSED`，不修改数据库。

### 12.4 BLOCKED session 拒绝测试

```bash
# 查找 BLOCKED session（如果存在）
curl -s http://127.0.0.17:9090/session-lifecycle-info | jq '.session_lifecycle'

# 尝试清理 BLOCKED session（预期被拒绝）
OCS_SESSION_ID="<blocked_session_id>" OCS_PLAN=1 OCS_ALLOW_MANUAL_OVERRIDE=1 \
  mongosh open5gs misc/tools/ocs-session-cleanup.js
```

预期：工具拒绝清理 BLOCKED session，输出 BLOCKED 原因。

### 12.5 allow_manual_cleanup 未启用时测试

```yaml
# 确保 ocs.yaml 中 allow_manual_cleanup: false（默认值）
```

```bash
# 不带 OCS_ALLOW_MANUAL_OVERRIDE=1 执行
OCS_SESSION_ID="<session_id>" OCS_PLAN=1 \
  mongosh open5gs misc/tools/ocs-session-cleanup.js
```

预期：工具拒绝执行，提示 `allow_manual_cleanup` 未启用。

### 12.6 验证 cleanup stage 记录

清理成功后检查 MongoDB：

```bash
# 查看 session 的 cleanup 字段
mongosh open5gs --eval 'db.ocs_sessions.findOne({session_id:"<session_id>"}, {cleanup_token:1, cleanup_stage:1, state:1})'

# 查看审计事件
mongosh open5gs --eval 'db.ocs_events.find({event_type:"session_lifecycle_close"}).sort({created_at:-1}).limit(1).pretty()'
```

预期：
- `cleanup_stage`: EVENT_WRITTEN
- `state`: closed
- ocs_events 有 `session_lifecycle_close` 记录

---

## 13. 抓包命令

```bash
# 抓 Diameter 流量
sudo tcpdump -i any -nn -s0 -w gy_ro_ocs.pcap 'port 3892 or port 3890 or port 3870'

# 只抓 OCS 端口
sudo tcpdump -i any -nn -s0 -w ocs.pcap 'port 3892'
```

用 Wireshark 过滤 `diameter` 查看 CCR/CCA 消息。
