package br.com.openran.telemetry.dto;

import jakarta.validation.Valid;
import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.NotNull;

public record KpmTelemetryEventDto(
        @NotBlank String schemaVersion,
        @NotBlank String eventId,
        String sourceNodeId,
        @NotNull Long measurementTimestampMs,
        Long e2IndicationLatencyUs,
        @NotNull Long ueId,
        @Valid @NotNull RawMetricsDto rawMetrics,
        @Valid DerivedMetricsDto derivedMetrics,
        @Valid @NotNull EvaluationDto evaluation
) {
    public record RawMetricsDto(
            Double throughputDlKbps,
            Double throughputUlKbps,
            Double prbDlUsed,
            Double prbDlAvailable,
            Double prbUlUsed,
            Double prbUlAvailable,
            Double sinrDb,
            Double cqi,
            Double blerDl,
            Double rlcPacketDropRateDl,
            Double packetSuccessRateUl
    ) {}

    public record DerivedMetricsDto(
            Double prbDlUsagePct,
            Double prbUlUsagePct
    ) {}

    public record EvaluationDto(
            Double slaThresholdDlKbps,
            @NotBlank String diagnosis,
            String evidence
    ) {}
}
