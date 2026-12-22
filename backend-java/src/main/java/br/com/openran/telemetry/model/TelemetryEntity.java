package br.com.openran.telemetry.model;

import jakarta.persistence.*;

@Entity
@Table(name = "kpm_telemetry_events")
public class TelemetryEntity {

    @Id
    @GeneratedValue(strategy = GenerationType.IDENTITY)
    private Long id;

    private long timestampMs;
    private long ueId;
    private double throughputDlKbps;
    private double throughputUlKbps;
    private long e2LatencyUs;
    private double slaThresholdKbps;

    @Column(length = 20)
    private String status;

    @Column(length = 500)
    private String recommendation;

    public TelemetryEntity() {}

    public TelemetryEntity(long timestampMs, long ueId, double throughputDlKbps,
                           double throughputUlKbps, long e2LatencyUs, double slaThresholdKbps,
                           String status, String recommendation) {
        this.timestampMs = timestampMs;
        this.ueId = ueId;
        this.throughputDlKbps = throughputDlKbps;
        this.throughputUlKbps = throughputUlKbps;
        this.e2LatencyUs = e2LatencyUs;
        this.slaThresholdKbps = slaThresholdKbps;
        this.status = status;
        this.recommendation = recommendation;
    }

    public Long getId() { return id; }
    public long getTimestampMs() { return timestampMs; }
    public long getUeId() { return ueId; }
    public double getThroughputDlKbps() { return throughputDlKbps; }
    public double getThroughputUlKbps() { return throughputUlKbps; }
    public long getE2LatencyUs() { return e2LatencyUs; }
    public double getSlaThresholdKbps() { return slaThresholdKbps; }
    public String getStatus() { return status; }
    public String getRecommendation() { return recommendation; }
}
