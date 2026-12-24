# Open RAN Near-RT RIC — Multi-UE Closed-Loop KPM, E2SM-RC & Non-RT RIC A1 Lab (`v4.0.0`)

[![Live Demo](https://img.shields.io/badge/Live_Demo-Online-brightgreen?style=for-the-badge&logo=googlechrome&logoColor=white)](https://openran.mittag1001.com)
[![License](https://img.shields.io/badge/License-MIT-blue?style=for-the-badge)](LICENSE)
[![Platform](https://img.shields.io/badge/Platform-Raspberry_Pi-red?style=for-the-badge&logo=raspberrypi&logoColor=white)](https://www.raspberrypi.com/)

End-to-end **Open RAN Closed-Loop Control, Intent-Based A1 Governance & Multi-UE Observability** proof-of-concept running natively on **ARM64 (Raspberry Pi 5, Ubuntu 24.04)**.

This laboratory implements a complete **O-RAN Alliance** control hierarchy: a custom **C++17 xApp** connected to a **Near-RT RIC (FlexRIC)** subscribes to **E2SM-KPM v3.0** radio indicators over the open **E2 (SCTP)** interface across multiple concurrent UEs, performs conservative root-cause diagnosis, dispatches deterministic **E2SM-RC (Radio Bearer Control / QoS Flow Mapping)** commands governed dynamically by **Non-RT RIC A1 Policies (`A1-P`)**, verifies post-action RAN impact (*Before vs. After*), and executes **verified automatic rollback** with adaptive anti-oscillation backoff.

![Open RAN Multi-UE Closed-Loop KPM + E2SM-RC + A1 Dashboard](docs/dashboard-preview.png)

### Live Terminal & Near-RT RIC Execution (C++17 xApp + E2 Agent)

<img src="docs/demo.gif" alt="Open RAN Near-RT RIC Live Telemetry Stream" width="100%" />
<br/>
<img src="docs/docker_stats_cmder.png" alt="E2SM-RC Closed-Loop Control, Rollback Verification and ARM64 Container Footprint" width="100%" />

## Architecture (`v4.0.0`)

```mermaid
flowchart LR
    GNB["5G gNB / E2 Node<br/>(Multi-UE E2 Agent)"] <-- "E2 Interface (SCTP)<br/>E2SM-KPM v3.0 & E2SM-RC" --> RIC["Near-RT RIC<br/>(FlexRIC)"]
    RIC <-- "E2AP Indication & Control<br/>(Per-UE DRB.UEThpDl/Ul + QoS Flow)" --> XAPP["Multi-UE Closed-Loop xApp<br/>(C++17 + Bounded Queue + A1 Sync)"]
    XAPP -- "Async Telemetry & RC Audit<br/>(HTTP Keep-Alive / JSON)" --> API["Near-RT / Non-RT RIC Backend<br/>(Java 21 + Spring Boot 3.4<br/>Virtual Threads)"]
    API <-- "A1 Policy Sync & Enforcement ACK<br/>(GET/PUT /api/v1/a1/policies)" --> XAPP
    API -- "JPA + Flyway (V1..V4)" --> DB[("PostgreSQL 16")]
    API -- "Triple SSE Streams<br/>(kpm, rc-action, a1-policy)" --> NGINX["Nginx Reverse Proxy"]
    NGINX --> UI["Multi-UE & A1 Governance Cockpit<br/>(Angular 19 + Signals)"]
    NGINX --> CF["Cloudflare Tunnel<br/>(Zero-Trust HTTPS Edge)"]
```

> **Methodological Note on E2 Metrics & Causality:** When an E2 Node reports `RRU.PrbTotDl` (used PRBs) without reporting total carrier capacity (`RRU.PrbAvailDl`) or RF indicators (`SINR`/`CQI`), the xApp explicitly classifies SLA violations as `SLA_BREACH_UNKNOWN_CAUSE` rather than falsely inferring cell congestion. Similarly, post-action throughput variations on stochastic emulators are audited with separated **E2 Protocol Ack**, **RAN Efficacy**, and **Lifecycle State** dimensions.

## Components

1. **`xapp-cpp/` (C++17 Multi-UE Near-RT Closed-Loop xApp):**
   - Connects to FlexRIC (`libe42_xapp`) and subscribes to `E2SM-KPM` report styles exposing per-UE throughput (`DRB.UEThpDl`, `DRB.UEThpUl`) and PRB usage (`RRU.PrbTotDl/Ul`), preserving original `collectStartTime` timestamps.
   - Maintains isolated per-UE state machines (`std::unordered_map<uint64_t, UeControlContext>`) supporting concurrent UEs (`XAPP_SIMULATE_EXTRA_UES` configurable for bench multi-UE stress testing).
   - Consumes **Non-RT RIC A1 Policies** (`slaMinDlKbps`, `triggerSamples`, `verifySamples`, `cooldownMs`, `controlEnabled`, and per-UE `targetUeId` scoping) on a dedicated non-blocking background thread and stamps the enforced policy version onto every `E2SM-RC` audit record.
   - Executes `E2SM-RC` **Style 1 (Radio Bearer Control / QoS Flow Mapping)** guarded by hysteresis, adaptive exponential backoff (`15s -> 30s -> 60s`), statistical window verification, **verified automatic rollback** (`QFI=10 -> QFI=1`), and a mandatory post-rollback stabilization window (`2x cooldown`).

2. **`backend-java/` (Java 21 + Spring Boot 3.4):**
   - Uses Java 21 **Virtual Threads** (`spring.threads.virtual.enabled=true`) for concurrent telemetry ingestion, `E2SM-RC` audit persistence, and **Non-RT RIC A1 Policy Management** (`/api/v1/a1/policies/active`).
   - Enforces parameter-level policy acknowledgment (`POST /api/v1/a1/policies/active/ack`) verifying exact policy timestamp and effective xApp parameters before transitioning state to `ENFORCED`.
   - Manages **PostgreSQL 16** schema evolution via **Flyway** (`V1` to `V4`) with per-UE composite indexing and triple real-time **SSE** broadcasting.

3. **`dashboard-angular/` (Angular + Signals):**
   - Reactive cockpit built with standalone components and Angular Signals (`signal()`, `computed()`) featuring a **Multi-UE Context Selector** (consolidated cell view or per-UE drill-down) and a live **Non-RT RIC A1 Governance Panel** with instant operational presets (*FWA Default*, *High-Priority Enterprise SLA*, *Observation Only*).
   - Displays transparent **RC Efficacy** with explicit numerator, denominator, and excluded actions count (`rollbacks / observing`) alongside the active A1 SLA threshold.

4. **Cloud-Native Deployment & CI/CD (`.github/workflows/ci-cd.yml` & `docker-compose.yml`):**
   - Path-filtered native `linux/arm64` container builds published to GitHub Container Registry (`ghcr.io`), orchestrated with PostgreSQL, Nginx, and **Cloudflare Tunnel**.

## Quick Start

### 1. Start the Cloud-Native Stack (Docker Compose)

```bash
cp .env.example .env
docker compose pull
docker compose up -d
```

### 2. Build & Run the Open RAN Layer (Near-RT RIC + E2 Agent + C++17 xApp)

Open three terminals (or `tmux` panes):

```bash
# Terminal 1: Near-RT RIC
./flexric/build/examples/ric/nearRT-RIC

# Terminal 2: Emulated 5G gNB (E2 Agent supporting E2SM-KPM & E2SM-RC)
./flexric/build/examples/emulator/agent/emu_agent_gnb

# Terminal 3: Multi-UE Closed-Loop KPM + E2SM-RC + A1 xApp
cd xapp-cpp && mkdir -p build && cd build
cmake .. && make -j\$(nproc)
set -a && source ../../.env && set +a
./xapp_throughput_monitor
```

## Evolution & Release History

* **[`v4.0.0`](https://github.com) — Multi-UE Closed-Loop Isolation & Per-UE A1 Policy Scoping:**
  * Added isolated per-UE state machines, Flyway `V4` multi-UE indexing, `?ueId` backend filtering, and a live **UE Context Selector** in the Angular cockpit (`Consolidated Cell` vs. `Individual UE`).
  * Enabled **A1 Policy Target Scoping (`targetUeId`)** allowing Non-RT RIC policies to govern either the entire cell or a specific priority UE.
* **[`v3.1.0`](https://github.com) — Non-RT RIC A1 Policy Engine, Anti-Oscillation & Auditable Metrics:**
  * Implemented live `A1-P` policy management (`GET/PUT /api/v1/a1/policies/active`) with verified xApp parameter acknowledgment (`ENFORCED`) and policy version stamping on every `E2SM-RC` decision.
  * Added post-rollback stabilization windows (`2x cooldown`), adaptive backoff (`15s -> 30s -> 60s`), and explicit numerator/denominator/excluded breakdown in efficacy KPIs.
* **[`v2.2.0`](https://github.com) — Semantic SLA Breach Diagnosis & Statistical Verification:**
  * Introduced `SLA_BREACH_UNKNOWN_CAUSE` to distinguish confirmed SLA violations from missing E2 Node capacity/RF metrics, plus multi-sample moving-average action verification.
* **[`v2.1.0`](https://github.com) — Hardened Closed-Loop E2SM-RC Control & Verified Rollback:**
  * Added post-rollback RAN verification (`REVERTED_VERIFIED` / `REVERTED_LOW_DL`) and decoupled **E2 Protocol Ack**, **RAN Efficacy**, and **Lifecycle State**.
* **[`v1.0.0`](https://github.com) — End-to-End E2SM-KPM Telemetry & SLA Baseline:**
  * Initial proof-of-concept subscribing to `E2SM-KPM v3.0` on ARM64 (Raspberry Pi 5) with Java 21 Virtual Threads, PostgreSQL 16, and Angular Signals.

## Use Case Context

In **5G FWA (Fixed Wireless Access)** and **Private 5G** networks, operators require deterministic SLA enforcement across heterogeneous subscribers sharing constrained radio cells. By uniting **Non-RT RIC A1** intent governance, **E2SM-KPM** multi-UE observability, and **E2SM-RC** closed-loop actuation—guarded by hysteresis, adaptive backoff, and verified rollback—this project demonstrates a production-inspired Open RAN control architecture on edge ARM64 hardware.
