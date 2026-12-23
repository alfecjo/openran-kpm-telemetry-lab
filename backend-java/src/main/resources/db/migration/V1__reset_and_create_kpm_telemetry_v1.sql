DROP TABLE IF EXISTS kpm_telemetry_events CASCADE;

CREATE TABLE kpm_telemetry_events (
    id                          BIGSERIAL PRIMARY KEY,
    schema_version              VARCHAR(10)  NOT NULL,
    event_id                    VARCHAR(128) NOT NULL,
    source_node_id              VARCHAR(64),
    measurement_timestamp_ms    BIGINT       NOT NULL,
    ingested_at_ms              BIGINT       NOT NULL,
    e2_indication_latency_us    BIGINT,
    ue_id                       BIGINT       NOT NULL,

    -- Métricas Brutas (Nullable para suportar diferentes E2 Agents)
    throughput_dl_kbps          DOUBLE PRECISION,
    throughput_ul_kbps          DOUBLE PRECISION,
    prb_dl_used                 DOUBLE PRECISION,
    prb_dl_available            DOUBLE PRECISION,
    prb_ul_used                 DOUBLE PRECISION,
    prb_ul_available            DOUBLE PRECISION,
    sinr_db                     DOUBLE PRECISION,
    cqi                         DOUBLE PRECISION,
    bler_dl                     DOUBLE PRECISION,
    rlc_packet_drop_rate_dl     DOUBLE PRECISION,
    packet_success_rate_ul      DOUBLE PRECISION,

    -- Métricas Derivadas
    prb_dl_usage_pct            DOUBLE PRECISION,
    prb_ul_usage_pct            DOUBLE PRECISION,

    -- Diagnóstico e Evidências
    sla_threshold_dl_kbps       DOUBLE PRECISION,
    diagnosis                   VARCHAR(32)  NOT NULL,
    evidence                    VARCHAR(500),

    CONSTRAINT uk_kpm_telemetry_event_id UNIQUE (event_id)
);

CREATE INDEX idx_kpm_ue_time
    ON kpm_telemetry_events (ue_id, measurement_timestamp_ms DESC);

CREATE INDEX idx_kpm_diagnosis_time
    ON kpm_telemetry_events (diagnosis, measurement_timestamp_ms DESC);
