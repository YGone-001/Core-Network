<p align="center">
  <img src="assets/xCloud_picture.png" alt="xCloud" width="140">
</p>

# xCloud Core Network

**English** | [简体中文](README.zh-CN.md)

xCloud is a core network product covering 4G EPC and 5G SA.

## Network Elements and Interfaces

### 4G EPC

- **MME**: S1-MME (S1AP/NAS), S11 (GTP-C), S6a (Diameter)
- **SGW-C**: S11, S5/S8-C, Sxa (PFCP)
- **SGW-U**: S1-U, S5/S8-U (GTP-U), Sxa (PFCP)
- **PGW-C**: S5/S8-C, Gx, Gy, N4 (PFCP)
- **PGW-U**: S5/S8-U (GTP-U), N4 (PFCP), N6
- **HSS**: S6a (Diameter)
- **PCRF**: Gx (Diameter)
- **OCS**: Gy, Ro, Sy (Diameter)

### 5G SA

- **AMF**: N1/N2 (NGAP/NAS), SBI
- **SMF**: N4 (PFCP), SBI, N7, N10, Gy
- **UPF**: N3 (GTP-U), N4 (PFCP), N6
- **AUSF / UDM / UDR**: SBI
- **PCF**: N7/N15, SBI
- **NRF / SCP**: SBI registration and discovery
- **NSSF / BSF / SEPP**: SBI
- **OCS**: Gy, Ro, Sy

## Prerequisites

Ubuntu 24.04 with:

```text
build-essential meson ninja-build pkg-config
libsctp-dev libssl-dev libgcrypt20-dev libmongoc-dev libbson-dev
libyaml-dev libmicrohttpd-dev libcurl4-gnutls-dev libnghttp2-dev
libtins-dev libtalloc-dev
```

## Build

```bash
./compile.sh                 # development build: build/ -> install/
./compile.sh R50V208p1       # explicit version
./lic_compile.sh R50V208p1   # delivery build: build-lic/ -> lic_install/ (stripped)
```

- Third-party dependencies (freeDiameter, libtins, prometheus-client-c, usrsctp)
  are vendored under `subprojects/`; no network access is required.
- Each daemon reports its product name and version via `-v`
  (for example `xcloud-gnc-amf R50V208p1`).
- SMF and UPF also build PGW-C/PGW-U variants (`pgwcd`, `pgwud`).

## Deployment and Runtime

- Daemons are started manually inside `screen` sessions; systemd is not used.
- Binaries: `<prefix>/bin/` (`mmed`, `sgwcd`, `sgwud`, `smfd`, `upfd`, `amfd`, `ocsd`, ...)
- Configuration: `<prefix>/etc/xcloud/`
- Logs: `<prefix>/var/log/xcloud/`
- Database: `mongodb://localhost/xcloud`

## Configuration

- `configs/xcloud/*.yaml.in`: per-network-element configuration templates
- `configs/freeDiameter/*.conf.in`: Diameter configuration templates
- `configs/systemd/xcloud-<series>-<ne>.service.in`: systemd unit templates

## Testing

- Unit and integration suites: `ninja -C build test`
- OCS regression scripts: `misc/tools/ocs/`

## Documentation

- OCS documentation: `docs/ocs/`
- OCS operations tooling: `misc/tools/ocs/README-OCS.md`

## Delivery Packaging

Delivery artifacts are produced by `lic_compile.sh` into `lic_install/` and packaged
with the separate packaging repository.
