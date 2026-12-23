CREATE TABLE ric_control_actions (
    action_id           UUID PRIMARY KEY,
    correlation_id      VARCHAR(128) NOT NULL,
    ue_id               BIGINT       NOT NULL,
    cell_id             VARCHAR(64),
    policy_id           VARCHAR(64),
    trigger_reason      VARCHAR(255) NOT NULL,
    action_type         VARCHAR(64)  NOT NULL,
    payload_sent        TEXT         NOT NULL,
    request_status      VARCHAR(32)  NOT NULL, -- SENT, ACKED, REJECTED, TIMEOUT
    execution_result    VARCHAR(32),           -- IMPROVED, DEGRADED, NO_EFFECT, PENDING
    before_metrics_json TEXT,
    after_metrics_json  TEXT,
    created_at_ms       BIGINT       NOT NULL,
    completed_at_ms     BIGINT
);

CREATE INDEX idx_ric_actions_ue_created
    ON ric_control_actions (ue_id, created_at_ms DESC);
