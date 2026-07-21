# OCS Gy/Ro 部署手册

Open5GS OCS（Online Charging System）部署指南，覆盖 Gy 数据在线计费、Ro IMS 语音在线计费、Ro SMS 事件计费。

---

## 1. 架构概览

```text
┌──────────┐    Gy (CCR/CCA)    ┌──────────┐
│  PGW-C   │◄──────────────────►│   OCS    │
│  / SMF   │   App-Id=4         │  ocsd    │
└──────────┘   Port 3890        └────┬─────┘
                                     │
┌──────────┐    Ro (CCR/CCA)         │
│ S-CSCF   │◄────────────────────────┘
│(Kamailio)│   App-Id=4
└──────────┘   Port 3870
```

### 计费链路

```text
Gy data charging:
  SMF → OCS Gy CCR-I/U/T → data_volume 扣费

Ro voice charging:
  S-CSCF INVITE → ims_charging Ro_CCR → OCS Ro CCR-I/U/T → voice_time 扣费

Ro SMS event charging:
  S-CSCF MESSAGE → ims_charging Ro_CCR_Event → OCS Ro CCR-E → sms_event 扣费
```

### Gy vs Ro vs SMS

| 接口 | 场景 | 计费单元 | 对端 | CC-Request-Type |
|------|------|----------|------|-----------------|
| Gy | 数据业务（internet/ims APN） | data_volume (octets) | SMF/PGW-C | INITIAL/UPDATE/TERMINATION |
| Ro | IMS 语音通话 | voice_time (seconds) | S-CSCF (Kamailio) | INITIAL/UPDATE/TERMINATION |
| Ro | SMS over IMS | sms_event (events) | S-CSCF (Kamailio) | EVENT_REQUEST |

三者共用同一个 Diameter Application-Id=4（Credit-Control），OCS 通过 `Service-Context-Id` 和 `CC-Request-Type` AVP 区分业务类型。

---

## 2. 文件路径

| 文件 | 路径 |
|------|------|
| OCS binary | `/usr/local/src/open5gs/install/bin/ocsd` |
| OCS 配置 | `/usr/local/src/open5gs/install/etc/open5gs/ocs.yaml` |
| freeDiameter 配置 | `/usr/local/src/open5gs/install/etc/freeDiameter/ocs.conf` |
| OCS 日志 | `/usr/local/src/open5gs/install/var/log/open5gs/ocs.log` |
| OCS systemd | `/etc/systemd/system/open5gs-ocsd.service` |
| 项目根目录 | `/usr/local/src/open5gs` |

### 网络地址

| 服务 | 地址 |
|------|------|
| OCS Diameter 监听 | `10.10.0.139:3892` |
| OCS Metrics HTTP | `127.0.0.17:9090` |
| SMF Diameter | `10.10.0.139:3890` |
| S-CSCF Diameter | `10.10.0.139:3870` |
| MongoDB | `mongodb://localhost/open5gs` |

---

## 3. OCS 配置（ocs.yaml）

```yaml
db_uri: mongodb://localhost/open5gs

logger:
  file:
    path: /usr/local/src/open5gs/install/var/log/open5gs/ocs.log

global:
  max:
    ue: 1024

ocs:
  freeDiameter: /usr/local/src/open5gs/install/etc/freeDiameter/ocs.conf

  gy:
    enabled: true
    quota_per_grant: 10485760    # 每次授权 10MB
    validity_time: 300            # 授权有效期 300 秒
    volume_threshold: 8388608     # 触发 CCR-U 阈值 8MB

  metrics:
    server:
      - address: 127.0.0.17
        port: 9090
```

### 参数说明

| 参数 | 说明 | 默认值 |
|------|------|--------|
| `quota_per_grant` | 每次 CCA 授权的数据量（bytes） | 10485760 (10MB) |
| `validity_time` | 授权有效期（秒） | 300 |
| `volume_threshold` | 触发 CCR-U 的已用流量阈值（bytes） | 8388608 (8MB) |

---

## 4. freeDiameter 配置（ocs.conf）

### 关键配置

```text
Identity = "ocs.epc.mnc001.mcc417.3gppnetwork.org"
Realm = "epc.mnc001.mcc417.3gppnetwork.org"
Port = 3892
ListenOn = "10.10.0.139"
NoRelay;

# Dictionary extensions
LoadExtension = "dict_dcca.fdx";
LoadExtension = "dict_dcca_3gpp.fdx";

# Peer: SMF (Gy)
ConnectPeer = "smf.epc.mnc001.mcc417.3gppnetwork.org" {
    ConnectTo = "10.10.0.139"; No_TLS; Port = 3890;
};

# Peer: S-CSCF (Ro)
ConnectPeer = "scscf.ims.mnc001.mcc417.3gppnetwork.org" {
    ConnectTo = "10.10.0.139"; No_TLS; Port = 3870;
};
```

### 注意事项

- `Identity` 必须与对端配置的 FQDN 一致
- OCS 使用非标准端口 3892（标准为 3868），需确保 SMF 和 S-CSCF 的 ConnectPeer 端口匹配
- `dict_dcca.fdx` 和 `dict_dcca_3gpp.fdx` 必须加载，否则无法解析 Credit-Control AVP
- `NoRelay` 表示 OCS 不转发消息，只处理本地请求

---

## 5. SMF Gy Peer 配置

SMF 的 freeDiameter 配置（`smf.conf`）中需添加 OCS peer：

```text
ConnectPeer = "ocs.epc.mnc001.mcc417.3gppnetwork.org" {
    ConnectTo = "10.10.0.139"; No_TLS; Port = 3892;
};
```

SMF 的 `smf.yaml` 中需启用 Gy：

