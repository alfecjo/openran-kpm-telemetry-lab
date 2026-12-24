ALTER TABLE a1_policies
    ADD COLUMN IF NOT EXISTS target_ue_id BIGINT NULL;

CREATE INDEX IF NOT EXISTS idx_telemetry_ue_ts
    ON telemetry_metrics (ue_id, measurement_timestamp_ms DESC, id DESC);
