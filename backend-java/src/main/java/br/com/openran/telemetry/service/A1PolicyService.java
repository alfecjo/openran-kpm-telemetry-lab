package br.com.openran.telemetry.service;

import br.com.openran.telemetry.dto.A1PolicyDto;
import br.com.openran.telemetry.model.A1PolicyEntity;
import br.com.openran.telemetry.repository.A1PolicyRepository;
import org.springframework.stereotype.Service;
import org.springframework.transaction.annotation.Transactional;
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter;

import java.io.IOException;
import java.time.Instant;
import java.util.concurrent.CopyOnWriteArrayList;

@Service
public class A1PolicyService {

    public static final String ACTIVE_POLICY_ID = "SLA_DL_MIN_POLICY_V1";

    private final A1PolicyRepository repository;
    private final CopyOnWriteArrayList<SseEmitter> emitters = new CopyOnWriteArrayList<>();

    public A1PolicyService(A1PolicyRepository repository) {
        this.repository = repository;
    }

    @Transactional
    public A1PolicyDto getActivePolicy() {
        A1PolicyEntity entity = repository.findById(ACTIVE_POLICY_ID)
                .orElseGet(this::createDefaultPolicy);
        return toDto(entity);
    }

    @Transactional
    public A1PolicyDto updateActivePolicy(A1PolicyDto request) {
        A1PolicyEntity entity = repository.findById(ACTIVE_POLICY_ID)
                .orElseGet(this::createDefaultPolicy);

        entity.setPolicyName(request.policyName());
        entity.setSlaMinDlKbps(request.slaMinDlKbps());
        entity.setTriggerSamples(request.triggerSamples());
        entity.setVerifySamples(request.verifySamples());
        entity.setCooldownMs(request.cooldownMs());
        entity.setControlEnabled(request.controlEnabled());
        entity.setTargetUeId(request.targetUeId());
        entity.setEnforcementStatus("PENDING_SYNC");
        entity.setUpdatedAtMs(Instant.now().toEpochMilli());
        entity.setEnforcedAtMs(null);

        repository.save(entity);
        A1PolicyDto updated = toDto(entity);
        broadcastSse(updated);
        return updated;
    }

    @Transactional
    public A1PolicyDto acknowledgeEnforcement(Long policyUpdatedAtMs) {
        A1PolicyEntity entity = repository.findById(ACTIVE_POLICY_ID)
                .orElseGet(this::createDefaultPolicy);

        if (!"ENFORCED".equals(entity.getEnforcementStatus())) {
            entity.setEnforcementStatus("ENFORCED");
            entity.setEnforcedAtMs(Instant.now().toEpochMilli());
            repository.save(entity);
            A1PolicyDto enforced = toDto(entity);
            broadcastSse(enforced);
            return enforced;
        }
        return toDto(entity);
    }

    public SseEmitter registerSseClient() {
        SseEmitter emitter = new SseEmitter(0L);
        emitters.add(emitter);
        emitter.onCompletion(() -> emitters.remove(emitter));
        emitter.onTimeout(() -> emitters.remove(emitter));
        emitter.onError(e -> emitters.remove(emitter));
        return emitter;
    }

    private A1PolicyEntity createDefaultPolicy() {
        A1PolicyEntity def = new A1PolicyEntity();
        def.setPolicyId(ACTIVE_POLICY_ID);
        def.setPolicyName("5G SA eMBB Downlink SLA Policy");
        def.setSlaMinDlKbps(2000.00);
        def.setTriggerSamples(3);
        def.setVerifySamples(3);
        def.setCooldownMs(15000L);
        def.setControlEnabled(true);
        def.setEnforcementStatus("PENDING_SYNC");
        def.setUpdatedAtMs(Instant.now().toEpochMilli());
        return repository.save(def);
    }

    private void broadcastSse(A1PolicyDto policy) {
        for (SseEmitter emitter : emitters) {
            try {
                emitter.send(SseEmitter.event().name("a1-policy-event").data(policy));
            } catch (IOException e) {
                emitters.remove(emitter);
            }
        }
    }

    private A1PolicyDto toDto(A1PolicyEntity e) {
        return new A1PolicyDto(
                e.getPolicyId(),
                e.getPolicyName(),
                e.getSlaMinDlKbps(),
                e.getTriggerSamples(),
                e.getVerifySamples(),
                e.getCooldownMs(),
                e.getControlEnabled(),
                e.getTargetUeId(),
                e.getEnforcementStatus(),
                e.getUpdatedAtMs(),
                e.getEnforcedAtMs()
        );
    }
}
