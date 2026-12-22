# Open RAN Near-RT RIC — E2SM-KPM Telemetry & SLA Lab

End-to-end Open RAN observability and QoS/SLA monitoring proof-of-concept running natively on **ARM64 (Raspberry Pi 5, Ubuntu 24.04)**.

This laboratory demonstrates how a custom **C++17 xApp** connected to a **Near-RT RIC (FlexRIC)** subscribes to **E2SM-KPM** metrics over the open **E2 interface**, evaluates downlink/uplink throughput SLAs in near-real-time, and streams actionable diagnostics to a cloud-native **Java 21 (Spring Boot)** backend and a reactive **Angular 22 (Signals)** dashboard.

![Open RAN KPM Telemetry Dashboard](docs/dashboard-preview.png)

## Architecture

```mermaid
flowchart LR
    GNB["Emulated 5G gNB<br/>(E2 Agent)"] -- "E2 Interface (SCTP)<br/>E2SM-KPM v3.0" --> RIC["Near-RT RIC<br/>(FlexRIC)"]
    RIC -- "E2AP Indication<br/>(DRB.UEThpDl / Ul)" --> XAPP["Custom xApp<br/>(C++17 + libcurl)"]
    XAPP -- "HTTP POST / JSON<br/>(SLA Evaluation)" --> API["Telemetry API<br/>(Java 21 + Spring Boot 3.4<br/>Virtual Threads)"]
    API -- "Server-Sent Events<br/>(SSE Stream)" --> UI["Observability Dashboard<br/>(Angular 22 + Signals)"]
```

## Components

1. **`xapp-cpp/` (C++17 Near-RT xApp):**
   - Connects to FlexRIC (`libe42_xapp`) and subscribes to `E2SM-KPM` Report Styles 1 & 4.
   - Parses per-UE throughput KPIs (`DRB.UEThpDl` and `DRB.UEThpUl`) safely without blocking the near-RT loop.
   - Evaluates throughput against configurable SLA thresholds (`DEGRADED` vs. `HEALTHY`) and dispatches JSON payloads with diagnostic recommendations via `libcurl`.
2. **`backend-java/` (Java 21 + Spring Boot 3.4):**
   - Leverages Java 21 **Virtual Threads** (`spring.threads.virtual.enabled=true`) for lightweight concurrent ingestion (`POST /api/v1/telemetry`) and real-time **SSE** broadcasting (`GET /api/v1/telemetry/stream`).
3. **`dashboard-angular/` (Angular 22 + Signals):**
   - Reactive UI built with standalone components and Angular Signals (`signal()`, `computed()`) tracking rolling throughput averages, SLA compliance percentages, and live alert history.

## Use Case Context
In **5G FWA (Fixed Wireless Access)** and private 5G deployments, ISPs and enterprise operators lose visibility once traffic leaves the fiber core over the RF air interface. By leveraging the **O-RAN E2 interface** and **E2SM-KPM**, xApps can extract granular per-CPE radio metrics and expose proactive QoS diagnostics to external management platforms.
