<p align="center">
  <img src="assets/xCloud_picture.png" alt="xCloud" width="140">
</p>

# xCloud 核心网

[English](README.md) | **简体中文**

xCloud 是覆盖 4G EPC 与 5G SA 的核心网产品。

## 网元与接口

### 4G EPC

- **MME**：S1-MME（S1AP/NAS）、S11（GTP-C）、S6a（Diameter）
- **SGW-C**：S11、S5/S8-C、Sxa（PFCP）
- **SGW-U**：S1-U、S5/S8-U（GTP-U）、Sxa（PFCP）
- **PGW-C**：S5/S8-C、Gx、Gy、N4（PFCP）
- **PGW-U**：S5/S8-U（GTP-U）、N4（PFCP）、N6
- **HSS**：S6a（Diameter）
- **PCRF**：Gx（Diameter）
- **OCS**：Gy、Ro、Sy（Diameter）

### 5G SA

- **AMF**：N1/N2（NGAP/NAS）、SBI
- **SMF**：N4（PFCP）、SBI、N7、N10、Gy
- **UPF**：N3（GTP-U）、N4（PFCP）、N6
- **AUSF / UDM / UDR**：SBI
- **PCF**：N7/N15、SBI
- **NRF / SCP**：SBI 注册与发现
- **NSSF / BSF / SEPP**：SBI
- **OCS**：Gy、Ro、Sy

## 环境依赖

Ubuntu 24.04，需安装：

```text
build-essential meson ninja-build pkg-config
libsctp-dev libssl-dev libgcrypt20-dev libmongoc-dev libbson-dev
libyaml-dev libmicrohttpd-dev libcurl4-gnutls-dev libnghttp2-dev
libtins-dev libtalloc-dev
```

## 构建

```bash
./compile.sh                 # 开发构建：build/ -> install/
./compile.sh R50V208p1       # 指定版本
./lic_compile.sh R50V208p1   # 交付构建：build-lic/ -> lic_install/（自动 strip）
```

- 第三方依赖（freeDiameter、libtins、prometheus-client-c、usrsctp）已 vendor 到
  `subprojects/`，构建无需联网；
- 每个网元通过 `-v` 输出产品名与版本（例如 `xcloud-gnc-amf R50V208p1`）；
- SMF、UPF 同时构建 PGW-C/PGW-U 变体（`pgwcd`、`pgwud`）。

## 部署与运行

- 各网元在 `screen` 会话中手动启动，不使用 systemd；
- 二进制：`<部署前缀>/bin/`（`mmed`、`sgwcd`、`sgwud`、`smfd`、`upfd`、`amfd`、`ocsd` 等）
- 配置：`<部署前缀>/etc/xcloud/`
- 日志：`<部署前缀>/var/log/xcloud/`
- 数据库：`mongodb://localhost/xcloud`

## 配置

- `configs/xcloud/*.yaml.in`：各网元配置模板
- `configs/freeDiameter/*.conf.in`：Diameter 配置模板
- `configs/systemd/xcloud-<系列>-<ne>.service.in`：systemd 单元模板

## 测试

- 单元与集成测试：`ninja -C build test`
- OCS 回归脚本：`misc/tools/ocs/`

## 文档

- OCS 文档：`docs/ocs/`
- OCS 运维工具说明：`misc/tools/ocs/README-OCS.md`

## 交付打包

交付件由 `lic_compile.sh` 生成到 `lic_install/`，由独立的打包仓完成 deb 打包。