```yaml
smf:
  freeDiameter: /usr/local/src/open5gs/install/etc/freeDiameter/smf.conf
```

SMF 会在 UE attach 时自动向 OCS 发送 Gy CCR-I。

---

## 6. S-CSCF Ro Peer 配置（Kamailio）

### scscf.xml

```xml
<Peer FQDN="ocs.epc.mnc001.mcc417.3gppnetwork.org"
      Realm="epc.mnc001.mcc417.3gppnetwork.org"
      port="3892"/>
<DefaultRoute FQDN="ocs.epc.mnc001.mcc417.3gppnetwork.org" metric="10"/>
```

### scscf.cfg

```text
#!define RO_FORCED_PEER "ocs.epc.mnc001.mcc417.3gppnetwork.org"
#!define RO_DESTINATION "ocs.epc.mnc001.mcc417.3gppnetwork.org"
#!define WITH_RO
#!define WITH_RO_TERM
```

| 定义 | 说明 |
|------|------|
| `WITH_RO` | 启用 Ro 接口（CCR-I/U/E） |
| `WITH_RO_TERM` | 启用 Ro 终止（CCR-T） |
| `RO_FORCED_PEER` | 强制指定 Ro Diameter peer |
| `RO_DESTINATION` | Ro 消息目标地址 |

### SMS Event Charging（MESSAGE 路由）

S-CSCF 在 `route[orig]` 中对 SIP MESSAGE 调用 `Ro_CCR_Event()`，在转发 SMSC 前完成计费：

```text
# kamailio_scscf.cfg route[orig]
#!ifdef WITH_RO
    if (is_method("MESSAGE")) {
        $var(cc_ret) = Ro_CCR_Event();
        if ($var(cc_ret) < 0) {
            sl_send_reply("402","Payment Required");
            exit;
        }
    }
#!endif
```

`Ro_CCR_Event()` 是 Kamailio `ims_charging` 模块新增的同步函数，发送 CCR-E（EVENT_REQUEST）到 OCS，匹配 `sms_rg4001_si1` 规则扣费。

---

## 7. MongoDB Collections

| Collection | 用途 | 关键字段 |
|------------|------|----------|
| `ocs_subscribers` | 用户信息 | imsi, msisdn, status, plan_id |
| `ocs_balances` | 余额 | data_total/used/reserved/available, voice_total/used/reserved/available, sms_total/used/available |
| `ocs_tariff_plans` | 套餐计划 | plan_id, rules[] |
| `ocs_sessions` | Diameter 会话 | session_id, imsi, state, interface_type |
| `ocs_usage_records` | 使用记录 | session_id, cc_request_type, used_seconds, total_octets, used_events |
| `ocs_reservations` | quota 预留 | session_id, reserved_octets, state |
| `ocs_events` | 审计事件 | event_type, operator, reason |

### Balance Invariant

```text
data_total = data_used + data_reserved + data_available
voice_total = voice_used + voice_reserved + voice_available
sms_total = sms_used + sms_available
```

---

## 8. Tariff Plan 结构

默认套餐 `plan_default_10gb` 包含四条规则：

| rule_id | APN | charging_type | Rating-Group | Service-Identifier | quota_per_grant | unit |
|---------|-----|---------------|-------------|-------------------|-----------------|------|
| `internet_rg1001_si1` | internet | data_volume | 1001 | 1 | 10485760 (10MB) | octets |
| `ims_rg2001_si2` | ims | free | 2001 | 2 | 10485760 | octets |
| `voice_rg3001_si1` | ims | voice_time | 3001 | 1 | 60 | seconds |
| `sms_rg4001_si1` | ims | sms_event | 4001 | 1 | 1 | events |

- `data_volume`：按流量扣费，创建 reservation
- `free`：免费，不创建 reservation
- `voice_time`：按通话时长扣费，创建 voice reservation
- `sms_event`：按短信条数扣费，EVENT_REQUEST 一次性扣费，无 reservation

---

## 9. Build / Install

```bash
cd /usr/local/src/open5gs

# 编译
meson setup build --prefix=/usr/local/src/open5gs/install
ninja -C build

# 安装
ninja -C build install

# 验证
/usr/local/src/open5gs/install/bin/ocsd --help
```

---

## 10. 启停管理

### Screen 方式（开发环境）

```bash
# 创建 screen 会话
screen -dmS ocs

# 进入 screen
screen -x ocs

# 启动 OCS
cd /usr/local/src/open5gs/install
./bin/ocsd

# 退出 screen（OCS 继续运行）
# Ctrl+A, D

# 重新进入
screen -x ocs
```

### systemd 方式（生产环境）

```bash
# 启动
sudo systemctl start open5gs-ocsd

# 停止
sudo systemctl stop open5gs-ocsd

# 状态
sudo systemctl status open5gs-ocsd

# 日志
sudo journalctl -u open5gs-ocsd -f
```

---

## 11. 验证部署

```bash
# 1. 检查进程
ps aux | grep ocsd

# 2. 检查端口
ss -lntup | grep -E "3892|9090"

# 3. 检查健康状态
curl -s http://127.0.0.17:9090/ocs-info | jq .

# 4. 检查 Diameter 连接
grep "CONNECTED TO" /usr/local/src/open5gs/install/var/log/open5gs/ocs.log

# 5. 检查 MongoDB
mongosh open5gs --eval 'db.ocs_subscribers.countDocuments()'
```

预期输出：

```text
ocs-info: status=ok, diameter=gy, mongodb=connected
日志: CONNECTED TO 'smf.epc.mnc001.mcc417.3gppnetwork.org'
日志: CONNECTED TO 'scscf.ims.mnc001.mcc417.3gppnetwork.org'
```
