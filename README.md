# Open RAN Near-RT RIC — Closed-Loop KPM Telemetry & E2SM-RC Control Lab (`v2.1.0`)

[![Live Demo](https://img.shields.io/badge/Live_Demo-Online-brightgreen?style=for-the-badge&logo=googlechrome&logoColor=white)](https://openran.mittag1001.com)
[![License](https://img.shields.io/badge/License-MIT-blue?style=for-the-badge)](LICENSE)
[![Platform](https://img.shields.io/badge/Platform-Raspberry_Pi-red?style=for-the-badge&logo=raspberrypi&logoColor=white)](https://www.raspberrypi.com/)

End-to-end **Open RAN Closed-Loop Control & Observability** proof-of-concept running natively on **ARM64 (Raspberry Pi 5, Ubuntu 24.04)**.

Starting from `v2.0.0` / `v2.1.0`, this laboratory goes beyond passive telemetry: a custom **C++17 xApp** connected to a **Near-RT RIC (FlexRIC)** subscribes to **E2SM-KPM v3.0** radio indicators over the open **E2 (SCTP)** interface, performs deterministic root-cause diagnosis, dispatches real **E2SM-RC (Radio Bearer Control / QoS Flow Mapping)** commands to mitigate SLA degradation, verifies post-action impact (*Before vs. After*), and executes **verified automatic rollback** if throughput degrades.

![Open RAN Closed-Loop KPM + E2SM-RC Dashboard](docs/dashboard-preview.png)

### Live Terminal & Near-RT RIC Execution (C++17 xApp + E2 Agent)

<img src="docs/demo.gif" alt="Open RAN Near-RT RIC Live Telemetry Stream" width="100%" />
<br/>
<img src="docs/docker_stats_cmder.png" alt="E2SM-RC Closed-Loop Control, Rollback Verification and ARM64 Container Footprint" width="100%" />

## Architecture

```mermaid
flowchart LR
    GNB["Emulated 5G gNB<br/>(E2 Agent)"] <-- "E2 Interface (SCTP)<br/>E2SM-KPM v3.0 & E2SM-RC" --> RIC["Near-RT RIC<br/>(FlexRIC)"]
    RIC <-- "E2AP Indication & Control<br/>(DRB.UEThpDl/Ul + QoS Flow)" --> XAPP["Closed-Loop xApp<br/>(C++17 + Bounded Queue)"]
    XAPP -- "Async HTTP POST / JSON<br/>(Contract v1 + RC Audit)" --> API["Telemetry & Control API<br/>(Java 21 + Spring Boot 3.4<br/>Virtual Threads)"]
    API -- "JPA + Flyway" --> DB[("PostgreSQL 16")]
    API -- "Dual SSE Streams<br/>(kpm-event & rc-action-event)" --> NGINX["Nginx Reverse Proxy"]
    NGINX --> UI["Closed-Loop Cockpit<br/>(Angular + Signals)"]
    NGINX --> CF["Cloudflare Tunnel<br/>(HTTPS Edge)"]
```

> **Note on Emulator Behavior:** While `emu_agent_gnb` validates the `E2SM-RC` control protocol (`CONTROL_ACKNOWLEDGE`), it generates stochastic throughput without persistent Physical Resource Block (PRB) allocation. As a result, `IMPROVED`, `UNCHANGED`, and `DEGRADED -> ROLLED_BACK` outcomes occur naturally during bench testing.

## Components

1. **`xapp-cpp/` (C++17 Near-RT Closed-Loop xApp):**
   - Connects to FlexRIC (`libe42_xapp`) and subscribes to `E2SM-KPM` report styles exposing per-UE throughput (`DRB.UEThpDl`, `DRB.UEThpUl`) and PRB indicators (`RRU.PrbTotDl/Ul`), preserving original `collectStartTime` timestamps.
   - Decouples the near-RT E2 callback from network I/O via a thread-safe `BoundedHttpQueue` and a persistent keep-alive worker thread.
   - Classifies root causes explicitly (`NORMAL`, `CELL_CONGESTION`, `RF_INTERFERENCE`, `INSUFFICIENT_DATA`) to prevent false positives when RF/PRB metrics are absent.
   - Executes deterministic closed-loop actuation over `E2SM-RC` (**Style 1 — Radio Bearer Control / QoS Flow Mapping**) guarded by 3-sample hysteresis, cooldown windows, post-action verification (*Before vs. After*), and **verified automatic rollback** (`QFI=10 -> QFI=1`).

2. **`backend-java/` (Java 21 + Spring Boot 3.4):**
   - Leverages Java 21 **Virtual Threads** (`spring.threads.virtual.enabled=true`) for concurrent ingestion (`POST /api/v1/telemetry` and `POST /api/v1/control-actions`), **Flyway** versioned migrations (`V1`/`V2`) on **PostgreSQL 16**, idempotent deduplication, RFC 7807 `ProblemDetail` validation, and dual real-time **SSE** broadcasting.

3. **`dashboard-angular/` (Angular + Signals):**
   - Reactive dual-cockpit UI built with standalone components and Angular Signals (`signal()`, `computed()`) separating **E2 Protocol Ack** (`ACKED`/`REJECTED`), **RAN Efficacy** (`IMPROVED`/`UNCHANGED`/`DEGRADED`/`REVERTED_VERIFIED`), and **Lifecycle State** (`EXECUTED`/`ROLLED_BACK`), alongside decoupled SLA compliance and RC efficacy KPIs.

4. **Cloud-Native Deployment & CI/CD (`.github/workflows/ci-cd.yml` & `docker-compose.yml`):**
   - Path-filtered multi-arch (`linux/arm64`) container builds published to GitHub Container Registry (`ghcr.io`), orchestrated with PostgreSQL, Nginx, and **Cloudflare Tunnel** for zero-trust HTTPS access.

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

# Terminal 3: Closed-Loop KPM + E2SM-RC xApp
cd xapp-cpp && mkdir -p build && cd build
cmake .. && make -j\$(nproc)
set -a && source ../../.env && set +a
./xapp_throughput_monitor
```

## Evolution & Release History

* **[`v2.1.0`](https://github.com) — Hardened Closed-Loop E2SM-RC Control & Verified Rollback:**
  * Added post-rollback RAN verification window (`REVERTED_VERIFIED` / `REVERTED_LOW_DL`) so reversals are confirmed via actual air-interface throughput rather than protocol `ACKED` alone.
  * Decoupled three audit dimensions in the UI and payload: **E2 Protocol Ack**, **RAN Efficacy**, and **Execution Lifecycle State**.
  * Separated **SLA Compliance (%)** (valid DL samples) from **RC Control Efficacy (%)** (evaluated interventions) and preserved `E2SM-KPM` `collectStartTime` origin timestamps.
* **[`v2.0.0`](https://github.com) — Closed-Loop E2SM-RC Actuation & Causality Audit:**
  * Added real `E2SM-RC` Style 1 (*Radio Bearer Control / QoS Flow Mapping*) actuation, 3-sample hysteresis, cooldown, automatic rollback, Flyway migrations (`V1`/`V2`), and dual SSE streaming.
* **[`v1.0.0`](https://github.com) — End-to-End E2SM-KPM Telemetry & SLA Baseline:**
  * Initial proof-of-concept subscribing to `E2SM-KPM v3.0` on ARM64 (Raspberry Pi 5) with Java 21 Virtual Threads, PostgreSQL 16, and Angular Signals.

## Use Case Context

In **5G FWA (Fixed Wireless Access)** and **Private 5G** deployments, operators lose granular visibility and control once traffic leaves the fiber core over the RF air interface. By combining **E2SM-KPM** observability with **E2SM-RC** closed-loop actuation—guarded by hysteresis, cooldown, and verified rollback—this lab demonstrates how software-defined RAN intelligence can detect and remediate per-UE QoS degradation in near-real-time.
