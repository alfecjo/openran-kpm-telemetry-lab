package br.com.openran.telemetry.model;

import jakarta.persistence.*;

@Entity
@Table(name = "a1_policies")
public class A1PolicyEntity {

    @Id
    @Column(name = "policy_id", nullable = false, length = 64)
    private String policyId;

    @Column(name = "policy_name", nullable = false, length = 128)
    private String policyName;

    @Column(name = "sla_min_dl_kbps", nullable = false)
    private Double slaMinDlKbps;

    @Column(name = "trigger_samples", nullable = false)
    private Integer triggerSamples;

    @Column(name = "verify_samples", nullable = false)
    private Integer verifySamples;

    @Column(name = "cooldown_ms", nullable = false)
    private Long cooldownMs;

    @Column(name = "control_enabled", nullable = false)
    private Boolean controlEnabled;

    @Column(name = "target_ue_id")
    private Long targetUeId;

    @Column(name = "enforcement_status", nullable = false, length = 32)
    private String enforcementStatus;

    @Column(name = "updated_at_ms", nullable = false)
    private Long updatedAtMs;

    @Column(name = "enforced_at_ms")
    private Long enforcedAtMs;

    public A1PolicyEntity() {}

    public String getPolicyId() { return policyId; }
    public void setPolicyId(String policyId) { this.policyId = policyId; }
    public String getPolicyName() { return policyName; }
    public void setPolicyName(String policyName) { this.policyName = policyName; }
    public Double getSlaMinDlKbps() { return slaMinDlKbps; }
    public void setSlaMinDlKbps(Double slaMinDlKbps) { this.slaMinDlKbps = slaMinDlKbps; }
    public Integer getTriggerSamples() { return triggerSamples; }
    public void setTriggerSamples(Integer triggerSamples) { this.triggerSamples = triggerSamples; }
    public Integer getVerifySamples() { return verifySamples; }
    public void setVerifySamples(Integer verifySamples) { this.verifySamples = verifySamples; }
    public Long getCooldownMs() { return cooldownMs; }
    public void setCooldownMs(Long cooldownMs) { this.cooldownMs = cooldownMs; }
    public Boolean getControlEnabled() { return controlEnabled; }
    public void setControlEnabled(Boolean controlEnabled) { this.controlEnabled = controlEnabled; }
    public Long getTargetUeId() { return targetUeId; }
    public void setTargetUeId(Long targetUeId) { this.targetUeId = targetUeId; }
    public String getEnforcementStatus() { return enforcementStatus; }
    public void setEnforcementStatus(String enforcementStatus) { this.enforcementStatus = enforcementStatus; }
    public Long getUpdatedAtMs() { return updatedAtMs; }
    public void setUpdatedAtMs(Long updatedAtMs) { this.updatedAtMs = updatedAtMs; }
    public Long getEnforcedAtMs() { return enforcedAtMs; }
    public void setEnforcedAtMs(Long enforcedAtMs) { this.enforcedAtMs = enforcedAtMs; }
}
