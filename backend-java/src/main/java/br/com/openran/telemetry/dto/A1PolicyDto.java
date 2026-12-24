package br.com.openran.telemetry.dto;

import jakarta.validation.constraints.*;

public record A1PolicyDto(
        String policyId,
        @NotBlank String policyName,
        @NotNull @DecimalMin("0.5") @DecimalMax("1000000.0") Double slaMinDlKbps,
        @NotNull @Min(1) @Max(20) Integer triggerSamples,
        @NotNull @Min(1) @Max(20) Integer verifySamples,
        @NotNull @Min(1000) @Max(300000) Long cooldownMs,
        @NotNull Boolean controlEnabled,
        Long targetUeId,
        String enforcementStatus,
        Long updatedAtMs,
        Long enforcedAtMs
) {}
