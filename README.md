# Open RAN Near-RT RIC — Real 5G SA Closed-Loop KPM, E2SM-RC & Non-RT RIC A1 Lab (`v5.1.0`)

[![Live Demo](https://img.shields.io/badge/Live_Demo-Online-brightgreen?style=for-the-badge&logo=googlechrome&logoColor=white)](https://openran.mittag1001.com)
[![License](https://img.shields.io/badge/License-Apache_2.0-blue?style=for-the-badge)](LICENSE)
[![Platform](https://img.shields.io/badge/Platform-Raspberry_Pi-red?style=for-the-badge&logo=raspberrypi&logoColor=white)](https://www.raspberrypi.com/)

An end-to-end **5G Standalone (SA) + Open RAN Closed-Loop Control, Policy-Driven Governance & Real-Time RAN Observability** experimental testbed running natively on **ARM64 (Raspberry Pi 5, Ubuntu 24.04)**.

---

## Research Problem, Implementation & Experimental Rigor

* **What Problem It Solves:** Autonomous Radio Resource Management (RRM) in disaggregated 5G networks requires reconciling two distinct control timescales: deterministic, sub-second closed-loop actuation and high-level analytical intelligence—without relying on proprietary hardware or opaque black-box simulations.
* **How It Was Implemented (Hybrid Architecture Vision):** In **`v5.1.0`**, this testbed integrates a full open-source **3GPP 5G SA stack** (**Open5GS 5GC** + disaggregated **OCUDU gNB** + **srsUE** over ZeroMQ baseband IQ) with an **O-RAN Near-RT RIC (FlexRIC)** and a native **C++17 xApp**. The xApp handles the time-critical Near-RT loop—subscribing to **E2SM-KPM v3.0** indicators over **E2AP (SCTP)**, fusing disaggregated **CU-UP + DU** telemetry streams, evaluating SLA compliance governed by dynamic **A1-inspired policies**, and dispatching **E2SM-RC (Style 2 — Radio Resource Allocation Control / Action 6: Slice PRB Quota)** requests (`build_rc_prb_quota_ctrl_req`). By design, this low-latency **C++17 Near-RT** foundation prepares the testbed for a **hybrid multi-language O-RAN architecture**, coupling deterministic C++17 execution (`< 1 s`) with **Python-based Non-RT RIC rApps** (`> 1 s`) for ML-driven policy synthesis.
* **Experimental Rigor & Scope Boundaries:** Every telemetry metric, control request, E2AP acknowledgment, and post-actuation RAN verification is persisted and audited with strict protocol honesty. **Note on O-RAN Scope:** `v5.1.0` validates the **C++17 Near-RT RIC + xApp + E2 interface** over a real 5G SA stack alongside a custom REST-based **A1-inspired Policy Engine**; the **Python Non-RT RIC / rApp** analytical tier and standardized O-RAN `A1-P`/`R1` interfaces are explicitly scoped for `v6.0.0`.

![Open RAN 5G SA Closed-Loop KPM + E2SM-RC + A1 Dashboard](docs/dashboard-preview.png)

### Live End-to-End 5G SA & Open RAN Closed-Loop Execution (`Open5GS` + `OCUDU gNB` + `srsUE` + `FlexRIC` + `C++17 xApp`)

![End-to-End 5G Network Deployment on ARM: Integrating Open5GS Core, OCUDU gNB, and srsUE with FlexRIC Near-RT RIC via ZeroMQ](docs/demo.png)

<br/>

## Architecture (`v5.1.0` — Real 5G SA + Open RAN)

```mermaid
flowchart LR
    UE["5G SA Virtual UE<br/>(srsUE + USIM / ZMQ RF)"] <-- "5G NR Uu (Band n3, 20 MHz, 106 PRBs)<br/>ZeroMQ Baseband IQ" --> GNB["Disaggregated 5G gNB<br/>(OCUDU CU-CP + CU-UP + DU)"]
    GNB <-- "N2 (NGAP/SCTP) & N3 (GTP-U)" --> CORE["5G Standalone Core<br/>(Open5GS v2.8.0: AMF/SMF/UPF)"]
    GNB <-- "E2 Interface (SCTP)<br/>E2SM-KPM v3.0 & E2SM-RC Style 2" --> RIC["Near-RT RIC<br/>(FlexRIC)"]
    RIC <-- "E2AP Indication & Control<br/>(Split CU-UP + DU Fusion)" --> XAPP["Closed-Loop xApp<br/>(C++17 + Bounded Queue + Policy Sync)"]
    XAPP -- "Async Telemetry & RC Audit<br/>(HTTP Keep-Alive / JSON)" --> API["Telemetry & A1-Inspired Policy Backend<br/>(Java 21 + Spring Boot 3.4<br/>Virtual Threads)"]
    API <-- "Policy Sync & Enforcement ACK<br/>(GET/PUT /api/v1/a1/policies)" --> XAPP
    API -- "JPA + Flyway (V1..V4)" --> DB[("PostgreSQL 16")]
    API -- "Triple SSE Streams<br/>(kpm, rc-action, a1-policy)" --> NGINX["Nginx Reverse Proxy"]
    NGINX --> UI["5G SA & Policy Governance Cockpit<br/>(Angular 19 + Signals)"]
    NGINX --> CF["Cloudflare Tunnel<br/>(Zero-Trust HTTPS Edge)"]
```

> **Methodological Note on Scientific Transparency & E2SM-RC Actuation:**
> * **Physical RAN Metrics (`E2SM-KPM`):** On the real `OCUDU gNB` stack (`Band n3`, `20 MHz`, `106 PRBs`), periodic RLC/MAC reporting delivers authentic user-plane throughput (`DRB.UEThpDl` validated at **6 Mbps nominal eMBB profiles** during continuous 24/7 ARM64 co-execution, with peak bursts up to **~28–35 Mbps** under isolated CPU headroom) and physical PRB utilization (`RRU.PrbTotDl`). When an E2 Node omits total carrier capacity or RF indicators (`SINR`/`CQI`), SLA breaches are conservatively classified as `SLA_BREACH_UNKNOWN_CAUSE` instead of guessing congestion.
> * **Protocol Honesty (`E2SM-RC Style 2 / Action 6`):** `OCUDU gNB` natively exposes `E2SM-KPM` telemetry and supports **E2SM-RC Style 2 (Radio Resource Allocation Control — Action 6: Slice PRB Quota)** over `E2AP` (`ngran_gNB_DU`), accepting compliant PRB quota control requests (`build_rc_prb_quota_ctrl_req`) with **`E2AP RIC_CONTROL_ACKNOWLEDGE` (`ACKED`)**. Following the protocol acknowledgment, the C++17 xApp executes a deterministic statistical moving-average window to verify whether actual downlink throughput (`DRB.UEThpDl`) improves under the active traffic profile—transparently auditing whether the quota yields a verified RAN gain (`IMPROVED -> EXECUTED`) or remains bounded by virtual ZeroMQ/single-slice traffic demand (`NOT_IMPROVED`), alongside automatic rollback verification.
> * **A1 Governance Boundary:** The policy engine (`/api/v1/a1/policies`) implements an **A1-inspired intent model** (dynamic SLA thresholds, trigger/verification windows, cooldowns, and per-UE scoping with parameter-level xApp acknowledgment) rather than a full O-RAN Non-RT RIC / rApp framework.

### Hardware Resource Envelope & Empirically Measured Footprint (`ARM64 — 4 Cores / 16 GB RAM`)

| Subsystem / Layer | Execution Mode | Measured CPU Load | Measured RAM (RSS) | Architectural Role |
| :--- | :--- | :---: | :---: | :--- |
| **`OCUDU gNB` (CU-CP/CU-UP/DU)** | Native ARM64 | `~149%` (1.5 cores) | `~2.55 GiB` | 5G NR Baseband IQ (ZMQ) & E2 Agent |
| **`srsUE` (5G SA Virtual UE)** | Native ARM64 (`netns`) | `~161%` (1.6 cores) | `~0.80 GiB` | 5G NR Uu Baseband IQ & User-Plane |
| **`Open5GS 5GC` (Core Network)** | Docker (`arm64`) | `~6.6%` | `~0.67 GiB` | AMF, SMF, UPF, AUSF, UDM, PCF, NRF |
| **`FlexRIC` + `C++17 xApp`** | Native ARM64 | `< 1.0%` | `< 0.05 GiB` | Deterministic Near-RT E2 Control Loop |
| **Telemetry API + DB + UI + Edge** | Docker (`arm64`) | `< 1.0%` | `~0.48 GiB` | Java 21, PostgreSQL 16, Angular, Tunnel |
| **Total System Envelope** | **Ubuntu 24.04 ARM64** | **`~3.2 / 4.0 cores`** | **`6.2 / 15.0 GiB`** | **~9.4 GiB RAM available; CPU-bound by ZMQ RF** |

![Empirical CPU and Memory Footprint on ARM64 Raspberry Pi 5](docs/hardware-footprint.png)

> **Architectural Implication for `v6.0.0` (Hybrid Edge-Server Split):** Empirical profiling confirms that software-defined 5G baseband emulation (`OCUDU gNB` + `srsUE` over ZeroMQ) consumes **~78% of the 4-core ARM64 CPU budget (`~310%` across 400%)**, whereas the native **C++17 Near-RT xApp** requires **`< 1%` CPU**. Consequently, deploying heavy ML training or multi-rApp orchestration directly on the edge ARM64 node would introduce scheduling jitter into real-time RAN threads. In `v6.0.0`, on-device Python rApps are constrained to **low-footprint statistical inference**, while compute-intensive Non-RT RIC and ML pipelines are decoupled to a dedicated **x86_64 (Xeon)** host across the standard O-RAN `A1` network boundary.

## Components

1. **`5G Standalone RAN & Core Stack` (`Open5GS v2.8.0` + `OCUDU gNB` + `srsUE`):**
   - **5G Core (`Open5GS`):** Full SA control and user plane (`AMF`, `SMF`, `UPF`, `AUSF`, `UDM`, `PCF`, `NRF`, `SCP`) with USIM Milenage authentication (`IMSI 001010123456789`) and `ogstun` GTP-U routing (`10.45.0.0/24`).
   - **5G NR gNB (`OCUDU`):** Split CU-CP / CU-UP / DU deployment operating on FDD Band `n3` (`1842.5 MHz DL / 1747.5 MHz UL`, `20 MHz` bandwidth, `106 PRBs`) with periodic RLC/MAC metrics enabled (`1000 ms` reporting granularity) and dual-node E2AP registration (`ngran_gNB_CUUP` + `ngran_gNB_DU`).
   - **5G UE (`srsUE` via ZeroMQ):** Network-isolated virtual UE (`ip netns ue1`) exchanging real IPv4/UDP/TCP user-plane flows (`iperf3` eMBB nominal bursts + controlled degradation cycles) over baseband IQ sockets (`tcp://127.0.0.1:2000-2001`).

2. **`xapp-cpp/` (C++17 Near-RT Closed-Loop xApp):**
   - Connects to FlexRIC (`libe42_xapp`) and performs **disaggregated E2 node fusion**: correlates per-UE RLC throughput (`DRB.UEThpDl/Ul`) with cell-level PRB allocation (`RRU.PrbTotDl`, normalized to `[0, 100]%`), preserving original `collectStartTime` timestamps.
   - Maintains isolated per-UE state machines (`std::unordered_map<uint64_t, UeControlContext>`) supporting both real single/multi-UE RAN sessions (`XAPP_SIMULATE_EXTRA_UES=0`) and bench multi-UE stress testing.
   - Synchronizes **A1-Inspired Dynamic Policies** (`slaMinDlKbps`, `triggerSamples`, `verifySamples`, `cooldownMs`, `controlEnabled`, and per-UE `targetUeId` scoping) on a dedicated non-blocking thread and stamps the enforced policy version onto every `E2SM-RC` audit record.
   - Dispatches **E2SM-RC Style 2 / Action 6 (`RC_STYLE2_SLICE_PRB_QUOTA` via `build_rc_prb_quota_ctrl_req`)** targeting the DU node (`ngran_gNB_DU`), guarded by hysteresis, adaptive exponential backoff (`15s -> 30s -> 60s`), statistical window verification, and **verified automatic rollback**.
   - **Modular C++17 Layered Architecture (*Opaque Boundary Pattern*):** Decomposed into 12 cohesive units (`app_config`, `cell_state`, `json_utils`, `http_outbox`, `network_workers`, `kpm_telemetry`, `e2_ric_engine`, and a ~55-line RAII `main.cpp`). All FlexRIC C/ASN.1 headers are strictly confined to `src/e2_ric_engine.cpp`, preserving 100% pure C++17 portability across Near-RT RIC SDKs (e.g., OSC RIC) and `< 1 s` incremental ARM64 builds.

3. **`backend-java/` (Java 21 + Spring Boot 3.4):**
   - Uses Java 21 **Virtual Threads** (`spring.threads.virtual.enabled=true`) for concurrent telemetry ingestion, `E2SM-RC` audit persistence, and **Dynamic Policy Management** (`/api/v1/a1/policies/active`).
   - Enforces parameter-level policy acknowledgment (`POST /api/v1/a1/policies/active/ack`) verifying exact policy timestamp and effective xApp parameters before transitioning state to `ENFORCED`.
   - Manages **PostgreSQL 16** schema evolution via **Flyway** (`V1` to `V4`) with per-UE composite indexing and triple real-time **SSE** broadcasting.

4. **`dashboard-angular/` (Angular 19 + Signals):**
   - Reactive cockpit built with standalone components and Angular Signals (`signal()`, `computed()`) featuring a **Multi-UE Context Selector** and a live **Policy Governance Panel** with operational presets (*eMBB 5G SA 2.000 kbps*, *Slice Crítico 10.000 kbps*, *Observation Only*) and real-time custom SLA publishing.
   - Displays separated **E2 Protocol Status** (`ACKED` vs. `REJECTED`), **RAN Efficacy**, and **Lifecycle State** alongside live KPIs.

5. **Cloud-Native Deployment & CI/CD (`.github/workflows/ci-cd.yml` & `docker-compose.yml`):**
   - Path-filtered native `linux/arm64` container builds published to GitHub Container Registry (`ghcr.io`), orchestrated with PostgreSQL, Nginx, and **Cloudflare Tunnel**.

## Quick Start

### 1. Start the Cloud-Native Telemetry & Governance Stack (Docker Compose)

```bash
cp .env.example .env
docker compose pull
docker compose up -d
```
### 2. Run the Real 5G SA + Open RAN Stack

**Option A — Automated 5-Pane Orchestrator (`tmux`):**
```bash
./openran-runtime/manage-ran.sh start-view
```

**Option B — Manual Step-by-Step Execution (5 Terminals):**
```bash
# Terminal 1: Near-RT RIC (FlexRIC)
./flexric/build/examples/ric/nearRT-RIC

# Terminal 2: Real 5G NR gNB (OCUDU with E2AP + RLC/MAC Metrics)
sudo ./ocudu/build/apps/gnb/gnb -c ./5g-sa-lab/gnb_zmq_e2.yaml

# Terminal 3: Real 5G SA UE (srsUE over ZeroMQ)
sudo ./srsRAN_4G/build/srsue/src/srsue ./5g-sa-lab/ue_zmq.conf

# Terminal 4: Closed-Loop KPM + E2SM-RC + Policy xApp (C++17)
cd xapp-cpp/build
set -a && source ../../.env && set +a
XAPP_SIMULATE_EXTRA_UES=0 ./xapp_throughput_monitor

# Terminal 5: Continuous 5G SA User-Plane Traffic Generator (eMBB Nominal + Micro-Degradation)
./5g-sa-lab/run_live_5g_traffic.sh
```

*(Note: The FlexRIC E2 Agent Emulator `./flexric/build/examples/emulator/agent/emu_agent_gnb` can also be used in place of Terminals 2–3 for synthetic E2 stress benchmarking.)*

### 3. On-Demand Database Inspection (`--profile dev`)

To inspect persisted `E2SM-KPM` telemetry (`kpm_telemetry_events`) and `E2SM-RC` audit logs (`ric_control_actions`) without keeping a database UI running in production, start the lightweight `Adminer` profile over a local SSH tunnel:

```bash
docker compose --profile dev up -d db-admin
# Tunnel from workstation: ssh -L 8085:127.0.0.1:8085 <user>@<edge-host>
# Open http://localhost:8085 (System: PostgreSQL | Server: postgres | DB: openran_telemetry)
docker compose --profile dev rm -sf db-admin
```

![On-Demand PostgreSQL 16 Telemetry & E2SM-RC Audit Inspection via Adminer](docs/db-inspection-adminer.png)

## Future Work & Roadmap (`v6.0.0`)

* **Standards-Compliant Dual-Node ARM64 Architecture — Non-RT RIC & Hybrid Python rApps (`v6.0.0`):** Decouple the analytical control plane onto a dedicated **second Raspberry Pi 5 node (`4 GB RAM`, headless Ubuntu 24.04)** exposed via an independent **Zero-Trust Cloudflare Tunnel (`https://mittag1002.com`)**, strictly adhering to **O-RAN Alliance (WG1/WG2) architectural specifications** rather than ad-hoc point-to-point shortcuts. Following official O-RAN decoupled patterns, **Python-based rApps** (`> 1 s` analytical loop on the `4 GB` SMO node) never communicate directly with xApps; instead, they interact with the Non-RT RIC over the standardized **`R1` service interface** to synthesize declarative **`A1-P` (Policy Management)** and **`A1-EI` (Enrichment Information)** payloads. These policies are transmitted asynchronously and **non-blockingly** across the encrypted **`A1` network boundary** to the `16 GB` Edge Near-RT RIC node, where the deterministic **C++17 xApp** (`< 1 s` loop) enforces them without stalling real-time 5G baseband or `E2` threads. **Realistic Scope & Subsystem Constraints:** Acknowledging the practical boundaries of every component in the testbed, the `4 GB` ARM64 node will strictly run **lightweight statistical inference and compact pre-trained models** (offloading heavy ML training to x86_64 compute), while analytical rApp logic will operate strictly over the **verified telemetry subset natively exposed by `OCUDU gNB` over ZeroMQ** (`DRB.UEThpDl/Ul` and `RRU.PrbTotDl`), without assuming commercial-grade RF channel metrics (`SINR`/`CQI`/`BLER`).
* **Multi-Slice Contention & Scheduler Benchmarking (`E2SM-RC Style 2`):** Scale concurrent `srsUE` instances across distinct S-NSSAI network slices (`SST/SD`) on the shared `106 PRB` carrier to empirically benchmark physical PRB quota isolation (`min_prb` / `max_prb` allocations) under active radio resource contention.
* **Over-the-Air SDR Integration:** Replace ZeroMQ virtual baseband links with physical Software-Defined Radio hardware (**USRP B210 / LimeSDR**) for real RF channel impairments (`SINR`, `CQI`, `BLER` variations).
* **Predictive Anomaly Detection (Python ML Pipeline):** Leverage historical KPI series in PostgreSQL/TimescaleDB within the Python rApp ecosystem to train lightweight anomaly forecasting models complementing deterministic C++17 threshold triggers.

## Evolution & Release History

- **`v5.1.0` — Modular C++17 xApp Architecture & SDK Boundary Isolation (`ADR-001`):**
  * **Why Deferred Until Post-`v5.0.1`:** Earlier feature branches (`v1.0.0` through `v5.0.1`) intentionally kept the xApp in a single translation unit to eliminate cross-header C/ASN.1 linkage friction while empirically validating E2AP subscriptions, disaggregated CU-UP/DU fusion, and E2SM-RC Style 2 handshakes on real 5G SA hardware.
  * **Architectural Outcome:** Once protocol behavior was verified end-to-end, the xApp was decomposed into decoupled C++17 modules (`include/` and `src/`), confining all FlexRIC/ASN.1 dependencies to `src/e2_ric_engine.cpp` (with explicit deep-copy ownership via `cp_global_e2_node_id`), reducing ARM64 incremental compile times to `< 1 s`, and isolating domain logic for `v6.0.0` multi-node expansion. See [`docs/I-ADR-001-Modularizacao-xApp-C++17.pdf`](docs/I-ADR-001-Modularizacao-xApp-C++17.pdf).
- **v5.0.1 — E2SM-RC Style 2 (Action 6) Slice PRB Quota & OCUDU DU Actuation:**
    - Upgraded closed-loop actuation from Style 1 to **E2SM-RC Style 2 / Action 6 (`build_rc_prb_quota_ctrl_req`)** strictly targeting `ngran_gNB_DU`, implementing **progressive PRB step escalation (`25% -> 45% -> 65% -> 85%`) with E2 signaling idempotency guards**, achieving compliant E2AP `RIC_CONTROL_ACKNOWLEDGE` (`ACKED`) handshakes on real OCUDU gNB alongside statistical RAN efficacy auditing and verified rollback.
* **`v5.0.0` — Real 5G Standalone Integration (`Open5GS` + `OCUDU gNB` + `srsUE`) & Protocol Observability:**
  * Integrated end-to-end 5G SA Core + disaggregated 5G NR gNB + ZeroMQ UE on ARM64, enabling real RLC/MAC throughput (`6 Mbps` continuous nominal profile; up to `~28–35 Mbps` peak bursts), physical PRB observability over E2AP, disaggregated CU-UP + DU metric fusion, and live web policy governance publishing.
* **`v4.0.0` — Multi-UE Closed-Loop Isolation & Per-UE Policy Scoping:**
  * Added isolated per-UE state machines, Flyway V4 multi-UE indexing, `?ueId` backend filtering, and a live UE Context Selector in the Angular cockpit.
* **`v3.1.0` — A1-Inspired Policy Engine, Anti-Oscillation & Auditable Metrics:**
  * Implemented live policy management (`GET/PUT /api/v1/a1/policies/active`) with verified xApp parameter acknowledgment (`ENFORCED`), post-rollback stabilization windows (`2x cooldown`), and adaptive backoff (`15s -> 30s -> 60s`).
* **`v2.2.0` — Semantic SLA Breach Diagnosis & Statistical Verification:**
  * Introduced `SLA_BREACH_UNKNOWN_CAUSE` and multi-sample moving-average action verification.
* **`v2.1.0` — Hardened Closed-Loop E2SM-RC Control & Verified Rollback:**
  * Added post-rollback RAN verification (`REVERTED_VERIFIED` / `REVERTED_LOW_DL`) and decoupled E2 Protocol Ack, RAN Efficacy, and Lifecycle State.
* **`v1.0.0` — End-to-End E2SM-KPM Telemetry & SLA Baseline:**
  * Initial proof-of-concept subscribing to E2SM-KPM v3.0 on ARM64 (Raspberry Pi 5) with Java 21 Virtual Threads, PostgreSQL 16, and Angular Signals.

## Use Case Context

In 5G FWA (Fixed Wireless Access) and Private 5G networks, operators require deterministic SLA enforcement across heterogeneous subscribers sharing constrained radio cells. By uniting intent-based policy governance, E2SM-KPM real-time RAN observability, and E2SM-RC Style 2 slice PRB quota actuation—validated over real 5G Standalone (`Open5GS` + `OCUDU` + `srsUE`)—this project demonstrates a reproducible, scientifically transparent Open RAN architecture on edge ARM64 hardware.
