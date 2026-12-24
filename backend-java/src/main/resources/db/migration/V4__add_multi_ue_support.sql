ALTER TABLE a1_policies
    ADD COLUMN IF NOT EXISTS target_ue_id BIGINT NULL;

CREATE INDEX IF NOT EXISTS idx_kpm_telemetry_ue_ts
    ON kpm_telemetry_events (ue_id, measurement_timestamp_ms DESC, id DESC);
