package br.com.openran.telemetry.controller;

import br.com.openran.telemetry.model.TelemetryEntity;
import br.com.openran.telemetry.repository.TelemetryRepository;
import org.springframework.http.MediaType;
import org.springframework.http.ResponseEntity;
import org.springframework.web.bind.annotation.*;
import org.springframework.web.servlet.mvc.method.annotation.SseEmitter;

import java.io.IOException;
import java.util.List;
import java.util.concurrent.CopyOnWriteArrayList;

@RestController
@RequestMapping("/api/v1/telemetry")
@CrossOrigin(origins = "*")
public class TelemetryController {

    private final TelemetryRepository repository;
    private final CopyOnWriteArrayList<SseEmitter> emitters = new CopyOnWriteArrayList<>();

    public TelemetryController(TelemetryRepository repository) {
        this.repository = repository;
    }

    public record KpmTelemetryEvent(
            long timestampMs,
            long ueId,
            double throughputDlKbps,
            double throughputUlKbps,
            long e2LatencyUs,
            double slaThresholdKbps,
            String status,
            String recommendation
    ) {}

    @PostMapping
    public ResponseEntity<Void> ingestTelemetry(@RequestBody KpmTelemetryEvent event) {
        TelemetryEntity entity = new TelemetryEntity(
                event.timestampMs(), event.ueId(), event.throughputDlKbps(),
                event.throughputUlKbps(), event.e2LatencyUs(), event.slaThresholdKbps(),
                event.status(), event.recommendation()
        );
        repository.save(entity);

        for (SseEmitter emitter : emitters) {
            try {
                emitter.send(SseEmitter.event().name("kpm-event").data(event));
            } catch (IOException e) {
                emitters.remove(emitter);
            }
        }
        return ResponseEntity.accepted().build();
    }

    @GetMapping
    public List<KpmTelemetryEvent> getRecentTelemetry() {
        return repository.findTop50ByOrderByTimestampMsDesc().stream()
                .map(e -> new KpmTelemetryEvent(
                        e.getTimestampMs(), e.getUeId(), e.getThroughputDlKbps(),
                        e.getThroughputUlKbps(), e.getE2LatencyUs(), e.getSlaThresholdKbps(),
                        e.getStatus(), e.getRecommendation()))
                .toList();
    }

    @GetMapping(value = "/stream", produces = MediaType.TEXT_EVENT_STREAM_VALUE)
    public SseEmitter streamTelemetry() {
        SseEmitter emitter = new SseEmitter(0L);
        emitters.add(emitter);
        emitter.onCompletion(() -> emitters.remove(emitter));
        emitter.onTimeout(() -> emitters.remove(emitter));
        return emitter;
    }
}
