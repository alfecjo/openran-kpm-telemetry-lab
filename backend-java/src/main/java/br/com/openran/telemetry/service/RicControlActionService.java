package br.com.openran.telemetry.service;

import br.com.openran.telemetry.dto.RicControlActionDto;
import br.com.openran.telemetry.model.RicControlActionEntity;
import br.com.openran.telemetry.repository.RicControlActionRepository;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter;

import java.io.IOException;
import java.util.List;
import java.util.concurrent.CopyOnWriteArrayList;

@Service
public class RicControlActionService {

    private final RicControlActionRepository repository;
    private final CopyOnWriteArrayList<SseEmitter> emitters = new CopyOnWriteArrayList<>();

    public RicControlActionService(RicControlActionRepository repository) {
        this.repository = repository;
    }

    @Transactional
    public RicControlActionDto recordOrUpdate(RicControlActionDto dto) {
        RicControlActionEntity entity = repository.findById(dto.actionId())
                .orElseGet(RicControlActionEntity::new);

        entity.setActionId(dto.actionId());
        entity.setCorrelationId(dto.correlationId());
        entity.setUeId(dto.ueId());
        entity.setCellId(dto.cellId());
        entity.setPolicyId(dto.policyId());
        entity.setTriggerReason(dto.triggerReason());
        entity.setActionType(dto.actionType());
        entity.setPayloadSent(dto.payloadSent());
        entity.setRequestStatus(dto.requestStatus());
        entity.setExecutionResult(dto.executionResult());
        entity.setBeforeMetricsJson(dto.beforeMetricsJson());
        entity.setAfterMetricsJson(dto.afterMetricsJson());
        entity.setCreatedAtMs(dto.createdAtMs());
        entity.setCompletedAtMs(dto.completedAtMs());

        repository.save(entity);
        broadcastSse(dto);
        return dto;
    }

    public List<RicControlActionDto> getRecentActions(Long ueId) {
        return (ueId != null ? repository.findTop30ByUeIdOrderByCreatedAtMsDesc(ueId) : repository.findTop30ByOrderByCreatedAtMsDesc())
                .stream()
                .map(this::toDto)
                .toList();
    }

    public SseEmitter registerSseClient() {
        SseEmitter emitter = new SseEmitter(0L);
        emitters.add(emitter);
        emitter.onCompletion(() -> emitters.remove(emitter));
        emitter.onTimeout(() -> emitters.remove(emitter));
        emitter.onError(e -> emitters.remove(emitter));
        return emitter;
    }

    private void broadcastSse(RicControlActionDto action) {
        for (SseEmitter emitter : emitters) {
            try {
                emitter.send(SseEmitter.event().name("rc-action-event").data(action));
            } catch (IOException e) {
                emitters.remove(emitter);
            }
        }
    }

    private RicControlActionDto toDto(RicControlActionEntity e) {
        return new RicControlActionDto(
                e.getActionId(),
                e.getCorrelationId(),
                e.getUeId(),
                e.getCellId(),
                e.getPolicyId(),
                e.getTriggerReason(),
                e.getActionType(),
                e.getPayloadSent(),
                e.getRequestStatus(),
                e.getExecutionResult(),
                e.getBeforeMetricsJson(),
                e.getAfterMetricsJson(),
                e.getCreatedAtMs(),
                e.getCompletedAtMs()
        );
    }
}
