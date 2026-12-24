CREATE TABLE IF NOT EXISTS a1_policies (
    policy_id VARCHAR(64) PRIMARY KEY,
    policy_name VARCHAR(128) NOT NULL,
    sla_min_dl_kbps DOUBLE PRECISION NOT NULL,
    trigger_samples INTEGER NOT NULL,
    verify_samples INTEGER NOT NULL,
    cooldown_ms BIGINT NOT NULL,
    control_enabled BOOLEAN NOT NULL DEFAULT TRUE,
    enforcement_status VARCHAR(32) NOT NULL DEFAULT 'PENDING_SYNC',
    updated_at_ms BIGINT NOT NULL,
    enforced_at_ms BIGINT
);

INSERT INTO a1_policies (
    policy_id, policy_name, sla_min_dl_kbps, trigger_samples,
    verify_samples, cooldown_ms, control_enabled, enforcement_status, updated_at_ms
) VALUES (
    'SLA_DL_MIN_POLICY_V1',
    'FWA Default Downlink SLA Policy',
    6.00,
    3,
    3,
    15000,
    TRUE,
    'PENDING_SYNC',
    EXTRACT(EPOCH FROM NOW())::BIGINT * 1000
) ON CONFLICT (policy_id) DO NOTHING;
