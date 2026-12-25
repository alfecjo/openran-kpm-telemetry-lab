# Open RAN Near-RT RIC — Real 5G SA Closed-Loop KPM, E2SM-RC & Non-RT RIC A1 Lab (`v5.0.0`)

[![Live Demo](https://img.shields.io/badge/Live_Demo-Online-brightgreen?style=for-the-badge&logo=googlechrome&logoColor=white)](https://openran.mittag1001.com)
[![License](https://img.shields.io/badge/License-MIT-blue?style=for-the-badge)](LICENSE)
[![Platform](https://img.shields.io/badge/Platform-Raspberry_Pi-red?style=for-the-badge&logo=raspberrypi&logoColor=white)](https://www.raspberrypi.com/)

End-to-end **5G Standalone (SA) + Open RAN Closed-Loop Control, Intent-Based A1 Governance & Real-Time RAN Observability** platform running natively on **ARM64 (Raspberry Pi 5, Ubuntu 24.04)**.

In **`v5.0.0`**, the laboratory integrates a full **5G Standalone network** (**Open5GS 5GC** + disaggregated **OCUDU gNB** + **srsUE** over ZeroMQ RF baseband) with the **O-RAN Alliance** control hierarchy: a custom **C++17 xApp** connected to a **Near-RT RIC (FlexRIC)** subscribes to **E2SM-KPM v3.0** physical/RLC/MAC radio indicators over **E2AP (SCTP)**, fuses disaggregated **CU-UP + DU** telemetry streams, evaluates root-cause SLA compliance, dispatches **E2SM-RC (Style 1 — Radio Bearer Control / QoS Flow Mapping)** governed dynamically by **Non-RT RIC A1 Policies (`A1-P`)**, and audits protocol responses with strict scientific transparency.

![Open RAN 5G SA Closed-Loop KPM + E2SM-RC + A1 Dashboard](docs/dashboard-preview.png)

### Live Terminal & Real 5G SA + Near-RT RIC Execution (`Open5GS` + `OCUDU gNB` + `srsUE` + `FlexRIC` + `C++17 xApp`)

<img src="docs/demo.gif" alt="Open RAN Near-RT RIC Live Telemetry Stream" width="100%" />
<br/>
<img src="docs/docker_stats_cmder.png" alt="Real 5G SA Stack (Open5GS, OCUDU gNB, srsUE, FlexRIC, C++17 xApp) and E2SM-RC Protocol Auditing" width="100%" />

## Architecture (`v5.0.0` — Real 5G SA + Open RAN)

```mermaid
flowchart LR
    UE["5G SA Virtual UE<br/>(srsUE + USIM / ZMQ RF)"] <-- "5G NR Uu (Band n3, 20 MHz, 106 PRBs)<br/>ZeroMQ Baseband IQ" --> GNB["Disaggregated 5G gNB<br/>(OCUDU CU-CP + CU-UP + DU)"]
    GNB <-- "N2 (NGAP/SCTP) & N3 (GTP-U)" --> CORE["5G Standalone Core<br/>(Open5GS v2.8.0: AMF/SMF/UPF)"]
    GNB <-- "E2 Interface (SCTP)<br/>E2SM-KPM v3.0 & E2SM-RC" --> RIC["Near-RT RIC<br/>(FlexRIC)"]
    RIC <-- "E2AP Indication & Control<br/>(Split CU-UP + DU Fusion)" --> XAPP["Closed-Loop xApp<br/>(C++17 + Bounded Queue + A1 Sync)"]
    XAPP -- "Async Telemetry & RC Audit<br/>(HTTP Keep-Alive / JSON)" --> API["Near-RT / Non-RT RIC Backend<br/>(Java 21 + Spring Boot 3.4<br/>Virtual Threads)"]
    API <-- "A1 Policy Sync & Enforcement ACK<br/>(GET/PUT /api/v1/a1/policies)" --> XAPP
    API -- "JPA + Flyway (V1..V4)" --> DB[("PostgreSQL 16")]
    API -- "Triple SSE Streams<br/>(kpm, rc-action, a1-policy)" --> NGINX["Nginx Reverse Proxy"]
    NGINX --> UI["5G SA & A1 Governance Cockpit<br/>(Angular 19 + Signals)"]
    NGINX --> CF["Cloudflare Tunnel<br/>(Zero-Trust HTTPS Edge)"]
```

> **Methodological Note on Scientific Transparency & E2SM-RC Actuation:**
> * **Physical RAN Metrics (`E2SM-KPM`):** On the real `OCUDU gNB` stack (`Band n3`, `20 MHz`, `106 PRBs`), periodic RLC/MAC reporting delivers authentic user-plane throughput (`DRB.UEThpDl` reaching **~28–35 Mbps** during eMBB bursts) and physical PRB utilization (`RRU.PrbTotDl`). When an E2 Node omits total carrier capacity or RF indicators (`SINR`/`CQI`), SLA breaches are conservatively classified as `SLA_BREACH_UNKNOWN_CAUSE` instead of guessing congestion.
> * **Protocol Honesty (`E2SM-RC`):** While `OCUDU gNB` natively exposes `E2SM-KPM` telemetry and advertises `E2SM-RC` service models, dynamic QoS Flow Mapping (`Style 1`) actuation is not yet implemented in its software scheduler, causing the gNB to return a formal **`E2AP RIC_CONTROL_FAILURE` (`CAUSE: RIC Request`)**. The C++17 xApp intercepts and audits this response faithfully as **`REJECTED | NOT_APPLIED | FAILED`** without fabricating synthetic success. Full closed-loop actuation (`ACKED -> IMPROVED -> EXECUTED` + verified automatic rollback) remains reproducible via the FlexRIC E2 Agent Emulator (`v4.0.0`).

## Components

1. **`5G Standalone RAN & Core Stack` (`Open5GS v2.8.0` + `OCUDU gNB` + `srsUE`):**
   - **5G Core (`Open5GS`):** Full SA control and user plane (`AMF`, `SMF`, `UPF`, `AUSF`, `UDM`, `PCF`, `NRF`, `SCP`) with USIM Milenage authentication (`IMSI 001010123456789`) and `ogstun` GTP-U routing (`10.45.0.0/24`).
   - **5G NR gNB (`OCUDU`):** Split CU-CP / CU-UP / DU deployment operating on FDD Band `n3` (`1842.5 MHz DL / 1747.5 MHz UL`, `20 MHz` bandwidth, `106 PRBs`) with periodic RLC/MAC metrics enabled (`1000 ms` reporting granularity) and dual-node E2AP registration (`ngran_gNB_CUUP` + `ngran_gNB_DU`).
   - **5G UE (`srsUE` via ZeroMQ):** Network-isolated virtual UE (`ip netns ue1`) exchanging real IPv4/UDP/TCP user-plane flows (`iperf3` eMBB nominal bursts + controlled degradation cycles) over baseband IQ sockets (`tcp://127.0.0.1:2000-2001`).

2. **`xapp-cpp/` (C++17 Near-RT Closed-Loop xApp):**
   - Connects to FlexRIC (`libe42_xapp`) and performs **disaggregated E2 node fusion**: correlates per-UE RLC throughput (`DRB.UEThpDl/Ul`) with cell-level PRB allocation (`RRU.PrbTotDl`, normalized to `[0, 100]%`), preserving original `collectStartTime` timestamps.
   - Maintains isolated per-UE state machines (`std::unordered_map<uint64_t, UeControlContext>`) supporting both real single/multi-UE RAN sessions (`XAPP_SIMULATE_EXTRA_UES=0`) and bench multi-UE stress testing.
   - Synchronizes **Non-RT RIC A1 Policies** (`slaMinDlKbps`, `triggerSamples`, `verifySamples`, `cooldownMs`, `controlEnabled`, and per-UE `targetUeId` scoping) on a dedicated non-blocking thread and stamps the enforced policy version onto every `E2SM-RC` audit record.
   - Dispatches `E2SM-RC` **Style 1 (Radio Bearer Control / QoS Flow Mapping)** guarded by hysteresis, adaptive exponential backoff (`15s -> 30s -> 60s`), statistical window verification, **verified automatic rollback**, and authentic `RIC_CONTROL_FAILURE` detection.

3. **`backend-java/` (Java 21 + Spring Boot 3.4):**
   - Uses Java 21 **Virtual Threads** (`spring.threads.virtual.enabled=true`) for concurrent telemetry ingestion, `E2SM-RC` audit persistence, and **Non-RT RIC A1 Policy Management** (`/api/v1/a1/policies/active`).
   - Enforces parameter-level policy acknowledgment (`POST /api/v1/a1/policies/active/ack`) verifying exact policy timestamp and effective xApp parameters before transitioning state to `ENFORCED`.
   - Manages **PostgreSQL 16** schema evolution via **Flyway** (`V1` to `V4`) with per-UE composite indexing and triple real-time **SSE** broadcasting.

4. **`dashboard-angular/` (Angular 19 + Signals):**
   - Reactive cockpit built with standalone components and Angular Signals (`signal()`, `computed()`) featuring a **Multi-UE Context Selector** and a live **Non-RT RIC A1 Governance Panel** with operational presets (*eMBB 5G SA 2.000 kbps*, *Slice Crítico 10.000 kbps*, *Observation Only*) and real-time custom SLA publishing.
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

### 2. Run the Real 5G SA + Open RAN Stack (5 Terminals)

```bash
# Terminal 1: Near-RT RIC (FlexRIC)
./flexric/build/examples/ric/nearRT-RIC

# Terminal 2: Real 5G NR gNB (OCUDU with E2AP + RLC/MAC Metrics)
sudo ./ocudu/build/apps/gnb/gnb -c ./5g-sa-lab/gnb_zmq_e2.yaml

# Terminal 3: Real 5G SA UE (srsUE over ZeroMQ)
sudo ./srsRAN_4G/build/srsue/src/srsue ./5g-sa-lab/ue_zmq.conf

# Terminal 4: Closed-Loop KPM + E2SM-RC + A1 xApp (C++17)
cd xapp-cpp/build
set -a && source ../../.env && set +a
XAPP_SIMULATE_EXTRA_UES=0 ./xapp_throughput_monitor

# Terminal 5: Continuous 5G SA User-Plane Traffic Generator (eMBB Nominal + Micro-Degradation)
./5g-sa-lab/run_live_5g_traffic.sh
```

*(Note: To validate full closed-loop actuation with `ACKED -> IMPROVED -> EXECUTED` and automatic rollback, replace Terminals 2–3 with `./flexric/build/examples/emulator/agent/emu_agent_gnb`.)*

## Future Work & Roadmap (`v6.0.0`)

* **Closed-Loop Actuation on Real 5G gNB (`E2SM-RC` / `E2SM-CCC`):** Extend `OCUDU gNB` E2 agent handlers (or integrate `E2SM-CCC` Cell Configuration and Control) to execute physical MAC scheduler PRB/QoS quota reallocation when triggered by the C++17 xApp.
* **Over-the-Air SDR Integration:** Replace ZeroMQ virtual baseband links with physical Software-Defined Radio hardware (**USRP B210 / LimeSDR**) for real RF channel impairments (`SINR`, `CQI`, `BLER` variations).
* **Multi-UE Concurrent Radio Scheduling:** Scale `srsUE` network namespaces (`ue1..ueN`) over shared carrier PRBs to benchmark inter-UE fairness and slice isolation under real RF contention.
* **Predictive Anomaly Detection:** Leverage historical KPI series in PostgreSQL/TimescaleDB to train lightweight anomaly forecasting models complementing deterministic threshold triggers.

## Evolution & Release History

* **[`v5.0.0`](https://github.com) — Real 5G Standalone Integration (`Open5GS` + `OCUDU gNB` + `srsUE`) & Protocol Transparency:**
  * Integrated end-to-end 5G SA Core + disaggregated 5G NR gNB + ZeroMQ UE on ARM64, enabling real RLC/MAC throughput (`~28–35 Mbps`) and physical PRB observability over E2AP.

• Added disaggregated CU-UP + DU metric fusion, PRB normalization, live A1-P web governance publishing, and authentic E2AP RIC_CONTROL_FAILURE (REJECTED) auditing.
• v4.0.0 — Multi-UE Closed-Loop Isolation & Per-UE A1 Policy Scoping:
	• Added isolated per-UE state machines, Flyway V4 multi-UE indexing, ?ueId backend filtering, and a live UE Context Selector in the Angular cockpit.
• v3.1.0 — Non-RT RIC A1 Policy Engine, Anti-Oscillation & Auditable Metrics:
	• Implemented live A1-P policy management (GET/PUT /api/v1/a1/policies/active) with verified xApp parameter acknowledgment (ENFORCED), post-rollback stabilization windows (2x cooldown), and adaptive backoff (15s -> 30s -> 60s).
• v2.2.0 — Semantic SLA Breach Diagnosis & Statistical Verification:
	• Introduced SLA_BREACH_UNKNOWN_CAUSE and multi-sample moving-average action verification.
• v2.1.0 — Hardened Closed-Loop E2SM-RC Control & Verified Rollback:
	• Added post-rollback RAN verification (REVERTED_VERIFIED / REVERTED_LOW_DL) and decoupled E2 Protocol Ack, RAN Efficacy, and Lifecycle State.
• v1.0.0 — End-to-End E2SM-KPM Telemetry & SLA Baseline:
	• Initial proof-of-concept subscribing to E2SM-KPM v3.0 on ARM64 (Raspberry Pi 5) with Java 21 Virtual Threads, PostgreSQL 16, and Angular Signals.

Use Case Context

In 5G FWA (Fixed Wireless Access) and Private 5G networks, operators require deterministic SLA enforcement across heterogeneous subscribers sharing constrained radio cells. By uniting Non-RT RIC A1 intent governance, E2SM-KPM real-time RAN observability, and E2SM-RC closed-loop actuation—validated over both real 5G Standalone (Open5GS + OCUDU + srsUE) and emulated E2 nodes—this project demonstrates a production-inspired Open RAN architecture on edge ARM64 hardware.
