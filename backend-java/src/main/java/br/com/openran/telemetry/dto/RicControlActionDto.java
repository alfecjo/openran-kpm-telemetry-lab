package br.com.openran.telemetry.dto;

import jakarta.validation.constraints.NotBlank;
import jakarta.validation.constraints.NotNull;
import java.util.UUID;

public record RicControlActionDto(
        @NotNull UUID actionId,
        @NotBlank String correlationId,
        @NotNull Long ueId,
        String cellId,
        String policyId,
        @NotBlank String triggerReason,
        @NotBlank String actionType,
        @NotBlank String payloadSent,
        @NotBlank String requestStatus,
        String executionResult,
        String beforeMetricsJson,
        String afterMetricsJson,
        @NotNull Long createdAtMs,
        Long completedAtMs
) {}
