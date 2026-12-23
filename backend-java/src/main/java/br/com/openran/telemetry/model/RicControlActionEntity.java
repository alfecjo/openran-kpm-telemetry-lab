package br.com.openran.telemetry.model;

import jakarta.persistence.*;
import java.util.UUID;

@Entity
@Table(
    name = "ric_control_actions",
    indexes = {
        @Index(name = "idx_ric_actions_ue_created", columnList = "ue_id, created_at_ms DESC")
    }
)
public class RicControlActionEntity {

    @Id
    @Column(name = "action_id", nullable = false)
    private UUID actionId;

    @Column(name = "correlation_id", nullable = false, length = 128)
    private String correlationId;

    @Column(name = "ue_id", nullable = false)
    private Long ueId;

    @Column(name = "cell_id", length = 64)
    private String cellId;

    @Column(name = "policy_id", length = 64)
    private String policyId;

    @Column(name = "trigger_reason", nullable = false, length = 255)
    private String triggerReason;

    @Column(name = "action_type", nullable = false, length = 64)
    private String actionType;

    @Column(name = "payload_sent", nullable = false, columnDefinition = "TEXT")
    private String payloadSent;

    @Column(name = "request_status", nullable = false, length = 32)
    private String requestStatus;

    @Column(name = "execution_result", length = 32)
    private String executionResult;

    @Column(name = "before_metrics_json", columnDefinition = "TEXT")
    private String beforeMetricsJson;

    @Column(name = "after_metrics_json", columnDefinition = "TEXT")
    private String afterMetricsJson;

    @Column(name = "created_at_ms", nullable = false)
    private Long createdAtMs;

    @Column(name = "completed_at_ms")
    private Long completedAtMs;

    public RicControlActionEntity() {}

    public UUID getActionId() { return actionId; }
    public void setActionId(UUID actionId) { this.actionId = actionId; }
    public String getCorrelationId() { return correlationId; }
    public void setCorrelationId(String correlationId) { this.correlationId = correlationId; }
    public Long getUeId() { return ueId; }
    public void setUeId(Long ueId) { this.ueId = ueId; }
    public String getCellId() { return cellId; }
    public void setCellId(String cellId) { this.cellId = cellId; }
    public String getPolicyId() { return policyId; }
    public void setPolicyId(String policyId) { this.policyId = policyId; }
    public String getTriggerReason() { return triggerReason; }
    public void setTriggerReason(String triggerReason) { this.triggerReason = triggerReason; }
    public String getActionType() { return actionType; }
    public void setActionType(String actionType) { this.actionType = actionType; }
    public String getPayloadSent() { return payloadSent; }
    public void setPayloadSent(String payloadSent) { this.payloadSent = payloadSent; }
    public String getRequestStatus() { return requestStatus; }
    public void setRequestStatus(String requestStatus) { this.requestStatus = requestStatus; }
    public String getExecutionResult() { return executionResult; }
    public void setExecutionResult(String executionResult) { this.executionResult = executionResult; }
    public String getBeforeMetricsJson() { return beforeMetricsJson; }
    public void setBeforeMetricsJson(String beforeMetricsJson) { this.beforeMetricsJson = beforeMetricsJson; }
    public String getAfterMetricsJson() { return afterMetricsJson; }
    public void setAfterMetricsJson(String afterMetricsJson) { this.afterMetricsJson = afterMetricsJson; }
    public Long getCreatedAtMs() { return createdAtMs; }
    public void setCreatedAtMs(Long createdAtMs) { this.createdAtMs = createdAtMs; }
    public Long getCompletedAtMs() { return completedAtMs; }
    public void setCompletedAtMs(Long completedAtMs) { this.completedAtMs = completedAtMs; }
}
