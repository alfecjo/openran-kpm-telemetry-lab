package br.com.openran.telemetry.model;

import jakarta.persistence.*;

@Entity
@Table(
    name = "kpm_telemetry_events",
    indexes = {
        @Index(name = "idx_kpm_ue_time", columnList = "ue_id, measurement_timestamp_ms DESC"),
        @Index(name = "idx_kpm_diagnosis_time", columnList = "diagnosis, measurement_timestamp_ms DESC")
    }
)
public class TelemetryEntity {

    @Id
    @GeneratedValue(strategy = GenerationType.IDENTITY)
    private Long id;

    @Column(name = "schema_version", nullable = false, length = 10)
    private String schemaVersion;

    @Column(name = "event_id", nullable = false, unique = true, length = 128)
    private String eventId;

    @Column(name = "source_node_id", length = 64)
    private String sourceNodeId;

    @Column(name = "measurement_timestamp_ms", nullable = false)
    private Long measurementTimestampMs;

    @Column(name = "ingested_at_ms", nullable = false)
    private Long ingestedAtMs;

    @Column(name = "e2_indication_latency_us")
    private Long e2IndicationLatencyUs;

    @Column(name = "ue_id", nullable = false)
    private Long ueId;

    // Métricas Brutas
    @Column(name = "throughput_dl_kbps")
    private Double throughputDlKbps;

    @Column(name = "throughput_ul_kbps")
    private Double throughputUlKbps;

    @Column(name = "prb_dl_used")
    private Double prbDlUsed;

    @Column(name = "prb_dl_available")
    private Double prbDlAvailable;

    @Column(name = "prb_ul_used")
    private Double prbUlUsed;

    @Column(name = "prb_ul_available")
    private Double prbUlAvailable;

    @Column(name = "sinr_db")
    private Double sinrDb;

    @Column(name = "cqi")
    private Double cqi;

    @Column(name = "bler_dl")
    private Double blerDl;

    @Column(name = "rlc_packet_drop_rate_dl")
    private Double rlcPacketDropRateDl;

    @Column(name = "packet_success_rate_ul")
    private Double packetSuccessRateUl;

    // Métricas Derivadas
    @Column(name = "prb_dl_usage_pct")
    private Double prbDlUsagePct;

    @Column(name = "prb_ul_usage_pct")
    private Double prbUlUsagePct;

    // Diagnóstico e Evidências
    @Column(name = "sla_threshold_dl_kbps")
    private Double slaThresholdDlKbps;

    @Column(name = "diagnosis", nullable = false, length = 32)
    private String diagnosis;

    @Column(name = "evidence", length = 500)
    private String evidence;

    public TelemetryEntity() {}

    public Long getId() { return id; }
    public String getSchemaVersion() { return schemaVersion; }
    public void setSchemaVersion(String schemaVersion) { this.schemaVersion = schemaVersion; }
    public String getEventId() { return eventId; }
    public void setEventId(String eventId) { this.eventId = eventId; }
    public String getSourceNodeId() { return sourceNodeId; }
    public void setSourceNodeId(String sourceNodeId) { this.sourceNodeId = sourceNodeId; }
    public Long getMeasurementTimestampMs() { return measurementTimestampMs; }
    public void setMeasurementTimestampMs(Long measurementTimestampMs) { this.measurementTimestampMs = measurementTimestampMs; }
    public Long getIngestedAtMs() { return ingestedAtMs; }
    public void setIngestedAtMs(Long ingestedAtMs) { this.ingestedAtMs = ingestedAtMs; }
    public Long getE2IndicationLatencyUs() { return e2IndicationLatencyUs; }
    public void setE2IndicationLatencyUs(Long e2IndicationLatencyUs) { this.e2IndicationLatencyUs = e2IndicationLatencyUs; }
    public Long getUeId() { return ueId; }
    public void setUeId(Long ueId) { this.ueId = ueId; }
    public Double getThroughputDlKbps() { return throughputDlKbps; }
    public void setThroughputDlKbps(Double throughputDlKbps) { this.throughputDlKbps = throughputDlKbps; }
    public Double getThroughputUlKbps() { return throughputUlKbps; }
    public void setThroughputUlKbps(Double throughputUlKbps) { this.throughputUlKbps = throughputUlKbps; }
    public Double getPrbDlUsed() { return prbDlUsed; }
    public void setPrbDlUsed(Double prbDlUsed) { this.prbDlUsed = prbDlUsed; }
    public Double getPrbDlAvailable() { return prbDlAvailable; }
    public void setPrbDlAvailable(Double prbDlAvailable) { this.prbDlAvailable = prbDlAvailable; }
    public Double getPrbUlUsed() { return prbUlUsed; }
    public void setPrbUlUsed(Double prbUlUsed) { this.prbUlUsed = prbUlUsed; }
    public Double getPrbUlAvailable() { return prbUlAvailable; }
    public void setPrbUlAvailable(Double prbUlAvailable) { this.prbUlAvailable = prbUlAvailable; }
    public Double getSinrDb() { return sinrDb; }
    public void setSinrDb(Double sinrDb) { this.sinrDb = sinrDb; }
    public Double getCqi() { return cqi; }
    public void setCqi(Double cqi) { this.cqi = cqi; }
    public Double getBlerDl() { return blerDl; }
    public void setBlerDl(Double blerDl) { this.blerDl = blerDl; }
    public Double getRlcPacketDropRateDl() { return rlcPacketDropRateDl; }
    public void setRlcPacketDropRateDl(Double rlcPacketDropRateDl) { this.rlcPacketDropRateDl = rlcPacketDropRateDl; }
    public Double getPacketSuccessRateUl() { return packetSuccessRateUl; }
    public void setPacketSuccessRateUl(Double packetSuccessRateUl) { this.packetSuccessRateUl = packetSuccessRateUl; }
    public Double getPrbDlUsagePct() { return prbDlUsagePct; }
    public void setPrbDlUsagePct(Double prbDlUsagePct) { this.prbDlUsagePct = prbDlUsagePct; }
    public Double getPrbUlUsagePct() { return prbUlUsagePct; }
    public void setPrbUlUsagePct(Double prbUlUsagePct) { this.prbUlUsagePct = prbUlUsagePct; }
    public Double getSlaThresholdDlKbps() { return slaThresholdDlKbps; }
    public void setSlaThresholdDlKbps(Double slaThresholdDlKbps) { this.slaThresholdDlKbps = slaThresholdDlKbps; }
    public String getDiagnosis() { return diagnosis; }
    public void setDiagnosis(String diagnosis) { this.diagnosis = diagnosis; }
    public String getEvidence() { return evidence; }
    public void setEvidence(String evidence) { this.evidence = evidence; }
}
